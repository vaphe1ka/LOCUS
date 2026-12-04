#include "app/library_launch_actions.h"

#include "app/editor_file_actions.h"
#include "app/game_session.h"
#include "app/library_playback.h"
#include "app/chart_playability.h"
#include "app/screen_flow.h"
#include "core/judgement.h"

namespace locus::app {

bool LaunchLibrarySelection(const LibraryLaunchContext& ctx,
                            const MenuEvents& event, double now,
                            AsyncLibraryPlay& preparation) {
    (void)now;
    const LibraryLaunchIntent intent =
        ChooseLibraryLaunch(event, ctx.library, ctx.ui);
    if (intent.kind!=LibraryLaunchKind::None && intent.kind!=LibraryLaunchKind::PlayChart && intent.kind!=LibraryLaunchKind::PlayInstalled)
        preparation.Cancel();
    switch (intent.kind) {
        case LibraryLaunchKind::None:
            return false;
        case LibraryLaunchKind::ReadOnly:
            ctx.ui.notice="DOWNLOADED PUBLICATION IS READ-ONLY";
            return false;
        case LibraryLaunchKind::NewDifficulty:
            if (ctx.editorFiles.AnyDirty()) {
                ctx.ui.notice = "UNSAVED CHARTS RESTORED IN EDITOR; SAVE OR DISCARD FIRST";
                ctx.app.screen = Screen::Editor;
                return false;
            }
            if (intent.folder.empty()) {
                ctx.ui.notice = "SELECT AN INSTALLED SONG FIRST";
            } else if (ctx.editorFiles.RequestNewDifficulty(
                    intent.audio.wstring(),intent.folder.wstring(),true,ctx.error)) {
                ctx.app.screen = Screen::Editor;
            } else {
                ctx.ui.notice = "NEW DIFFICULTY FAILED: " + ctx.error;
            }
            return false;
        case LibraryLaunchKind::EditDraft:
            ctx.app.screen = Screen::Editor;
            return false;
        case LibraryLaunchKind::EditChart:
            if (ctx.editorFiles.AnyDirty()) {
                ctx.ui.notice = "UNSAVED CHARTS RESTORED IN EDITOR; SAVE OR DISCARD FIRST";
                ctx.app.screen = Screen::Editor;
                return false;
            }
            if (ctx.editorFiles.RequestOpenFromLibrary(intent.chart.wstring(),
                    EditorTab::Set,ctx.error))
                ctx.app.screen = Screen::Editor;
            else
                ctx.ui.notice = "EDIT FAILED: " + ctx.error;
            return false;
        case LibraryLaunchKind::PlayDemo:
            if (!ValidatePlayableRoute(ctx.session.demoChart,ctx.error,ctx.ui.mods.flags,ctx.ui.mods.randomSeed)) {
                ctx.ui.notice="PLAY FAILED: "+ctx.error;
                return false;
            }
            ctx.session.gameSession.SetMods(ctx.ui.mods);
            ctx.session.customChart = false;
            ctx.session.activeChart = ctx.session.demoChart;
            ctx.session.chartTitle = "BUILT-IN DEMO";
            ctx.session.gameSession.ClearTestOrigin();
            ctx.session.judge.SetOffsetSeconds(0.0);
            ctx.app.screen = Screen::Play;
            return false;
        case LibraryLaunchKind::PlayInstalled:
        case LibraryLaunchKind::PlayChart: {
            const LibraryChart* selected=ctx.ui.Selected(ctx.library);
            if(!selected||(intent.kind==LibraryLaunchKind::PlayInstalled?!selected->installed:
                (selected->installed||selected->file!=intent.chart))){
                ctx.ui.notice="PLAY FAILED: DIFFICULTY NO LONGER EXISTS";
                return false;
            }
            const LibraryPlaybackContext playback{
                ctx.session.song, ctx.loadedAudioPath,
                ctx.session.activeChart, ctx.session.chartTitle,
                ctx.session.chartPlayback, ctx.session.judge,
                ctx.session.gameSession, ctx.session.customChart
            };
            const auto rate=ctx.ui.mods.RatePercent();
            const bool stretch=rate!=100 && !ctx.ui.mods.PitchFollowsRate(rate);
            if (!preparation.Request(*selected,ctx.library.Revision(),playback,ctx.error,stretch,
                    ctx.library.DiskMutationEpoch(),ctx.ui.mods.flags,ctx.ui.mods.randomSeed))
                ctx.ui.notice = "PLAY FAILED: " + ctx.error;
            else ctx.ui.notice = selected->installed?"PREPARING OFFLINE DOWNLOAD...":"PREPARING CHART...";
            return false;
        }
    }
    return false;
}

} // namespace locus::app
