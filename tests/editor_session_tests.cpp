#include "app/editor_session.h"
#include "app/editor_screen_actions.h"
#include "app/chart_playback.h"
#include "app/chart_editor_layout.h"
#include "app/demo_transport.h"
#include "app/game_session.h"
#include "app/local_music.h"
#include "core/judgement.h"
#include "core/route.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <string>

namespace {
bool Check(bool value, const char* message) {
    if (!value) std::cerr << "EDITOR_SESSION_FAIL " << message << '\n';
    return value;
}
} // namespace

int main() {
    using namespace locus;
    bool ok = true;
    core::LoadedChart source;
    source.route = core::MakeDemoChart();
    source.title = "Practice fixture";
    source.audioPath = "song.wav";
    source.offsetSeconds = 0.25;

    app::EditorTestPlan plan;
    plan.chart.title = "UNMODIFIED";
    std::string error;
    ok &= Check(app::PrepareEditorTest(source, 2.0, 24.0, plan, error) &&
                error.empty() &&
                plan.chart.title == "Practice fixture" &&
                std::abs(plan.exactBeat - 3.5) < 1e-8 &&
                plan.firstScoredBeat == 4 &&
                plan.audioSeconds == 2.0,
                "TEST maps audio timestamp to next scored turn without rounding audio");
    const auto validPlan = plan.chart.title;
    auto legacy=source;
    legacy.route.turns.front().direction=core::Heading::Left;
    ok &= Check(!app::PrepareEditorTest(legacy,2.0,24.0,plan,error) &&
                error.find("180-DEGREE")!=std::string::npos && plan.chart.title==validPlan,
                "TEST rejects legacy direct reversals without replacing active plan");
    ok &= Check(!app::PrepareEditorTest(
                    source, 2.0, 0.0, plan, error) &&
                !error.empty() && plan.chart.title == validPlan,
                "invalid audio duration leaves the prepared test plan intact");
    ok &= Check(!app::PrepareEditorTest(
                    source, 24.0, 24.0, plan, error) &&
                !error.empty() && plan.chart.title == validPlan,
                "TEST at song end is invalid without mutating plan");
    ok &= Check(!app::PrepareEditorTest(
                    source, std::numeric_limits<double>::quiet_NaN(),
                    24.0, plan, error) && !error.empty(),
                "NaN playhead cannot enter scored TEST");

    core::ChartEditor editor;
    app::EditorUiState ui;
    app::LocalMusic music;
    app::ChartPlayback playback(music);
    std::wstring editorAudioPath;
    int previewOrigin = 0;
    std::string status;
    app::EditorSession session{
        editor, ui, playback, music, editorAudioPath, previewOrigin, status
    };

    // No sound device exists in CTest. Preview must reject rather than
    // starting a fake stream or moving the current editor timeline.
    app::EditorControls toggle;
    toggle.previewToggle = true;
    session.ApplyControls(toggle,1.0);
    ok &= Check(!playback.Playing() &&
                status == "NO SONG - CLICK LOAD SONG / PRESS O" &&
                previewOrigin == 0,
                "preview without attached audio leaves timeline and decoder untouched");

    const core::Chart stableChart = core::MakeDemoChart();
    core::Chart activeChart = stableChart;
    core::TurnJudge judge(activeChart);
    app::DemoTransport demo;
    app::GameSession game(activeChart, judge, demo, playback);
    game.SetTestOrigin({3.0, 4});
    bool customChart = false;
    std::string title = "EXISTING CHART";
    app::EditorTestTarget target{activeChart, title, judge, game, customChart};
    ok &= Check(!session.RequestTest(3.0,0,error) &&
                status == "TEST NEEDS AUDIO - CLICK LOAD SONG" &&
                activeChart.turns.size() == stableChart.turns.size() &&
                title == "EXISTING CHART" && !customChart &&
                game.IsEditorTest(),
                "TEST without audio preserves active scoring state");

    // A snapped editor selection is the preview's restart origin. Merely
    // changing the UI without a loaded song must never begin a stream.
    editor.SelectBeat(5);
    app::EditorControls rate;
    rate.speedPercent=37;
    session.ApplyControls(rate,3.8);
    ok &= Check(ui.previewRatePercent==37 && std::abs(playback.Speed()-.37)<1e-9,
                "numeric rate is the sole preview speed command");
    rate.speedPercent=151;
    session.ApplyControls(rate,3.9);
    ok &= Check(ui.previewRatePercent==37,"invalid rate preserves transport");
    rate.speedPercent=100;
    session.ApplyControls(rate,3.95);
    session.ApplyControls({}, 4.0);
    ok &= Check(previewOrigin == 0 || previewOrigin == 5,
                "idle update cannot make preview position invalid");
    session.UpdatePreview(4.5);
    ok &= Check(!playback.Playing(), "editor transport stays stopped on idle tick");

    // After clicking an adjacent comparison pane, no audio is running.
    // Idle frames must retain the precise shared cursor despite the target
    // chart's nearest authoring tick having slightly different song time.
    ok &= Check(editor.SetSongDuration(16.0) &&
                editor.SelectBeat(14), "prepare stopped editor at nonzero time");
    ui.focusSongSeconds = 7.125;
    const auto focused=session.SampleRenderClock(4.9);
    ok &= Check(!focused.playing && focused.songSeconds==7.125 &&
                std::abs(focused.tick-14.25)<1e-9 &&
                editor.SelectedBeat()==14,
                "render clock preserves fractional shared focus time");
    app::ChartClockFrame audio;
    audio.judgeSeconds=4.0;
    audio.visualSeconds=4.125;
    audio.practiceRate=.5;
    audio.playing=true;
    audio.paused=true;
    const auto playing=app::ProjectEditorRenderClock(editor,ui,audio);
    ok &= Check(playing.playing && playing.paused && playing.practiceRate==.5 &&
                playing.songSeconds==4.125 &&
                std::abs(playing.tick-8.25)<1e-9 &&
                editor.SelectedBeat()==14,
                "preview render clock uses visual audio sample over exact focus and judgement");
    session.ApplyControls({}, 5.0);
    ok &= Check(std::abs(ui.focusSongSeconds - 7.125) < 1e-9 &&
                editor.SelectedBeat() == 14 && !playback.Playing(),
                "idle editor keeps exact song-time focus anchor after switching");
    app::EditorControls stepAfterFocus;
    stepAfterFocus.nextBeat = true;
    session.ApplyControls(stepAfterFocus, 5.1);
    ok &= Check(editor.SelectedBeat() == 15 &&
                std::isnan(ui.focusSongSeconds),
                "explicit cursor navigation releases focus anchor normally");
    const auto snapped=session.SampleRenderClock(5.1);
    ok &= Check(snapped.tick==15 && snapped.songSeconds==editor.AudioSecondsAtBeat(15),
                "render clock falls back to selected tick after navigation");
    // Clicking an already-selected beat must also release the carried exact
    // cursor (otherwise the time would appear stuck between ticks).
    editor.SelectBeat(14);
    ui.focusSongSeconds = 7.125;
    app::EditorControls rulerClick;
    rulerClick.mouseClick = true;
    rulerClick.mouse = {app::detail::kPlayheadX,
                        app::detail::kTimelineY + 10.0f};
    session.ApplyControls(rulerClick, 5.2);
    ok &= Check(editor.SelectedBeat() == 14 &&
                std::isnan(ui.focusSongSeconds),
                "manual ruler click resumes normal snapped-time navigation");
    ui.layout.native=true;
    ui.layout.timeline={1300,100,500,60};
    editor.SelectBeat(14);
    ui.focusSongSeconds=7.125;
    rulerClick.mouse={app::detail::PlayheadX(ui),110};
    session.ApplyControls(rulerClick,5.25);
    ok &= Check(editor.SelectedBeat()==14 && std::isnan(ui.focusSongSeconds),
                "measured ruler click releases exact cursor without changing tick");
    ui.focusSongSeconds=7.125;
    rulerClick.mouse={app::detail::kPlayheadX,app::detail::kTimelineY+10.0f};
    session.ApplyControls(rulerClick,5.26);
    ok &= Check(std::abs(ui.focusSongSeconds-7.125)<1e-9,
                "retired ruler location cannot release native focus anchor");
    const bool dirty=editor.Dirty();
    app::EditorControls seek;
    seek.seekSongTimeMs=7125;
    session.ApplyControls(seek,5.3);
    ok &= Check(std::abs(ui.focusSongSeconds-7.125)<1e-9 &&
                editor.Dirty()==dirty && !playback.Playing(),
                "typed milliseconds preserve exact cursor without editing notes");
    seek.seekSongTimeMs=17000;
    session.ApplyControls(seek,5.4);
    ok &= Check(std::abs(ui.focusSongSeconds-7.125)<1e-9 && ui.feedbackError,
                "out of range time does not move cursor");
    // Editor file actions have a pure priority policy, testable without UI.
    app::FrameInput command{};
    ok &= Check(app::ChooseEditorCommand(command) ==
                    app::EditorFileCommand::None,
                "idle editor frame performs no file operation");
    command.editor.attachAudio=true;
    ok &= Check(app::ChooseEditorCommand(command) ==
                    app::EditorFileCommand::AttachAudio,
                "LOAD SONG requests audio attachment");
    command={};
    command.editorTest=true;
    command.editorSave = true;
    ok &= Check(app::ChooseEditorCommand(command) ==
                    app::EditorFileCommand::Save,
                "save wins over simultaneous TEST button");
    command.editorSaveAs = true;
    ok &= Check(app::ChooseEditorCommand(command) ==
                    app::EditorFileCommand::SaveAs,
                "Save As is a distinct operation");
    command.editorNew = true;
    ok &= Check(app::ChooseEditorCommand(command) ==
                    app::EditorFileCommand::NewDraft,
                "New Draft takes precedence over competing shortcuts");
    command={};
    command.editorTest=true;
    ok &= Check(app::ChooseEditorCommand(command) ==
                    app::EditorFileCommand::TestPlay,
                "editor TEST command is dispatched independently");
    if (!ok) return 1;
    std::cout << "EDITOR_SESSION_PASS test-plan=1 preview=1 failed-test=1\n";
    return 0;
}
