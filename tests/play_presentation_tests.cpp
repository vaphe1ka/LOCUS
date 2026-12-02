#include "app/play_presentation.h"
#include "app/movement_speed.h"
#include "core/route_view.h"

#include <cmath>
#include <cstring>
#include <iostream>
#include <string>

namespace {
bool Check(bool pass, const char* name) {
    if (!pass) std::cerr << "PLAY_PRESENTATION_FAIL " << name << '\n';
    return pass;
}
bool Near(double a, double b, double eps = 0.001) {
    return std::abs(a - b) < eps;
}
} // namespace

int main() {
    using namespace locus;
    bool ok = true;
    core::Chart chart = core::MakeDemoChart();
    chart.turns.clear();
    chart.initialHeading = core::Heading::Right;
    chart.lengthBeats = 64;
    core::TurnJudge judge(chart);
    app::HitFlash flash;
    app::GameSettings settings;
    app::Skin skin;
    std::string title = "presentation test";
    app::PlayPresentation presentation;

    const auto view = [&](double beat, bool paused = false) {
        return app::GameplayView{chart, judge, flash, title,
            beat * 0.5, 0.0, paused, false, false, 1.0,
            "PLAYING", true, settings, skin};
    };
    const float step = app::StepForFixedSpeed(
        skin.baseSpeedPxPerSecond, chart.bpm, chart.ticksPerBeat, 1.0);
    const auto player = [&](double beat) {
        return core::RoutePositionAt(chart, beat);
    };

    presentation.EnterPlay();
    auto first = presentation.Prepare(view(0.0), true, false, 0.0);
    ok &= Check(first.routePreview && first.routePreview->ready &&
                Near(first.routePreview->songSeconds, 0.0) &&
                Near(first.routePreview->marker.x, player(0.0).x),
                "camera and ribbon share a prepared song-time snapshot");
    auto moving = presentation.Prepare(view(2.0), true, false, 1.0);
    ok &= Check(first.hasCameraAnchor &&
                Near(first.cameraAnchor.x, player(0.0).x) &&
                moving.hasCameraAnchor &&
                (player(2.0).x - moving.cameraAnchor.x) * step > 0.0 &&
                (player(2.0).x - moving.cameraAnchor.x) * step <=
                    app::kAdaptiveCameraMaxOffsetPx,
                "a new session centers first; movement trails without lookahead");

    auto paused = presentation.Prepare(view(2.0, true), true, false, 10.0);
    auto resumed = presentation.Prepare(view(2.0), true, false, 10.0);
    ok &= Check(Near(paused.cameraAnchor.x, moving.cameraAnchor.x) &&
                Near(resumed.cameraAnchor.x, moving.cameraAnchor.x),
                "long pause preserves exact camera anchor");

    auto beforeOutro = presentation.Prepare(view(3.0), true, false, 10.5);
    presentation.Outro().Begin(1.5,11.0);
    const auto startOutro=presentation.Prepare(view(3.0),true,false,11.0);
    ok &= Check(Near(startOutro.cameraAnchor.x,beforeOutro.cameraAnchor.x),"outro camera starts without a jump");
    auto duringOutro = presentation.Prepare(view(8.0), true, false, 11.5);
    ok &= Check(duringOutro.outro.active &&
                Near(duringOutro.outro.frozenSongSeconds, 1.5) &&
                Near(duringOutro.cameraAnchor.x,player(3.0).x) &&
                duringOutro.routePreview->songSeconds>1.5 &&
                Near(duringOutro.routePreview->fadeOriginSeconds,1.5) &&
                !duringOutro.routePreview->spans.empty() &&
                Near(duringOutro.routePreview->spans.back().toSeconds,2.3),
                "outro camera reaches click and tail endpoint stays fixed");

    const float beforeModalDistance = duringOutro.outro.departureProgress;
    presentation.Pause(11.5);
    auto modal = presentation.Prepare(view(8.0), true, true, 25.0);
    presentation.Resume(25.0);
    auto afterModal = presentation.Prepare(view(8.0), true, false, 25.0);
    ok &= Check(Near(modal.outro.departureProgress, beforeModalDistance) &&
                Near(afterModal.outro.departureProgress, beforeModalDistance) &&
                Near(modal.cameraAnchor.x, duringOutro.cameraAnchor.x),
                "quit dialog freezes the outro and its camera independently of clock");

    presentation.Outro().BeginResults(25.5);
    const auto results = presentation.Prepare(view(8.0), false, false, 25.5);
    ok &= Check(!results.hasCameraAnchor && !results.outro.active &&
                Near(results.outro.resultBlackOpacity, 1.0),
                "results animation remains available without an active camera");

    presentation.EnterPlay();
    auto retried = presentation.Prepare(view(5.0), true, false, 26.0);
    ok &= Check(retried.hasCameraAnchor &&
                Near(retried.cameraAnchor.x, player(5.0).x) &&
                !retried.outro.active && retried.outro.resultBlackOpacity == 0.0f,
                "retry discards the prior outro and camera displacement");

    presentation.ShowAdjustment("SPEED 200 PX/S", 26.0);
    auto shown = presentation.Prepare(view(5.0), true, false, 26.1);
    ok &= Check(std::strcmp(shown.adjustmentNotice, "SPEED 200 PX/S") == 0 &&
                Near(shown.adjustmentNoticeUntil, 27.5),
                "transient adjustment notice is owned by presentation");

    skin.cameraLagMs = 0.0f;
    presentation.Prepare(view(6.0), true, false, 26.5);
    auto disabled = presentation.Prepare(view(7.0), true, false, 27.0);
    ok &= Check(Near(disabled.cameraAnchor.x, player(7.0).x),
                "skin camera lag zero restores fixed center");

    skin.cameraLagMs = 180.0f;
    presentation.Prepare(view(8.0), true, false, 27.5);
    auto rewound = presentation.Prepare(view(1.0), true, false, 28.0);
    ok &= Check(Near(rewound.cameraAnchor.x, player(1.0).x),
                "backward seek or restart resets accumulated camera lag");

    const auto outside = presentation.Prepare(view(1.0), false, false, 28.5);
    const auto again = presentation.Prepare(view(1.0), true, false, 29.0);
    ok &= Check(!outside.hasCameraAnchor && again.hasCameraAnchor &&
                Near(again.cameraAnchor.x, player(1.0).x),
                "leaving and reentering PLAY cannot carry camera state");

    // A long inter-note gap leaves and re-enters on one straight run.
    {
        core::Chart breaks;
        breaks.bpm = 120.0;
        breaks.lengthBeats = 64;
        breaks.turns = {{4,core::Heading::Right},{28,core::Heading::Up},
                        {30,core::Heading::Left}};
        core::TurnJudge breakJudge(breaks);
        app::PlayPresentation p;
        app::Skin breakSkin;
        const auto v = [&](double seconds, bool paused = false) {
            return app::GameplayView{breaks,breakJudge,flash,title,seconds,0.0,
                paused,false,false,1.0,"PLAYING",true,settings,breakSkin};
        };
        p.EnterPlay();
        auto departure = p.Prepare(v(3.0),true,false,3.0);
        const auto start = departure.timedRoute->PositionAt(2.0);
        const auto center = departure.timedRoute->PositionAt(12.0);
        ok &= Check(Near(departure.cameraAnchor.x,start.x) &&
                    departure.routePreview->markerVisible &&
                    departure.routePreview->marker.x>start.x,
                    "break camera settles at preceding note while marker departs");
        auto empty = p.Prepare(v(6.0),true,false,6.0);
        ok &= Check(!empty.routePreview->markerVisible &&
                    empty.routePreview->spans.empty() &&
                    empty.routePreview->turnsFarToNear.empty(),
                    "break has no route, marker or junctions");
        auto pausedBreak = p.Prepare(v(6.0,true),true,false,25.0);
        ok &= Check(!pausedBreak.routePreview->markerVisible &&
                    Near(pausedBreak.cameraAnchor.x,start.x),
                    "paused transport preserves the invisible phase");
        auto returning = p.Prepare(v(10.5),true,false,29.5);
        ok &= Check(returning.routePreview->markerVisible &&
                    !returning.routePreview->spans.empty() &&
                    returning.routePreview->marker.x<center.x &&
                    Near(returning.cameraAnchor.x,center.x),
                    "marker returns from the opposite side to a stationary camera");
        auto caught = p.Prepare(v(12.0),true,false,31.0);
        ok &= Check(Near(caught.cameraAnchor.x,center.x) &&
                    Near(caught.routePreview->marker.x,center.x),
                    "camera catches marker two seconds (one measure) before note");
        auto shortGap = p.Prepare(v(14.5),true,false,33.5);
        ok &= Check(shortGap.routePreview->markerVisible &&
                    !shortGap.routePreview->spans.empty(),
                    "short gap stays in normal gameplay");
        p.OnSeek();
        auto sought = p.Prepare(v(6.0),true,false,34.0);
        ok &= Check(!sought.routePreview->markerVisible &&
                    sought.routePreview->spans.empty(),
                    "seeking into a break reconstructs its phase");
        const core::TempoProjection timing(breaks,0.0);
        const auto& route = *sought.timedRoute;
        const auto tooSlow = app::SampleRouteBreak(route,timing,6.0,20.0,1.0,0.8,270.0,24.0);
        ok &= Check(tooSlow.phase==app::RouteBreakPhase::None,
                    "insufficient offscreen travel disables break animation");
        const auto fastLead = app::MeasureLeadStartSeconds(timing,1,14.0,2.1);
        ok &= Check(fastLead && Near(*fastLead,10.0),
                    "faster playback rounds real-time lead up to whole measures");
        core::Chart diagonal=breaks;
        diagonal.turns.front().direction=core::Heading::UpRight;
        core::TimedRoute diagonalRoute;
        ok &= Check(diagonalRoute.Compile(diagonal,0.0),"compile diagonal break");
        const auto diagonalLeaving=app::SampleRouteBreak(diagonalRoute,timing,4.4,
            135.0,1.0,0.8,270.0,24.0);
        const auto diagonalHidden=app::SampleRouteBreak(diagonalRoute,timing,6.0,
            135.0,1.0,0.8,270.0,24.0);
        ok &= Check(diagonalLeaving.phase==app::RouteBreakPhase::Departing &&
                    diagonalHidden.phase==app::RouteBreakPhase::Hidden,
                    "diagonal break waits until marker clears the square");
    }

    // Compare actual projected marker displacement in real seconds, not
    // just the gap scheduler's estimated travel duration. During the
    // stationary-camera phases even screen-relative speed must match.
    for (const auto heading : {core::Heading::Right, core::Heading::UpLeft}) {
        core::Chart gapChart;
        gapChart.bpm = 120.0;
        gapChart.lengthBeats = 96;
        gapChart.turns = {{4,heading},{84,core::Heading::Down}};
        core::TurnJudge gapJudge(gapChart);
        const core::TempoProjection timing(gapChart,0.0);
        for (const double rate : {0.75,1.0,1.5}) {
            for (const float speed : {135.0f,250.0f}) {
                app::PlayPresentation p;
                app::Skin style;
                style.baseSpeedPxPerSecond = speed;
                p.EnterPlay();
                const auto lead = app::MeasureLeadStartSeconds(timing,1,42.0,rate);
                if (!lead) {
                    ok &= Check(false,"speed test requires a valid musical lead");
                    continue;
                }
                struct Snapshot {
                    core::GridPoint marker, camera;
                    float step;
                    bool visible;
                };
                const auto sample = [&](double song) {
                    const auto frame = p.Prepare(app::GameplayView{
                        gapChart,gapJudge,flash,title,song,0.0,false,false,false,
                        rate,"PLAYING",true,settings,style},true,false,song/rate);
                    return Snapshot{frame.routePreview->marker,frame.cameraAnchor,
                        app::StepForTimedRoute(speed,*frame.timedRoute,rate),
                        frame.routePreview->markerVisible};
                };
                constexpr double dt = 0.1;
                const auto checkSpeed = [&](double song, bool stationary) {
                    const auto a = sample(song);
                    const auto b = sample(song+dt*rate);
                    const double dx = b.marker.x-a.marker.x;
                    const double dy = b.marker.y-a.marker.y;
                    ok &= Check(a.visible && b.visible &&
                        Near(std::hypot(dx,dy)*a.step/dt,speed),
                        "departure, return and ordinary world speed match skin px/s");
                    if (stationary)
                        ok &= Check(Near(a.camera.x,b.camera.x) &&
                            Near(a.camera.y,b.camera.y) &&
                            Near(std::hypot(dx-(b.camera.x-a.camera.x),
                                            dy-(b.camera.y-a.camera.y))*a.step/dt,speed),
                            "stationary break camera preserves exact screen speed");
                };
                checkSpeed(2.0+0.5*rate,true);
                checkSpeed(*lead-0.5*rate,true);
                checkSpeed(*lead+0.25*rate,false);
            }
        }
    }

    if (ok) std::cout << "PLAY_PRESENTATION_PASS camera=1 outro=1 modal=1 retry=1 breaks=1 break_speed=1\n";
    return ok ? 0 : 1;
}
