#include "app/chart_playback.h"
#include "app/direction_input_events.h"
#include "app/demo_transport.h"
#include "app/editor_file_actions.h"
#include "app/editor_set_controller.h"
#include "app/editor_discard_guard.h"
#include "app/editor_confirmation.h"
#include "app/editor_session.h"
#include "app/game_session.h"
#include "app/local_music.h"
#include "app/library_playback.h"
#include "app/menu_ui.h"
#include "app/play_screen_actions.h"
#include "app/play_intro_skip.h"
#include "app/run_results.h"
#include "app/screen_flow.h"
#include "app/session_transition.h"
#include "app/song_library.h"
#include "core/chart_editor.h"
#include "core/chart_revision.h"
#include "core/judgement.h"
#include "core/route.h"
#include "song_fixture.h"

#include <algorithm>
#include <chrono>
#include <thread>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <iostream>
#include <memory>
#include <vector>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define CloseWindow Win32CloseWindow
#define ShowCursor Win32ShowCursor
#include <windows.h>
#undef CloseWindow
#undef ShowCursor
#endif

namespace {
using namespace locus;
namespace fs = std::filesystem;

bool Check(bool value, const char* step) {
    if (!value) std::cerr << "EDITOR_WORKFLOW_FAIL at " << step << '\n';
    return value;
}

std::uint32_t Le32(const std::uint8_t* data) {
    return static_cast<std::uint32_t>(data[0]) |
        (static_cast<std::uint32_t>(data[1]) << 8) |
        (static_cast<std::uint32_t>(data[2]) << 16) |
        (static_cast<std::uint32_t>(data[3]) << 24);
}

// Only the OS audio output is replaced. The production LocalMusic,
// ChartPlayback, EditorFileActions, GameSession and disk code still run.
class SilentOutputStream final : public app::MusicOutputStream {
public:
    explicit SilentOutputStream(double duration) : duration_(duration) {}
    double DurationSeconds() const override { return duration_; }
    double PlayedSeconds() const override { return position_; }
    bool Playing() const override { return running_ && !paused_; }
    void SetVolume(float) override {}
    void SetPitch(float) override {}
    void Play() override { running_ = true; paused_ = false; }
    void Seek(float seconds) override { position_ = seconds; }
    void Pause() override { paused_ = true; }
    void Resume() override { paused_ = false; }
    void Stop() override { running_ = false; paused_ = false; position_ = 0; }
    void Update() override {}
private:
    double duration_ = 0.0;
    double position_ = 0.0;
    bool running_ = false;
    bool paused_ = false;
};

class SilentAudioBackend final : public app::MusicOutputBackend {
public:
    bool Ready() const override { return true; }
    bool SupportsPitchPreserving() const noexcept override { return false; }
    bool HasConsumedAudioCursor() const noexcept override { return false; }
    std::unique_ptr<app::MusicOutputStream> Open(
        const char* format, const std::uint8_t* bytes, int count) override {
        if (std::strcmp(format, ".wav") != 0 || count < 44 ||
            std::memcmp(bytes, "RIFF", 4) != 0 ||
            std::memcmp(bytes + 8, "WAVE", 4) != 0 ||
            Le32(bytes + 28) == 0) return {};
        const double duration = static_cast<double>(Le32(bytes + 40)) /
                                Le32(bytes + 28);
        return duration > 0.0 ?
            std::make_unique<SilentOutputStream>(duration) : nullptr;
    }
};

fs::path pickedTaiko,exportDestination;
app::ImportPickResult PickImport() { return {{pickedTaiko}, {}, false}; }
app::MusicPickResult CancelPick() { return {{}, {}, true}; }
app::MusicPickResult CancelSave(const std::wstring&) {
    return {{}, {}, true};
}
app::MusicPickResult PickExport(const std::wstring&) {
    return exportDestination.empty()?app::MusicPickResult{{},{},true}:
        app::MusicPickResult{exportDestination.wstring(),{},false};
}
double TestClock() { return 10.0; }

struct TempProfile {
    fs::path root;
    TempProfile() {
        root = fs::temp_directory_path() /
            ("locus-editor-workflow-" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(root);
    }
    ~TempProfile() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

} // namespace

int main() {
    using namespace locus;
    using app::Screen;
    bool ok = true;
    const auto noConfirm = app::EditorConfirmationView(nullptr,app::EditorPending::None,false,"");
    app::EditorSetRequest deletion;
    deletion.action = app::EditorSetAction::DeleteSongSet;
    auto cleanConfirm = app::EditorConfirmationView(&deletion,app::EditorPending::None,false,"");
    deletion.discardsDraft = true;
    auto dirtyConfirm = app::EditorConfirmationView(&deletion,app::EditorPending::None,false,"SAVE FAILED: disk");
    auto closeConfirm = app::EditorConfirmationView(nullptr,app::EditorPending::None,true,"");
    ok &= Check(!noConfirm.visible && cleanConfirm.visible && !cleanConfirm.canSave &&
        dirtyConfirm.canSave && dirtyConfirm.notice=="SAVE FAILED: disk" &&
        closeConfirm.canSave && closeConfirm.message=="Save before closing this chart?" &&
        app::ChooseConfirmation(cleanConfirm,true,false,false)==app::ConfirmationChoice::None &&
        app::ChooseConfirmation(dirtyConfirm,true,true,true)==app::ConfirmationChoice::Cancel &&
        app::ChooseConfirmation(dirtyConfirm,true,false,false)==app::ConfirmationChoice::Save,
        "editor confirmation model distinguishes clean deletion, dirty save and pane close");
    TempProfile profile;
    const fs::path sources = profile.root / "external";
    fs::create_directories(sources);
    const auto easy = sources / "Easy.locus.json";
    const auto hard = sources / "Hard.locus.json";
    ok &= Check(test::WriteSilentWav(sources / "song.wav") &&
                test::WriteDifficulty(easy, "Easy",
                    "[{\"timeMs\":1000,\"heading\":\"u\"}]") &&
                test::WriteDifficulty(hard, "Hard",
                    "[{\"timeMs\":1000,\"heading\":\"ru\"},"
                    "{\"timeMs\":3000,\"heading\":\"l\"}]"),
                "fixture: WAV + two charts + BPM switch");

    app::SongLibrary library(profile.root / "Songs");
    std::string note, error;
    fs::path installedEasy, installedHard;
    ok &= Check(library.Refresh(note) &&
                library.Import(easy, installedEasy, error) &&
                library.Import(hard, installedHard, error),
                "Library > import both difficulties");
    if (!ok) { std::cerr << "FIXTURE: " << error << '\n'; return 1; }

    SilentAudioBackend fakeDevice;
    app::LocalMusic song(fakeDevice);
    app::ChartPlayback playback(song);
    core::ChartEditor editor;
    app::EditorUiState editorUi;
    app::SongSelectUi libraryUi;
    std::wstring chartPath, audioPath, loadedAudioPath;
    int previewBeat = 0;
    std::string status, menuStatus;
    app::EditorFileActions files{
        {editor, editorUi, song, playback, chartPath, audioPath,
         loadedAudioPath, previewBeat, status, library, libraryUi, menuStatus},
        {CancelPick, CancelPick, CancelSave, TestClock}
    };

    app::AppState nav;
    app::NavigationInput edit;
    edit.openEditorPressed = true;
    app::UpdateScreenFlow(nav, edit, false);
    files.NewDraft();
    ok &= Check(nav.screen == Screen::Editor && !editor.Dirty() &&
                editor.Data().route.turns.empty() &&
                chartPath.empty() && audioPath.empty() &&
                editorUi.tab == app::EditorTab::Set,
                "Home > Editor opens blank Song Setup");

    // Canceling the real file action changes neither the selected document
    // nor the underlying library, even after its native dialog callback.
    double now = 10.0;
    files.Open(now, error);
    ok &= Check(nav.screen == Screen::Editor && chartPath.empty() &&
                library.ChartCount() == 2,
                "Editor > cancel Open preserves blank draft");

    // Open through the actual controller; only sound output is simulated.
    ok &= Check(files.OpenFromLibrary(installedEasy.wstring(), error) &&
                song.Ready() && song.DurationSeconds() == 4.0 &&
                editor.Data().title == "Easy" &&
                chartPath == installedEasy.wstring(),
                "Library > Edit difficulty decodes WAV without a sound device");
    if (!song.Ready()) return 1;
    app::EditorSetController sets{
        {library, files, editor, editorUi, chartPath, status, libraryUi, menuStatus},
        {PickImport, PickExport}};
    app::EditorNavigation editorNavigation{files,sets,editorUi,status,TestClock};
    const auto waitEditorFiles=[&] {
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        while (files.Busy() && std::chrono::steady_clock::now()<deadline) {
            files.PollSave();
            files.PollOpen();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return !files.Busy();
    };
    {
        exportDestination=profile.root/"saved-set.locuspack";
        const auto revision=library.Revision(),epoch=library.DiskMutationEpoch();
        sets.Request(app::EditorSetAction::Export);
        ok &= Check(sets.ExportBusy() && editorNavigation.HasPrompt() &&
            !editorNavigation.View().canCancel && library.Revision()==revision,
            "export begins on worker with exclusive modal");
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        while (sets.MutationBusy() && std::chrono::steady_clock::now()<deadline) {
            sets.PollMutation();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        ok &= Check(!sets.MutationBusy() && fs::is_regular_file(exportDestination) &&
            library.Revision()==revision && library.DiskMutationEpoch()==epoch &&
            chartPath==installedEasy.wstring(),"export preserves catalog and focused chart");
        exportDestination.clear();
    }
    const auto indexFor = [&](const fs::path& path) {
        const auto view = sets.View();
        for (std::size_t i = 0; i < view.comparisonOptions.size(); ++i)
            if (view.comparisonOptions[i].file == path) return static_cast<int>(i);
        return -1;
    };
    const auto idFor=[&](const fs::path& path) {
        const auto& view=sets.FrameView();
        const int index=indexFor(path);
        return index>=0?view.difficultyIds[static_cast<std::size_t>(index)]:std::string{};
    };
    const auto& initialView=sets.FrameView();
    const auto* cachedRows=initialView.comparisonOptions.data();
    const auto initialCatalogRevision=initialView.catalogRevision;
    bool reused=cachedRows && initialView.comparisonOptions.size()==2;
    for (int i=0;i<128;++i) {
        editorUi.setSelectedId=initialView.difficultyIds[static_cast<std::size_t>(i%2)];
        const auto& frame=sets.FrameView();
        reused &= frame.comparisonOptions.data()==cachedRows &&
            frame.catalogRevision==initialCatalogRevision &&
            frame.selected==i%2;
    }
    editorUi.setSelectedId.clear();
    ok &= Check(!sets.SelectDifficultyId("no-longer-installed") &&
                editorUi.setSelectedId.empty() && !sets.HasPending(),
                "stale difficulty identity cannot select or open a different row");
    ok &= Check(reused,"frame view reuses catalog rows across cursor and selection changes");
    editorUi.tab = app::EditorTab::Set;
    editorUi.comparisonFiles.push_back(installedHard);
    ok &= Check(sets.SelectDifficultyId(idFor(installedHard)) &&
                !sets.HasPending() && chartPath == installedEasy.wstring() &&
                editorUi.tab == app::EditorTab::Set,
                "first click selects Hard without opening or changing comparison");
    // Naming the selected but unopened chart cannot switch documents or
    // change the current chart. The stable ID survives metadata refresh.
    const auto selectedId = editorUi.setSelectedId;
    ok &= Check(sets.CommitDifficultyTitle("Hard selection probe", now) &&
                files.Saving() && chartPath==installedEasy.wstring() &&
                waitEditorFiles() && files.TakeSaveCompletion()==std::optional<bool>{true} &&
                chartPath == installedEasy.wstring() && editor.Data().title == "Easy" &&
                editorUi.setSelectedId == selectedId &&
                sets.View().difficulties[static_cast<std::size_t>(indexFor(installedHard))] ==
                    "Hard selection probe" &&
                sets.CommitDifficultyTitle("Hard",now) && waitEditorFiles() &&
                files.TakeSaveCompletion()==std::optional<bool>{true},
                "rename selected inactive difficulty without opening or saving current chart");
    // The second inactive rename performs a cold scan with the persistent
    // index. Easy is untouched and must retain the native path of its
    // original install, not the generic slash spelling in cache JSON.
    int cachedSong=-1,cachedChart=-1;
    const bool cachedEasyFound=library.FindChart(installedEasy,cachedSong,cachedChart);
    ok &= Check(cachedEasyFound &&
        library.Songs()[static_cast<std::size_t>(cachedSong)]
            .charts[static_cast<std::size_t>(cachedChart)].file.native()==installedEasy.native(),
        "inactive rename cache refresh keeps unchanged difficulty native path");
    ok &= Check(sets.SelectDifficultyId(idFor(installedHard)) &&
                files.Loading() && chartPath==installedEasy.wstring() &&
                waitEditorFiles() && !sets.HasPending() && chartPath == installedHard.wstring() &&
                editorUi.tab == app::EditorTab::Route &&
                editorUi.comparisonFiles.empty() && !files.ParkedEditor(installedEasy),
                "Song Setup > Hard opens standalone, not a comparison pane");
    editorUi.tab = app::EditorTab::Set;
    const bool easyOpenStarted=sets.SelectDifficultyId(idFor(installedEasy)) &&
                editorUi.tab == app::EditorTab::Set &&
                sets.EnterChart(now) && files.Loading();
    const bool easyOpenFinished=waitEditorFiles();
    const bool easyOpened=Check(easyOpenStarted && easyOpenFinished &&
                chartPath == installedEasy.wstring() && editor.Data().title=="Easy" &&
                editorUi.comparisonFiles.empty() &&
                editorUi.tab == app::EditorTab::Route,
                "Song Setup > Easy switches standalone chart");
    if (!easyOpened) {
        std::cerr << "OPEN_STATUS: " << status << "\n";
        std::wcerr << L"OPEN_EXPECTED: " << installedEasy.wstring()
                   << L" OPEN_ACTUAL: " << chartPath << L'\n';
        return 1; // later steps require the Easy document to be active
    }
    const bool easyBeatSelected = editor.SelectBeat(3);
    if (easyBeatSelected) editor.PutTurn(core::Heading::DownLeft);
    ok &= Check(easyBeatSelected && editor.Dirty(),
                "Easy > author a diagonal note");
    editorUi.layout.native = true;
    editorUi.layout.coordinates = app::ViewportTransform::NativeUi(1.5f);
    editorUi.layout.preview = {15,70,820,450};
    ok &= Check(files.RequestFocusChart(installedHard,error) && files.Loading() &&
                chartPath==installedEasy.wstring() && editor.Dirty() &&
                waitEditorFiles() && editorUi.layout.native && editorUi.layout.preview.width == 820 &&
                editorUi.layout.coordinates.scale == 1.5f &&
                editor.Data().title == "Hard" &&
                files.ParkedEditor(installedEasy) &&
                files.ParkedEditor(installedEasy)->Dirty(),
                "Easy > Focus Hard parks Easy and its independent undo history");
    const bool hardBeatSelected = editor.SelectBeat(5);
    if (hardBeatSelected) editor.PutTurn(core::Heading::Down);
    ok &= Check(hardBeatSelected && editor.Dirty() &&
                files.AnyDirty() && files.HasDirtyParked(),
                "Hard > author second unsaved difficulty");
    editorUi.layout.preview.width = 1000; // the window grew while Easy was parked
    ok &= Check(files.FocusChart(installedEasy, error) &&
                editorUi.layout.native && editorUi.layout.preview.width == 1000 &&
                editor.Data().title == "Easy" && editor.Dirty() &&
                files.ParkedEditor(installedHard) &&
                files.ParkedEditor(installedHard)->Dirty(),
                "Hard > Focus Easy restores both unsaved histories");

    // Parked unsaved names are metadata too: no catalog publish is needed
    // to refresh the view after editing a parked draft.
    const auto parkedCatalogRevision=sets.FrameView().catalogRevision;
    ok &= Check(files.RenameInactiveDifficulty(installedHard,"Hard parked probe",error) &&
                sets.FrameView().catalogRevision==parkedCatalogRevision &&
                sets.FrameView().difficulties[static_cast<std::size_t>(indexFor(installedHard))]=="Hard parked probe" &&
                files.RenameInactiveDifficulty(installedHard,"Hard",error) &&
                sets.FrameView().difficulties[static_cast<std::size_t>(indexFor(installedHard))]=="Hard",
                "cached view invalidates for parked title edits without catalog refresh");

    app::EditorControls compare;
    compare.compareAction = app::ComparePickerAction::Toggle;
    sets.HandleControls(compare);
    compare.compareAction = app::ComparePickerAction::Select;
    compare.compareFile = installedHard;
    sets.HandleControls(compare);
    ok &= Check(editorUi.comparisonPickerOpen && files.PendingClose()==installedHard &&
                files.HasDirtyParked(),
                "native minus uses dirty reference guard without closing picker");
    app::FrameInput closePane;
    closePane.editorSave=true; // cannot leak through the pending prompt
    editorNavigation.Handle(closePane,app::ConfirmationChoice::Cancel);
    ok &= Check(!closePane.editorSave && !editorNavigation.HasPrompt() &&
                editorUi.comparisonPickerOpen && files.PendingClose().empty() && files.HasDirtyParked(),
                "cancel dirty reference removal restores native picker");
    compare.compareAction = app::ComparePickerAction::Dismiss;
    sets.HandleControls(compare);
    const auto* parkedHard = files.ParkedEditor(installedHard);
    const int selectedBeforeTest = editor.SelectedBeat();
    ok &= Check(editor.CanUndo() && parkedHard && parkedHard->CanUndo(),
                "Both difficulties keep independent Undo histories after focus changes");

    // The real editor guard suppresses unrelated shortcut actions while
    // its modal is active. Cancel/Esc returns to the two dirty documents.
    app::FrameInput attemptLeave;
    attemptLeave.homePressed = true;
    attemptLeave.editorTest = true;
    editorNavigation.Handle(attemptLeave,app::ConfirmationChoice::None);
    ok &= Check(editorNavigation.HasPrompt() && editorNavigation.View().canSave &&
                !attemptLeave.homePressed && !attemptLeave.editorTest,
                "Editor > Home with unsaved work opens exclusive leave guard");
    app::FrameInput canceledLeave;
    canceledLeave.editorNew = true;
    editorNavigation.Handle(canceledLeave,app::ConfirmationChoice::Cancel);
    ok &= Check(!editorNavigation.HasPrompt() && !canceledLeave.editorNew && files.AnyDirty(),
                "Editor > Esc cancel keeps both dirty histories");

    app::FrameInput blockedSave;
    editorNavigation.SaveForQuit(blockedSave,true);
    ok &= Check(!blockedSave.quitConfirmed && files.HasDirtyParked(),
                "uncommitted edit blocks save and quit without touching drafts");

    // Native OS close takes precedence over the editor discard prompt.
    // Canceling the quit dialog must leave the dirty workspace untouched.
    app::FrameInput reopen;
    reopen.homePressed=true;
    editorNavigation.Handle(reopen,app::ConfirmationChoice::None);
    app::FrameInput windowClose;
    windowClose.closeRequested = true;
    editorNavigation.Handle(windowClose,app::ConfirmationChoice::None);
    ok &= Check(!editorNavigation.HasPrompt() && windowClose.closeRequested,
                "Editor > Windows close bypasses the editor-specific modal");
    app::NavigationInput requestQuit;
    requestQuit.closeRequested = windowClose.closeRequested;
    app::UpdateScreenFlow(nav, requestQuit, false);
    ok &= Check(nav.quitConfirmation && nav.running &&
                nav.screen == Screen::Editor && files.AnyDirty(),
                "Editor > OS close enters application quit guard");
    app::NavigationInput keepEditing;
    keepEditing.quitCanceled = true;
    app::UpdateScreenFlow(nav, keepEditing, false);
    ok &= Check(!nav.quitConfirmation && files.HasDirtyParked(),
                "Editor > cancel OS quit keeps parked unsaved work");

    const core::Chart builtinDemo = core::MakeDemoChart();
    core::Chart activeChart = builtinDemo;
    core::TurnJudge judge(activeChart);
    app::DemoTransport demo;
    app::GameSession game(activeChart, judge, demo, playback);
    bool custom = false, completed = false;
    std::string activeTitle = "BUILT-IN DEMO";
    app::EditorSession author{
        editor, editorUi, playback, song, audioPath, previewBeat, status};
    app::SessionTransitionContext transition{
        activeChart, builtinDemo, judge, game, playback, song, editorUi,
        custom, completed, activeTitle
    };
    const app::EditorTestTarget testTarget{activeChart,activeTitle,judge,game,custom};
    const auto awaitTest=[&](bool allow,std::uint64_t workspace) {
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while (author.TestPreparing() && std::chrono::steady_clock::now()<deadline) {
            if (author.PollTest(allow,testTarget,now,workspace,error)) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    };
    const auto workspace=files.WorkspaceViewRevision();
    ok &= Check(author.RequestTest(now,workspace,error) && author.TestPreparing() &&
                !awaitTest(true,workspace+1) && !author.TestPreparing() &&
                !game.IsEditorTest() && !custom && activeTitle=="BUILT-IN DEMO",
                "superseded workspace cannot publish prepared TEST");
    ok &= Check(author.RequestTest(now,workspace,error) && awaitTest(true,workspace) &&
                game.IsEditorTest() && custom,
                "Easy > TEST starts from a validated unsaved in-memory snapshot");
    app::NavigationInput toPlay;
    toPlay.requestedScreen = Screen::Play;
    app::UpdateScreenFlow(nav, toPlay, false);
    app::ApplySessionTransition(transition, Screen::Editor, nav.screen,
                                false, now);
    ok &= Check(nav.screen == Screen::Play && playback.Playing(),
                "TEST > Play runs scored transport");
    game.TogglePause(true, now + 0.01);
    ok &= Check(playback.Paused(), "TEST > pause preserves playhead");
    game.TogglePause(true, now + 0.2);
    ok &= Check(!playback.Paused(), "TEST > resume");
    app::NavigationInput leave;
    leave.requestedScreen = Screen::Editor;
    app::UpdateScreenFlow(nav, leave, false);
    app::ApplySessionTransition(transition, Screen::Play, nav.screen,
                                false, now + 0.3);
    ok &= Check(nav.screen == Screen::Editor && files.AnyDirty() &&
                files.HasDirtyParked() && !playback.Playing() &&
                editor.SelectedBeat() == selectedBeforeTest &&
                editor.CanUndo() && files.ParkedEditor(installedHard) &&
                files.ParkedEditor(installedHard)->CanUndo(),
                "TEST > Editor keeps exact tick, both dirty documents and Undo histories");
    // A normal TEST return keeps its decoder; a different gameplay
    // selection must restore the original audio without reopening drafts.
    {
        const auto originalAudio=audioPath;
        const auto originalPath=chartPath;
        const auto originalTick=editor.SelectedBeat();
        const auto originalRevision=editor.RouteRevision();
        const auto originalAudioRevision=song.SourceRevision();
        const auto references=editorUi.comparisonFiles;
        ok &= Check(files.RequestRestoreWorkspaceAudio(error) && !files.Loading() &&
                    song.SourceRevision()==originalAudioRevision,
                    "same-audio TEST return remains immediate");
        const auto otherAudio=sources/"song.wav";
        ok &= Check(song.LoadFromFile(otherAudio.wstring()),"simulate a different gameplay decoder");
        loadedAudioPath=otherAudio.wstring();
        ok &= Check(files.RequestRestoreWorkspaceAudio(error) && files.Loading() &&
                    !song.Ready() && editor.Dirty() && chartPath==originalPath,
                    "restoring workspace queues read and retires incorrect audio");
        files.CancelOpen();
        ok &= Check(waitEditorFiles() && !song.Ready() && loadedAudioPath.empty() &&
                    editor.Dirty() && files.HasDirtyParked(),
                    "cancelled workspace restoration cannot play wrong audio or lose drafts");
        ok &= Check(files.RequestRestoreWorkspaceAudio(error) && waitEditorFiles() &&
                    song.Ready() && loadedAudioPath==originalAudio && audioPath==originalAudio &&
                    chartPath==originalPath && editor.SelectedBeat()==originalTick &&
                    editor.RouteRevision()==originalRevision && editor.CanUndo() &&
                    editorUi.comparisonFiles==references && files.HasDirtyParked(),
                    "restored decoder preserves exact workspace and undo history");
    }
    // An actual EditorSession::BeginTest gives GameSession a TestOrigin;
    // even a completely resolved judge is not eligible for a saved attempt.
    judge.FinishRemainingMisses();
    app::RunResultsStore transientResults(profile.root / "Results","11111111111111111111111111111111");
    const app::RunKey testKey{
        library.Songs().front().id,
        library.Songs().front().charts[0].metadata.difficultyId};
    app::CompletedRunContext finishedTest{
        true, game.IsEditorTest(), true, testKey,
        library.Songs().front().title, editor.Data().title,
        judge.Counts(), judge.ScorableCount(), playback.Speed(),
        core::ChartGameplayRevision(editor.Data())
    };
    app::RunResult rejectedTest;
    ok &= Check(game.IsEditorTest() &&
                !app::CaptureCompletedRun(
                    transientResults, finishedTest, rejectedTest, error) &&
                error.empty() && transientResults.Load(testKey, error).empty(),
                "TEST completion cannot publish a result on the real profile");

#ifdef _WIN32
    // Inject a real file-sharing denial on the *second* dirty difficulty.
    // The first chart is allowed to commit; the failed second write must
    // preserve its parked undo history and keep the leave guard active.
    {
        HANDLE held = CreateFileW(installedHard.c_str(), GENERIC_READ,
                                  FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        ok &= Check(held != INVALID_HANDLE_VALUE,
                    "fixture can block second difficulty replacement");
        if (held != INVALID_HANDLE_VALUE) {
            const auto focusedBeat=editor.SelectedBeat();
            const auto focusedSlot=editorUi.comparisonFocusedSlot;
            const auto references=editorUi.comparisonFiles;
            const auto saveDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
            ok &= Check(files.RequestSaveAll(now) && files.Saving() && editor.Dirty(),
                        "Save All snapshots both dirty documents without publishing");
            while (files.Saving() && std::chrono::steady_clock::now()<saveDeadline) {
                files.PollSave();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            ok &= Check(!files.Saving() && files.TakeSaveCompletion()==std::optional<bool>{false} &&
                        editor.SelectedBeat()==focusedBeat &&
                        editorUi.comparisonFocusedSlot==focusedSlot &&
                        editorUi.comparisonFiles==references &&
                        chartPath == installedEasy.wstring() &&
                        !editor.Dirty() &&
                        files.ParkedEditor(installedHard) &&
                        files.ParkedEditor(installedHard)->Dirty() &&
                        files.AnyDirty() &&
                        status.find("SAVE FAILED: ") == 0,
                        "partial Save All commits first and preserves second dirty draft");
            CloseHandle(held);
            app::SongLibrary partialRestart(profile.root / "Songs");
            ok &= Check(partialRestart.Refresh(note) &&
                        partialRestart.ChartCount() == 2 &&
                        partialRestart.Songs()[0].charts[0].metadata.noteCount == 2 &&
                        partialRestart.Songs()[0].charts[1].metadata.noteCount == 2,
                        "first difficulty survives restart; blocked second is unchanged");
        }
    }
#endif
    const auto selectionBeforeQuit=app::CaptureLibrarySelection(library,libraryUi);
    app::FrameInput saveAndQuit;
    editorNavigation.SaveForQuit(saveAndQuit,false);
    ok &= Check(!saveAndQuit.quitConfirmed && editorNavigation.QuitSaving() && files.Saving(),
                "Save + Quit waits for background commit");
    const auto quitDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while (editorNavigation.QuitSaving() && std::chrono::steady_clock::now()<quitDeadline) {
        files.PollSave();
        editorNavigation.SaveForQuit(saveAndQuit,false);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ok &= Check(saveAndQuit.quitConfirmed && !files.AnyDirty(),
                "Save + Quit retries remaining dirty document without duplicating first");
    const auto selectionAfterQuit=app::CaptureLibrarySelection(library,libraryUi);
    ok &= Check(selectionBeforeQuit.songSetId==selectionAfterQuit.songSetId &&
                selectionBeforeQuit.difficultyId==selectionAfterQuit.difficultyId,
                "saving only a parked difficulty preserves library selection identity");

    // Force a real failure AFTER a chart file has been renamed but BEFORE
    // the new JSON can publish: the backup destination is replaced by a
    // regular file. The original filename, bytes and dirty draft must survive.
    {
        const fs::path history = installedEasy.parent_path() / ".locus-history";
        const fs::path heldHistory = installedEasy.parent_path() /
            ".locus-history-test-held";
        std::error_code ec;
        ok &= Check(fs::is_directory(history, ec) && !ec,
                    "first Save All created recoverable chart backups");
        if (!ec && fs::is_directory(history, ec)) {
            fs::rename(history, heldHistory, ec);
            ok &= Check(!ec, "backup folder can be temporarily occupied");
            if (!ec) {
                {
                    std::ofstream blocker(history, std::ios::binary);
                    blocker << "not a directory";
                }
                const auto read = [](const fs::path& file) {
                    std::ifstream in(file, std::ios::binary);
                    return std::string(std::istreambuf_iterator<char>(in),
                                       std::istreambuf_iterator<char>());
                };
                const std::string unchanged = read(installedEasy);
                const fs::path renamed = installedEasy.parent_path() /
                    "Rollback Probe.locus.json";
                editor.SetTitle("Rollback Probe");
                ok &= Check(!files.Save(false, now) &&
                            chartPath == installedEasy.wstring() &&
                            editor.Dirty() && fs::exists(installedEasy) &&
                            !fs::exists(renamed) &&
                            read(installedEasy) == unchanged,
                            "post-rename backup failure restores original filename and bytes");
                fs::remove(history, ec);
                ec.clear();
                fs::rename(heldHistory, history, ec);
                ok &= Check(!ec, "original backup history survives failed Save");
                editor.SetTitle("Easy");
                ok &= Check(files.Save(false, now) && !editor.Dirty() &&
                            chartPath == installedEasy.wstring(),
                            "retry after backup failure saves the retained draft");
            }
        }
    }

    // The catalog can refresh to a new disk generation while an unsaved
    // editor is open. Its own baseline, not the current index, authorizes
    // overwrite. The conflict preserves both the external file and draft.
    {
        const auto read=[](const fs::path& file) {
            std::ifstream in(file,std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>());
        };
        const auto original=read(installedEasy);
        auto changed=original;
        const auto titleAt=changed.find("\"title\": \"Easy\"");
        ok &= Check(titleAt!=std::string::npos,"conflict fixture contains title");
        if (titleAt!=std::string::npos) {
            changed.replace(titleAt,std::string("\"title\": \"Easy\"").size(),"\"title\": \"Easx\"");
            std::error_code ec;
            const auto stamp=fs::last_write_time(installedEasy,ec);
            { std::ofstream out(installedEasy,std::ios::binary|std::ios::trunc); out<<changed; }
            fs::last_write_time(installedEasy,stamp,ec);
            editor.SetTitle("Unsaved conflict");
            ok &= Check(!ec && library.Refresh(note) && !files.Save(false,now) &&
                        editor.Dirty() && editor.Data().title=="Unsaved conflict" &&
                        chartPath==installedEasy.wstring() && read(installedEasy)==changed,
                        "same-size same-mtime external edit survives stale draft save after rescan");
            { std::ofstream out(installedEasy,std::ios::binary|std::ios::trunc); out<<original; }
            fs::last_write_time(installedEasy,stamp,ec);
            editor.SetTitle("Easy");
            ok &= Check(!ec && library.Refresh(note) && files.Save(false,now) &&
                        !editor.Dirty(),"restored matching baseline permits retry");
        }
    }

    // The normal Ctrl+S path stages disk work off the live editor/catalog.
    // A modal excludes edits until commit; a denied write keeps the draft.
    {
        const auto awaitSave=[&] {
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
            while (files.Saving() && std::chrono::steady_clock::now()<deadline) {
                files.PollSave();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return !files.Saving();
        };
        const auto difficultyId=editor.Data().difficultyId;
        editor.SetTitle("Async Save Probe");
        const auto revision=library.Revision();
        ok &= Check(files.RequestSave(false,now) && files.Saving() &&
            editor.Dirty() && library.Revision()==revision && chartPath==installedEasy.wstring(),
            "worker snapshot does not publish to the live workspace");
        ok &= Check(!files.RequestSave(false,now),"concurrent save request rejected");
        ok &= Check(awaitSave() && !editor.Dirty() && library.Revision()>revision &&
            fs::exists(fs::path(chartPath)) && editor.Data().title=="Async Save Probe",
            "async save publishes chart and index together");
        editor.SetTitle("Easy");
        ok &= Check(files.RequestSave(false,now) && awaitSave() &&
            !editor.Dirty() && editor.Data().difficultyId==difficultyId &&
            fs::exists(fs::path(chartPath)) && library.ChartCount()==2,
            "async rename round trip preserves chart identity");
        installedEasy=fs::path(chartPath);
    }

    // Opening another difficulty does not destroy the live editor until
    // the owner accepts the prepared payload. Cancellation retains it.
    {
        const auto awaitOpen=[&] {
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
            while (files.Loading() && std::chrono::steady_clock::now()<deadline) {
                files.PollOpen();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return !files.Loading();
        };
        editor.SetTitle("Retained draft");
        const auto sourceRevision=song.SourceRevision();
        ok &= Check(files.RequestOpenFromLibrary(installedHard.wstring(),app::EditorTab::Route,error) &&
            files.Loading() && editor.Dirty() && chartPath==installedEasy.wstring(),
            "open worker does not replace current draft before adoption");
        files.CancelOpen();
        ok &= Check(awaitOpen() && editor.Dirty() && editor.Data().title=="Retained draft" &&
            chartPath==installedEasy.wstring() && song.SourceRevision()==sourceRevision,
            "cancelled open preserves live editor and decoder");
        editor.SetTitle("Easy");
        ok &= Check(files.Save(false,now),"restore original focused draft");
        ok &= Check(files.RequestOpenFromLibrary(installedEasy.wstring(),app::EditorTab::Set,error) &&
            awaitOpen() && chartPath==installedEasy.wstring() && !editor.Dirty() &&
            song.SourceRevision()!=sourceRevision,
            "prepared document and decoder commit together");
    }

    // New Difficulty uses the same cancellable preparation owner. It must
    // neither replace the current chart on cancel nor install a file.
    {
        const auto& set=library.Songs().front();
        const auto current=chartPath;
        const auto revision=song.SourceRevision();
        const auto count=library.ChartCount();
        ok &= Check(files.RequestNewDifficulty(set.audioFile.wstring(),set.folder.wstring(),true,error) &&
            files.Loading() && chartPath==current,"new difficulty prepares asynchronously");
        files.CancelOpen();
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        while (files.Loading() && std::chrono::steady_clock::now()<deadline) {
            files.PollOpen();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        ok &= Check(!files.Loading() && chartPath==current && song.SourceRevision()==revision &&
            library.ChartCount()==count,"cancel new difficulty retains the document and catalog");
    }

    // A saved difficulty may have a new filename while the library still
    // holds its old index. Saving it must first rescan, not create a copy.
    {
        const fs::path relocated = installedEasy.parent_path() /
            "Easy-relocated.locus.json";
        std::error_code renameError;
        fs::rename(installedEasy, relocated, renameError);
        ok &= Check(!renameError,
                    "fixture can rename the committed chart externally");
        if (!renameError) {
            chartPath = relocated.wstring();
            ok &= Check(files.Save(false, now) &&
                        chartPath == relocated.wstring() &&
                        library.ChartCount() == 2,
                        "Save rescans a stale library before updating chart");
            int songIndex = -1, difficultyIndex = -1;
            ok &= Check(library.FindChart(relocated, songIndex, difficultyIndex),
                        "committed difficulty found under actual filename");
        }
    }

    app::SongLibrary restarted(profile.root / "Songs");
    ok &= Check(restarted.Refresh(note) && restarted.ChartCount() == 2,
                "Restart > Library sees both saved difficulties");
    const auto& songs = restarted.Songs();
    const auto findTitle = [&](const char* title)
        -> const app::LibraryChart* {
        for (const auto& set : songs)
            for (const auto& item : set.charts)
                if (item.metadata.title == title) return &item;
        return nullptr;
    };
    const auto* savedA = findTitle("Easy");
    const auto* savedB = findTitle("Hard");
    core::LoadedChart savedPayload;
    ok &= Check(savedA && savedB &&
                savedA->metadata.noteCount==2 &&
                savedB->CopyPayload(savedPayload,error) &&
                savedPayload.route.turns.size()==3 &&
                savedPayload.route.tempoMap.size()==2 &&
                savedPayload.route.tempoMap[1].bpm==180.0,
                "Saved drafts survive restart with shared BPM and both note edits");
    if (!savedB || songs.empty() || !ok) return 1;

    // Start the real scored PlayScreenActions controller, deliver device
    // events at their authored audio timestamps, then traverse the normal
    // post-judgement animation and results boundary.
    // The compact catalog holds metadata; chart length cannot be inferred
    // until the selected chart and its audio have been loaded.
    // Exercise the exact production activation path that prepares duration,
    // transfers the BPM map and updates GameSession's stable chart address.
    core::Chart scored = core::MakeDemoChart();
    core::TurnJudge scoredJudge(scored);
    app::GameSession scoredGame(scored, scoredJudge, demo, playback);
    std::string scoredTitle;
    bool scoredCustom = false;
    ok &= Check(app::ActivateLibraryDifficulty(
                    *savedB, {song, loadedAudioPath, scored, scoredTitle,
                              playback, scoredJudge, scoredGame, scoredCustom},
                    now, error) &&
                scoredCustom && scoredTitle == "Hard" &&
                scored.lengthBeats > scored.turns.back().beat &&
                scored.tempoMap.size() == 2 &&
                std::abs(playback.BeatAtAudioSeconds(3.0) - 7.0) < 1e-7,
                "Library > Play prepares audio duration and exact BPM map");
    if (!scoredCustom) {
        std::cerr << "LIBRARY_ACTIVATION_FAIL " << error << '\n';
        return 1;
    }
    app::AppState scoredNav;
    scoredNav.screen = Screen::Play;
    bool scoredCompleted = false;
    app::PlayOutroTransition outro;
    app::PlayScreenActions scoredActions{
        {scoredNav, scoredGame, scoredJudge, demo, playback,
         scoredCustom, scoredCompleted, scored, outro}
    };
    constexpr double startAt = 20.0;
    scoredGame.Start(true, startAt);
    ok &= Check(playback.Playing() && scoredJudge.Counts().Resolved() == 0,
                "Play > starts saved difficulty through scored session");

    std::vector<double> audioSampledAtPress;
    std::vector<bool> outroAfterNote;
    app::DirectionInputEvents hardwareEvents;
    constexpr std::array<int, 4> bindings{{74, 75, 70, 68}}; // J K F D
    hardwareEvents.Configure(bindings);
    double firstDiagonalError = 0.0;
    for (std::size_t noteIndex = 0; noteIndex < scored.turns.size(); ++noteIndex) {
        const auto& turn = scored.turns[noteIndex];
        app::FrameInput keyDown;
        const double songTime = static_cast<double>(
            core::EventTimeMs(scored, turn, savedPayload.offsetSeconds)) / 1000.0;
        const double frameNow = startAt + songTime;
        const unsigned physicalArrows = core::HeadingArrowMask(turn.direction);
        // Physical diagonal components arrive 7ms apart. No second snapshot
        // of IsKeyPressed can reconstruct this when both are in one frame.
        for (std::size_t lane = 0; lane < bindings.size(); ++lane) {
            if ((physicalArrows & (1u << lane)) == 0) continue;
            const double skew = noteIndex == 0 && lane == 1 ? 0.007 : 0.0;
            hardwareEvents.Observe(bindings[lane], true, frameNow + skew);
        }
        keyDown.exactDirectionEvents = true;
        hardwareEvents.DrainInto(keyDown.directionEvents);
        const double deliveredAt = frameNow + 0.008;
        audioSampledAtPress.push_back(playback.AudioSeconds(deliveredAt));
        scoredActions.Update(keyDown, deliveredAt);
        if (noteIndex == 0 && scoredJudge.Last())
            firstDiagonalError = scoredJudge.Last()->timingErrorSeconds;
        outroAfterNote.push_back(outro.Active());
        // Real key-up messages must arrive before a subsequent tap can score.
        for (std::size_t lane = 0; lane < bindings.size(); ++lane)
            if (physicalArrows & (1u << lane))
                hardwareEvents.Observe(bindings[lane], false, deliveredAt + 0.001);
    }
    ok &= Check(std::abs(firstDiagonalError - 0.007) < 1e-7,
                "Windows event stream > GameSession preserves 7ms diagonal skew");
    if (!scoredJudge.AllScorableJudged() || !outro.Active() ||
        scoredJudge.Counts().perfect !=
            static_cast<int>(scoredJudge.ScorableCount())) {
        core::TimedRoute debugRoute;
        const bool routeValid = debugRoute.Compile(
            scored, savedPayload.offsetSeconds);
        std::cerr << "EDITOR_WORKFLOW_DIAGNOSTIC routeValid=" << routeValid
                  << " outroActive=" << outro.Active()
                  << " completed=" << scoredCompleted
                  << " state=" << static_cast<int>(scoredNav.screen)
                  << " judgeReady=" << scoredJudge.AllScorableJudged()
                  << " start=" << startAt
                  << " speed=" << playback.Speed()
                  << " playing=" << playback.Playing()
                  << " paused=" << playback.Paused()
                  << " scorable=" << scoredJudge.ScorableCount()
                  << " resolved=" << scoredJudge.Counts().Resolved()
                  << " perfect=" << scoredJudge.Counts().perfect
                  << " good=" << scoredJudge.Counts().good
                  << " bad=" << scoredJudge.Counts().bad
                  << " miss=" << scoredJudge.Counts().miss
                  << " chartNotes=" << scored.turns.size()
                  << " bpm=" << scored.bpm
                  << " offset=" << savedPayload.offsetSeconds
                  << " introStart="
                  << app::ScoredChartStartSeconds(scored, savedPayload.offsetSeconds)
                  << '\n';
        for (std::size_t i = 0; i < scored.turns.size(); ++i)
            std::cerr << "EDITOR_WORKFLOW_NOTE " << i
                      << " beat=" << scored.turns[i].beat
                      << " ms=" << core::EventTimeMs(
                          scored, scored.turns[i], savedPayload.offsetSeconds)
                      << " audioSampled=" << audioSampledAtPress[i]
                      << " outroAfter=" << outroAfterNote[i]
                      << " heading=" << static_cast<int>(scored.turns[i].direction)
                      << '\n';
    }
    ok &= Check(scoredJudge.AllScorableJudged() && outro.Active() &&
                scoredJudge.Counts().perfect ==
                    static_cast<int>(scoredJudge.ScorableCount()),
                "Play > authored notes including diagonal are all judged Perfect");
    scoredActions.Update({}, startAt + 5.0);
    ok &= Check(scoredCompleted && scoredNav.screen == Screen::Results &&
                !outro.Active(), "last judgement > outro > Results screen");

    const auto* trace=scoredJudge.CompletedReplay();
    const core::ReplayTrace spectatorTrace=trace?*trace:core::ReplayTrace{};
    const auto expectedStats=scoredJudge.Statistics();
    ok &= Check(trace!=nullptr,"completed attempt retains spectator scoring trace");

    app::RunResultsStore results(profile.root / "Results","11111111111111111111111111111111");
    app::CompletedRunContext finish{
        scoredCompleted, false, false,
        {songs[0].id, savedPayload.difficultyId},
        songs[0].title, savedPayload.title,
        scoredJudge.Counts(), scoredJudge.ScorableCount(),
        scoredActions.Transport(startAt + 5.0).practiceSpeed,
        core::ChartGameplayRevision(savedPayload)
    };
    app::RunResult record;
    ok &= Check(app::CaptureCompletedRun(results, finish, record, error) &&
                results.Load(finish.key, error).size() == 1,
                "Play > last judgement > persisted Results on clean profile");
    finish.completedThisFrame = false;
    ok &= Check(!app::CaptureCompletedRun(results, finish, record, error) &&
                results.Load(finish.key, error).size() == 1,
                "Results > historical reentry cannot duplicate completed run");

    // End-to-end identity contract: PLAY saves a result, the real editor
    // renames the difficulty (including its file), then a library restart
    // still resolves the exact same result. Copy is a separate difficulty.
    const std::string playedDifficultyId = finish.key.difficultyId;
    const std::string playedRevision = finish.gameplayRevision;
    ok &= Check(files.OpenFromLibrary(installedHard.wstring(), error) &&
                editor.Data().difficultyId == playedDifficultyId,
                "Open played difficulty before rename");
    editorUi.tab = app::EditorTab::Set;
    sets.SelectDifficultyId(idFor(installedHard));
    ok &= Check(editorUi.tab == app::EditorTab::Set && !sets.HasPending() &&
                sets.CommitDifficultyTitle("Hard Renamed",now) &&
                files.Saving() && waitEditorFiles() && files.TakeSaveCompletion()==std::optional<bool>{true},
                "Song Setup > Rename saves installed clean difficulty after completed PLAY");
    const fs::path renamedHard(chartPath);
    const bool renamed = renamedHard != installedHard;
    app::SongLibrary afterRename(profile.root / "Songs");
    int renamedSong = -1, renamedChart = -1;
    ok &= Check(renamed &&
                afterRename.Refresh(note) &&
                afterRename.FindChart(renamedHard, renamedSong, renamedChart) &&
                afterRename.Songs()[static_cast<std::size_t>(renamedSong)]
                    .charts[static_cast<std::size_t>(renamedChart)]
                    .metadata.difficultyId == playedDifficultyId &&
                afterRename.Songs()[static_cast<std::size_t>(renamedSong)].charts[
                    static_cast<std::size_t>(renamedChart)].gameplayRevision == playedRevision &&
                results.Load({songs[0].id, playedDifficultyId}, error).size() == 1,
                "PLAY result survives actual chart rename and library restart");
    if (renamed) {
        fs::path copied;
        int copySong = -1, copyChart = -1;
        ok &= Check(library.DuplicateDifficulty(renamedHard, copied, error) &&
                    library.FindChart(copied, copySong, copyChart) &&
                    library.Songs()[static_cast<std::size_t>(copySong)].charts[
                        static_cast<std::size_t>(copyChart)].metadata.difficultyId !=
                        playedDifficultyId &&
                    results.Load({songs[0].id,
                        library.Songs()[static_cast<std::size_t>(copySong)].charts[
                        static_cast<std::size_t>(copyChart)].metadata.difficultyId},
                        error).empty(),
                    "Copy difficulty receives independent identity and empty results");
    }
    // A configured rate applies only at an attempt boundary, never to live audio.
    ok &= Check(!scoredGame.VariablePracticeRate(),
                "completed constant-rate attempt remains a fixed-rate result");
    scoredGame.SetRatePercent(50);
    ok &= Check(playback.Speed() == 1.0,
                "pending HT does not mutate the existing attempt");
    scoredGame.Restart(true, startAt + 6.2);
    ok &= Check(playback.Speed() == 0.5 && !scoredGame.VariablePracticeRate(),
                "new HT attempt freezes its rate");
    scoredGame.SetRatePercent(125);
    ok &= Check(playback.Speed() == 0.5,
                "pending DT does not mutate active HT");
    scoredGame.Restart(true, startAt + 7.0);
    ok &= Check(playback.Speed() == 1.25 && !scoredGame.VariablePracticeRate(),
                "new DT attempt freezes its rate");
    // Seek the real GameSession/transport, including paused reconstruction
    // of diagonals, hit statistics and the same non-rescoring replay cursor.
    const double endSeek=static_cast<double>(core::EventTimeMs(
        scored,scored.turns.back(),savedPayload.offsetSeconds))/1000.0+0.1;
    const double seekNow=startAt+10.0;
    ok &= Check(!scoredGame.SeekSpectator(true,0.0,seekNow),
                "live scored play cannot seek");
    core::PlayMods autoplay;
    autoplay.Toggle(core::PlayMod::Autoplay);
    scoredGame.SetMods(autoplay);
    scoredGame.Start(true,seekNow);
    ok &= Check(scoredGame.SeekSpectator(true,endSeek,seekNow+0.1) &&
                scoredJudge.AllScorableJudged() &&
                scoredJudge.Counts().perfect==static_cast<int>(scoredJudge.ScorableCount()) &&
                scoredGame.TakeHitSoundCount()==0,
                "Autoplay forward seek reconstructs exact hits without sounds");
    scoredGame.TogglePause(true,seekNow+0.2);
    ok &= Check(scoredGame.SeekSpectator(true,0.0,seekNow+0.3) &&
                playback.Paused() && scoredJudge.Counts().Resolved()==0 &&
                scoredJudge.MaxCombo()==0,
                "Autoplay backward seek resets judge while retaining pause");
    scoredGame.SetReplay(spectatorTrace);
    scoredGame.Start(true,seekNow+1);
    ok &= Check(scoredGame.SeekSpectator(true,endSeek,seekNow+1.1) &&
                scoredJudge.AllScorableJudged() &&
                scoredJudge.Statistics().maxCombo==expectedStats.maxCombo &&
                std::abs(scoredJudge.Statistics().unstableRate-expectedStats.unstableRate)<1e-7 &&
                scoredGame.TakeHitSoundCount()==0,
                "Replay seek restores recorded timing and combo");
    scoredGame.TogglePause(true,seekNow+1.2);
    ok &= Check(scoredGame.SeekSpectator(true,0.0,seekNow+1.3) &&
                playback.Paused() && scoredJudge.Counts().Resolved()==0 &&
                scoredGame.SeekSpectator(true,endSeek,seekNow+1.4) &&
                scoredJudge.Statistics().maxCombo==expectedStats.maxCombo &&
                scoredJudge.AllScorableJudged() && scoredGame.TakeHitSoundCount()==0,
                "Replay rewind then forward seek reproduces the same result");
    scoredGame.Stop(true);
    scoredGame.ClearReplay();
    pickedTaiko=sources/"Tuning.osu";
    {
        std::ofstream out(pickedTaiko);
        out<<"osu file format v14\n[General]\nMode:1\n[Metadata]\nVersion:Tuning fixture\n"
               "[TimingPoints]\n0,500,4,2,0,100,1,0\n[HitObjects]\n";
        for (int i=1;i<=8;++i) out<<"0,0,"<<400*i<<",1,4\n";
    }
    const auto countBefore=library.ChartCount();
    sets.Request(app::EditorSetAction::Import);
    sets.EditTaiko({app::TaikoEditKind::Expand});
    sets.EditTaiko({app::TaikoEditKind::Weight,static_cast<int>(core::TaikoWeight::Diagonals),0});
    app::FrameInput importApproval;
    importApproval.editorTest=true;
    editorNavigation.Handle(importApproval,app::ConfirmationChoice::Approve);
    ok &= Check(!importApproval.editorTest && editorNavigation.HasPrompt() &&
                sets.ImportBusy() && sets.HasPending() && library.ChartCount()==countBefore,
                "import does not publish on the UI call");
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
    while (sets.ImportBusy() && std::chrono::steady_clock::now()<deadline) {
        sets.PollImport();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ok &= Check(!sets.ImportBusy() && !sets.HasPending(),"import completion retires modal");
    bool importedSingles=false;
    for (const auto& set:library.Songs()) for (const auto& chart:set.charts) {
        core::LoadedChart payload;
        if (!chart.CopyPayload(payload,error) || payload.title!="Tuning fixture") continue;
        importedSingles=payload.route.turns.size()==8 && std::none_of(payload.route.turns.begin(),
            payload.route.turns.end(),[](const auto& turn){return core::IsDiagonal(turn.direction);});
    }
    ok &= Check(library.ChartCount()==countBefore+1 && importedSingles,
                "import controller applies edited weights to installed difficulty");
    sets.Request(app::EditorSetAction::Import);
    sets.EditTaiko({app::TaikoEditKind::Reset});
    ok &= Check(sets.Pending() && sets.Pending()->taiko==core::TaikoOptions{},"reset pending import");
    app::FrameInput cancelImport;
    editorNavigation.Handle(cancelImport,app::ConfirmationChoice::Cancel);
    sets.Request(app::EditorSetAction::Import);
    ok &= Check(sets.Pending() && sets.Pending()->taiko.weights.Value(core::TaikoWeight::Diagonals)==0 &&
                !sets.Pending()->tuning.expanded && library.ChartCount()==countBefore+1,
                "cancelled reset keeps the previously accepted import settings");
    app::FrameInput closeImport;
    closeImport.closeRequested=true;
    editorNavigation.Handle(closeImport,app::ConfirmationChoice::None);
    ok &= Check(closeImport.closeRequested && !editorNavigation.HasPrompt(),
                "OS close retires unstarted import before global quit");
    // Structural SET commands use a single disk job and only publish
    // through the owner. Delete/restore must preserve independent IDs.
    {
        const auto awaitStructural=[&] {
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(15);
            while ((sets.MutationBusy() || files.Busy()) &&
                    std::chrono::steady_clock::now()<deadline) {
                sets.PollMutation();
                files.PollOpen();
                files.PollSave();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return !sets.MutationBusy() && !files.Busy();
        };
        editorUi.tab=app::EditorTab::Set;
        const auto originalPath=chartPath;
        const auto originalId=editor.Data().difficultyId;
        const auto initialCount=library.ChartCount();
        editorUi.setSelectedId=originalId;
        sets.Request(app::EditorSetAction::Duplicate);
        if (sets.HasPending()) sets.Confirm(true,false);
        ok &= Check(sets.MutationBusy() && library.ChartCount()==initialCount &&
            chartPath==originalPath,"copy does not publish on requesting frame");
        ok &= Check(awaitStructural() && library.ChartCount()==initialCount+1 &&
            editor.Data().difficultyId!=originalId && chartPath!=originalPath,
            "copy publishes independent difficulty and asynchronously opens it");
        const auto copiedPath=fs::path(chartPath);
        const auto copiedId=editor.Data().difficultyId;
        editorUi.setSelectedId=copiedId;
        sets.Request(app::EditorSetAction::DeleteDifficulty);
        sets.Confirm(true,false);
        ok &= Check(sets.MutationBusy() && library.ChartCount()==initialCount+1 &&
            chartPath==copiedPath.wstring(),"delete starts without discarding live document");
        ok &= Check(awaitStructural() && !fs::exists(copiedPath) &&
            library.ChartCount()==initialCount && chartPath!=copiedPath.wstring(),
            "committed deletion retires deleted draft");
        sets.Request(app::EditorSetAction::Restore);
        ok &= Check(sets.MutationBusy() && awaitStructural() &&
            fs::exists(copiedPath) && library.ChartCount()==initialCount+1,
            "restore publishes on worker completion");
    }
    return ok ? 0 : 1;
}
