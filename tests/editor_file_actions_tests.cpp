#include "app/editor_file_actions.h"
#include "app/chart_filename.h"
#include "app/editor_set_controller.h"
#include "app/chart_editor_ui.h"
#include "app/chart_playback.h"
#include "app/editor_document.h"
#include "app/local_music.h"
#include "app/menu_ui.h"
#include "app/song_library.h"
#include "app/song_set_storage.h"
#include "core/chart_editor.h"

#include <filesystem>
#include <fstream>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>

using namespace locus;

namespace {
int openCalls = 0, audioCalls = 0, saveCalls = 0;
double mockedNow() { return 42.75; }
app::ImportPickResult CanceledImport() { return {{}, {}, true}; }
app::MusicPickResult CanceledChart() { ++openCalls; return {{}, {}, true}; }
app::MusicPickResult MissingChart() {
    ++openCalls; return {L"missing-chart-for-editor-actions.locus.json", {}, false};
}
app::MusicPickResult MissingAudio() {
    ++audioCalls; return {L"missing-audio-for-editor-actions.wav", {}, false};
}
app::MusicPickResult CanceledSave(const std::wstring&) {
    ++saveCalls; return {{}, {}, true};
}
bool Check(bool ok, const char* description) {
    if (!ok) std::cerr << "EDITOR_FILE_ACTIONS_FAIL " << description << '\n';
    return ok;
}
}

int main() {
    bool ok = true;
    const auto namingFolder = std::filesystem::temp_directory_path() /
        ("locus-name-plan-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(namingFolder);
    const auto originalFile = namingFolder / L"Original.locus.json";
    { std::ofstream(originalFile) << "original"; }
    { std::ofstream(namingFolder / L"Changed.locus.json") << "other"; }
    { std::ofstream(namingFolder / L"Changed-2.locus.json") << "other2"; }
    std::error_code filenameError;
    ok &= Check(app::RenamedChartFilePath(
                    originalFile, "Changed", filenameError) ==
                    namingFolder / L"Changed-3.locus.json" &&
                !filenameError &&
                app::RenamedChartFilePath(
                    originalFile, u8"Сложность Ё", filenameError).filename() ==
                    std::filesystem::u8path(u8"Сложность Ё.locus.json") &&
                app::RenamedChartFilePath(
                    originalFile, "Original", filenameError) == originalFile,
                "rename creates a collision-free UTF-8 title filename");
    std::filesystem::remove_all(namingFolder, filenameError);

    core::ChartEditor editor;
    editor.SetTitle("UNSAVED CHART");
    app::EditorUiState ui;
    ui.tab = app::EditorTab::Set;
    app::LocalMusic song;
    app::ChartPlayback playback(song);
    std::wstring chartPath = L"original.locus.json";
    std::wstring audioPath = L"original.wav";
    std::wstring loadedAudioPath = L"previous-song.wav";
    int previewBeat = 6;
    std::string status = "WORKING DRAFT";
    app::SongLibrary library(
        std::filesystem::temp_directory_path() / "locus-editor-file-actions-test-uninstalled");
    app::SongSelectUi libraryUi;
    libraryUi.notice = "OLD LIBRARY NOTICE";
    std::string menuStatus = "OLD LIBRARY STATUS";
    const app::EditorFileContext context{
        editor, ui, song, playback, chartPath, audioPath, loadedAudioPath,
        previewBeat, status, library, libraryUi, menuStatus
    };
    double now = 1.0;
    std::string error;

    app::EditorFileActions canceled{
        context, {CanceledChart, MissingAudio, CanceledSave, mockedNow}};
    canceled.Open(now, error);
    ok &= Check(openCalls == 1 && now == 42.75 &&
                status == "WORKING DRAFT" && editor.Dirty() &&
                editor.Data().title == "UNSAVED CHART" &&
                chartPath == L"original.locus.json" &&
                audioPath == L"original.wav" && previewBeat == 6,
                "canceling Open preserves the unsaved editor and selection");

    app::EditorFileActions failed{
        context, {MissingChart, MissingAudio, CanceledSave, mockedNow}};
    failed.Open(now, error);
    ok &= Check(openCalls == 2 && !error.empty() &&
                status.find("OPEN FAILED: ") == 0 &&
                editor.Dirty() && editor.Data().title == "UNSAVED CHART" &&
                chartPath == L"original.locus.json" &&
                loadedAudioPath == L"previous-song.wav",
                "failed Open cannot replace the active draft or song");

    failed.AttachAudio(now);
    ok &= Check(audioCalls == 1 && status.find("SONG FAILED: ") == 0 &&
                editor.Data().title == "UNSAVED CHART" &&
                audioPath == L"original.wav" &&
                loadedAudioPath == L"previous-song.wav" &&
                !song.Ready(),
                "failed audio attachment is non-destructive");

    failed.RequestAttachAudio(now);
    ok &= Check(failed.Loading() && audioCalls==2 &&
                editor.Data().title=="UNSAVED CHART",
                "audio attachment begins without replacing the document");
    const auto attachmentDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while (failed.Loading() && std::chrono::steady_clock::now()<attachmentDeadline) {
        failed.PollOpen();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ok &= Check(!failed.Loading() && status.find("SONG FAILED: ")==0 &&
                editor.Dirty() && audioPath==L"original.wav" &&
                loadedAudioPath==L"previous-song.wav" && !song.Ready(),
                "async failed audio attachment is non-destructive");

    const int beforePicker = saveCalls;
    failed.Save(true, now);
    ok &= Check(saveCalls == beforePicker && status.find("SAVE FAILED: ") == 0 &&
                chartPath == L"original.locus.json" && editor.Dirty() &&
                menuStatus == "OLD LIBRARY STATUS" &&
                libraryUi.notice == "OLD LIBRARY NOTICE",
                "missing audio rejects save before displaying native Save As");

    int previewMs = -9;
    ok &= Check(app::ParseSongPreviewMs("12567", previewMs) &&
                previewMs == 12567 &&
                app::ParseSongPreviewMs("3600000", previewMs) &&
                previewMs == 3600000 &&
                !app::ParseSongPreviewMs("-1", previewMs) &&
                !app::ParseSongPreviewMs("12.5", previewMs) &&
                !app::ParseSongPreviewMs("3600001", previewMs) &&
                !app::ParseSongPreviewMs("", previewMs) &&
                previewMs == 3600000,
                "preview field accepts exact whole milliseconds and rejects invalid values");

    // The clipboard belongs to the editor workspace, not the active
    // difficulty. Opening a fresh draft retains the copied note pattern.
    editor.SelectBeat(3);
    editor.PutTurn(core::Heading::UpRight);
    ui.clipboard = editor.CopyTurns(3, 3);
    ui.rangeFirst = 3;
    ui.rangeLast = 3;
    ui.comparisonFiles.emplace_back("old-reference.locus.json");
    ok &= Check(ui.clipboard.notes.size() == 1 &&
                ui.clipboard.notes.front().direction == core::Heading::UpRight,
                "copy captures source difficulty before replacing the draft");
    // The global dirty-document guard approves this action BEFORE calling
    // NewDraft(). The operation itself must fully detach the old song.
    failed.NewDraft();
    ok &= Check(!editor.Dirty() && editor.Data().title != "UNSAVED CHART" &&
                !song.Ready() && chartPath.empty() && audioPath.empty() &&
                loadedAudioPath.empty() && previewBeat == 0 &&
                status == "SONG SETUP - ATTACH AUDIO TO BEGIN" &&
                ui.tab == app::EditorTab::Set &&
                ui.rangeFirst == -1 && ui.rangeLast == -1 &&
                ui.comparisonFiles.empty() &&
                ui.clipboard.notes.size() == 1 &&
                ui.clipboard.notes.front().direction == core::Heading::UpRight,
                "new draft resets UI and files but retains copied pattern");
    ok &= Check(editor.SelectBeat(5) &&
                editor.PasteTurns(5, ui.clipboard) &&
                editor.Data().route.turns.size() == 1 &&
                editor.Data().route.turns[0].direction == core::Heading::UpRight,
                "copied note can be pasted into the next chart draft");

    // Loading a library chart is also non-destructive on failure, and never
    // invokes a native picker (the library already has the chart path).
    editor.SetTitle("SECOND DRAFT");
    ok &= Check(!failed.OpenFromLibrary(
                    L"missing-library-chart.locus.json", error) &&
                editor.Data().title == "SECOND DRAFT" && editor.Dirty() &&
                chartPath.empty() && status == "SONG SETUP - ATTACH AUDIO TO BEGIN",
                "failed library edit retains the current unsaved draft");
    app::EditorSetController setControl{
        {library, failed, editor, ui, chartPath, status, libraryUi, menuStatus},
        {CanceledImport, CanceledSave}
    };
    ok &= Check(!setControl.View().managed &&
                failed.ActiveSetFolder().empty(),
                "uninstalled draft has no Song Set");
    setControl.Request(app::EditorSetAction::DeleteSongSet);
    ok &= Check(!setControl.HasPending() &&
                status.find("SET FAILED: ") == 0,
                "uninstalled chart cannot accidentally delete library files");
    ok &= Check(app::EditorSetNeedsConfirmation({
                    app::EditorSetAction::Open, {}, {}, true}) &&
                app::EditorSetNeedsConfirmation({
                    app::EditorSetAction::DeleteSongSet, {}, {}, false}) &&
                !app::EditorSetNeedsConfirmation({
                    app::EditorSetAction::Export, {}, {}, false}),
                "destructive and dirty-draft actions require confirmation");
    // Actual controller wiring: a managed Song Set must open a chart from
    // one row click (with unsaved confirmation), and COMPARE+ must respond
    // through the same native pointer path, not only a pure helper.
    const auto fixture = std::filesystem::temp_directory_path() /
        ("locus-editor-set-click-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto source = fixture / "source";
    std::filesystem::create_directories(source);
    { std::ofstream(source / "song.wav", std::ios::binary) <<
          "RIFF-song-set-test-audio-v1"; }
    const auto writeDifficulty = [&](const char* file, const char* title) {
        const std::string json =
            std::string("{") +
            "\"formatVersion\":4," +
            "\"title\":\"" + title + "\"," +
            "\"audioPath\":\"song.wav\"," +
            "\"bpm\":120,\"offsetMs\":0,\"tempoMap\":[{\"timeMs\":0,\"bpm\":120}]," +
            "\"ticksPerBeat\":1,\"snapDivision\":1," +
            "\"grid\":{\"width\":8,\"height\":8}," +
            "\"start\":{\"x\":3,\"y\":3,\"heading\":\"r\"}," +
            "\"previewLeadBeats\":4," +
            "\"turns\":[{\"timeMs\":1000,\"heading\":\"u\"}]}";
        std::ofstream(source / file, std::ios::binary) << json;
    };
    writeDifficulty("Easy.locus.json", "Easy");
    writeDifficulty("Hard.locus.json", "Hard");
    app::SongLibrary managedLibrary(fixture / "Songs");
    std::string managedNote, managedError;
    std::filesystem::path installedEasy, installedHard;
    const bool setup =
        managedLibrary.Refresh(managedNote) &&
        managedLibrary.Import(source / "Easy.locus.json",
                              installedEasy, managedError) &&
        managedLibrary.Import(source / "Hard.locus.json",
                              installedHard, managedError);
    if (!setup) std::cerr << "EDITOR_FIXTURE_SETUP_ERROR " << managedError << '\n';
    ok &= Check(setup && managedLibrary.ChartCount() == 2,
                "managed two-chart fixture is ready");
    if (setup) {
        std::wstring activePath = installedEasy.wstring();
        ui.tab = app::EditorTab::Set;
        const app::EditorFileContext managedContext{
            editor, ui, song, playback, activePath, audioPath,
            loadedAudioPath, previewBeat, status, managedLibrary,
            libraryUi, menuStatus};
        app::EditorFileActions managedFiles{
            managedContext,
            {CanceledChart, MissingAudio, CanceledSave, mockedNow}};
        app::EditorSetController managedSet{
            {managedLibrary, managedFiles, editor, ui, activePath,
             status, libraryUi, menuStatus},
            {CanceledImport, CanceledSave}};
        const auto view = managedSet.View();
        ok &= Check(view.managed && view.difficulties.size() == 2 &&
                    view.current == 0 &&
                    view.bpm == managedLibrary.Songs()[0].bpm &&
                    view.offsetMs == managedLibrary.Songs()[0].offsetMs,
                    "active Song Set is available on SET and ROUTE");
        ok &= Check(managedSet.SelectDifficultyId(view.difficultyIds[1]) &&
                    !managedSet.HasPending() && editor.Dirty(),
                    "first native selection selects without dirty guard");
        managedSet.SelectDifficultyId(view.difficultyIds[1]);
        ok &= Check(managedSet.HasPending() && editor.Dirty() &&
                    activePath == installedEasy.wstring(),
                    "SET opens a standalone difficulty only after dirty-draft confirmation");
        managedSet.Confirm(false, true);
        app::EditorControls preview;
        const auto waitMutation=[&] {
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
            while (managedSet.MutationBusy() && std::chrono::steady_clock::now()<deadline) {
                managedSet.PollMutation();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return !managedSet.MutationBusy();
        };
        preview.previewMsValue="750";
        const auto previousPreview=managedLibrary.Songs()[0].previewStartMs;
        managedSet.HandleControls(preview);
        ok &= Check(managedSet.MutationBusy() && managedLibrary.Songs()[0].previewStartMs==previousPreview &&
                    waitMutation() && managedLibrary.Songs()[0].previewStartMs==750,
                    "semantic preview value updates Song Set");
        const auto setId=managedLibrary.Songs()[0].id;
        ok &= Check(managedSet.CommitMetadata(app::EditorSetField::Artist,"Artist probe",setId) &&
            managedSet.MutationBusy() && waitMutation() &&
            managedLibrary.Songs()[0].artist=="Artist probe",
            "metadata updates only after owner adopts worker result");
        preview.previewMsValue="invalid";
        managedSet.HandleControls(preview);
        ok &= Check(managedLibrary.Songs()[0].previewStartMs==750,
                    "invalid preview value preserves saved metadata");
        // No side effect or hidden draft should be created by that failure.
        ok &= Check(managedFiles.AnyDirty() &&
                    !managedFiles.ParkedEditor(installedEasy) &&
                    !managedFiles.ParkedEditor(installedHard),
                    "failed comparison focus never parks or destroys editors");

        // The controller (not just the pure helper) must commit AUDIO
        // table edits to the actual Song Set manifest and all difficulties.
        ui.tab = app::EditorTab::Set;
        ok &= Check(editor.SetSongDuration(10.0), "tempo edit has audio duration");
        app::EditorControls nativeTempo;
        nativeTempo.tempoRow=0;
        nativeTempo.tempoBpm=true;
        nativeTempo.tempoValue="170.5";
        managedSet.HandleControls(nativeTempo);
        ok &= Check(managedSet.TempoMutationPending() && editor.Data().route.bpm!=170.5 &&
                    waitMutation(),"BPM validation and write do not mutate draft before adoption");
        const auto& firstTempo=managedLibrary.Songs()[0].tempoMap;
        ok &= Check(firstTempo.size()==1 && firstTempo[0].bpm==170.5 &&
                    editor.Data().route.bpm==170.5,
                    "editing BPM updates whole pack and current draft");
        nativeTempo.tempoValue = "171.25";
        managedSet.HandleControls(nativeTempo);
        ok &= Check(waitMutation() && managedLibrary.Songs()[0].tempoMap[0].bpm == 171.25 &&
                    editor.Data().route.bpm == 171.25,
                    "native tempo field commits through the same shared timing validator");
        nativeTempo.tempoValue = "not a number";
        managedSet.HandleControls(nativeTempo);
        ok &= Check(managedLibrary.Songs()[0].tempoMap[0].bpm == 171.25,
                    "invalid native tempo value does not modify the set or trap focus");
        nativeTempo.tempoValue = "170.5";
        managedSet.HandleControls(nativeTempo);
        ok &= Check(waitMutation(),"restore BPM before marker insert");
        editor.SelectBeat(4);
        app::EditorControls addTempo;
        addTempo.tempoAdd=true;
        managedSet.HandleControls(addTempo);
        ok &= Check(waitMutation(),"marker insertion committed");
        const auto& twoTempo = managedLibrary.Songs()[0].tempoMap;
        ok &= Check(twoTempo.size() == 2 &&
                    twoTempo[1].timeMs > twoTempo[0].timeMs &&
                    twoTempo[1].bpm == 170.5,
                    "ADD creates pack-wide BPM marker at selected timestamp");
        app::SongSetManifest storedTempo;
        ok &= Check(app::LoadSongSetManifest(
                         installedEasy.parent_path() / "set.locus.json",
                         storedTempo, managedError) &&
                    storedTempo.tempoMap == twoTempo,
                    "AUDIO BPM table writes every marker to disk");

        ui.tab = app::EditorTab::Route;
        app::EditorControls clickCompare;
        clickCompare.compareAction=app::ComparePickerAction::Toggle;
        managedSet.HandleControls(clickCompare);
        ok &= Check(ui.comparisonPickerOpen,
                    "real managed Song Set COMPARE+ opens on first click");
        clickCompare.compareAction=app::ComparePickerAction::Select;
        clickCompare.compareFile=installedHard;
        managedSet.HandleControls(clickCompare);
        ok &= Check(ui.comparisonFiles.size() == 1 &&
                    ui.comparisonFiles.front() == installedHard,
                    "real comparison picker selects sibling chart by click");
        // Clean reference panes can close immediately; only a dirty parked
        // chart needs the Save / Discard / Cancel modal.
        ok &= Check(managedFiles.RequestCloseComparison(installedHard) &&
                    ui.comparisonFiles.empty() &&
                    managedFiles.PendingClose().empty() &&
                    editor.Dirty(),
                    "closing a clean reference never affects focused dirty draft");

        // A rejected shared tempo update after user Undo must restore the
        // same action via Redo, not accidentally undo an earlier note edit.
        editor.NewDraft();
        editor.SetSongDuration(10.0);
        ok &= Check(editor.SetBpm(150.0) &&
                    managedLibrary.SetSongTempoMap(
                        0, {{0, 150.0}}, nullptr, managedError),
                    "create a shared tempo history for rollback regression");
        {
            std::ofstream changed(installedEasy, std::ios::app);
            changed << ' '; // invalidate the library's size/mtime cache
        }
        ok &= Check(editor.Undo() &&
                    editor.Data().route.bpm == 120.0 &&
                    managedSet.SyncSongTiming(app::EditorHistoryOperation::Undo) &&
                    managedSet.TempoMutationPending() && waitMutation() &&
                    editor.Data().route.bpm == 150.0 &&
                    !editor.CanRedo(),
                    "failed tempo publication reverses user Undo via Redo");
    }
    std::error_code fixtureError;
    std::filesystem::remove_all(fixture, fixtureError);

    if (!ok) return 1;
    std::cout << "EDITOR_FILE_ACTIONS_PASS cancel=1 open=1 attach=1 save=1 new=1\n";
    return 0;
}
