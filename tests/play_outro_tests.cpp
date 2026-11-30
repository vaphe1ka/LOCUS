#include "app/play_outro_transition.h"

#include <cmath>
#include <iostream>

int main() {
    using namespace locus;
    bool ok = true;
    const auto ck = [&](bool v, const char* msg) {
        if (!v) std::cerr << "PLAY_OUTRO_FAIL " << msg << '\n';
        ok &= v;
    };
    ck(app::EaseSmoothstep(-10.0) == 0.0f &&
       app::EaseSmoothstep(1.0) == 1.0f &&
       std::abs(app::EaseSmoothstep(0.25) - 0.15625f) < 1e-6,
       "easing is clamped and non-linear");
    const auto chart = core::MakeDemoChart();
    core::Chart early = chart;
    early.turns = {{4, core::Heading::Left}};
    app::PlayOutroTransition earlyOutro;
    earlyOutro.Begin(1.975,4.0);
    core::TimedRoute earlyRoute;
    ck(earlyRoute.Compile(early,0.0),"compile early-hit route");
    auto earlyFrame=earlyOutro.Frame(4.0);
    const double horizon=app::OutroTailHorizon(earlyRoute,earlyFrame.frozenSongSeconds,0.8);
    earlyFrame.departureProgress=0.01f;
    const auto beforeTurn=app::OutroRouteSeconds(earlyFrame,horizon);
    ck(beforeTurn<2.0 &&
       earlyRoute.PositionAt(beforeTurn).x>earlyRoute.PositionAt(1.975).x,
       "early hit still travels along incoming route before turning");
    earlyFrame.departureProgress=0.20f;
    ck(app::OutroRouteSeconds(earlyFrame,horizon)>2.0 &&
       earlyRoute.PositionAt(app::OutroRouteSeconds(earlyFrame,horizon)).x<
           earlyRoute.PositionAt(2.0).x,
       "outro crosses the exact final turn instead of branching");
    earlyFrame.departureProgress=1.0f;
    const double tail=app::OutroRouteSeconds(earlyFrame,horizon);
    ck(std::abs(tail-2.775)<1e-8 &&
       app::OutroCameraTarget(earlyRoute,earlyFrame).x==earlyRoute.PositionAt(2.0).x,
       "tail is finite and camera reaches the final authored click position");
    ck(app::OutroTailHorizon(earlyRoute,1.825,0.05)>0.175,
       "short preview still includes the final turn and outgoing tail");
    app::PlayOutroTransition outro;
    outro.Begin(1.625,5.0);
    const auto a = outro.Frame(5.0);
    const auto b = outro.Frame(5.30);
    const auto c = outro.Frame(5.80);
    ck(a.active && a.departureProgress==0.0f &&
       a.blackOpacity==0.0f && b.departureProgress>0.0f &&
       b.departureProgress<c.departureProgress && c.departureProgress==1.0f &&
       c.cameraProgress==1.0f && b.blackOpacity==0.0f &&
       c.blackOpacity>0.0f && c.blackOpacity<1.0f,
       "camera settles and marker reaches tail tip before blackout");
    ck(!outro.Done(5.90) && outro.Done(6.00),
       "outro completes after approximately one second");
    outro.BeginResults(6.00);
    ck(!outro.Frame(6.00).active &&
       outro.Frame(6.00).resultBlackOpacity == 1.0f &&
       outro.Frame(6.50).resultBlackOpacity == 0.0f,
       "results fade in non-linearly from black");
    outro.Reset();
    outro.Begin(1.625,10.0);
    outro.Pause(10.25);
    ck(!outro.Done(20.0) && outro.Frame(20.0).departureProgress ==
       outro.Frame(10.25).departureProgress,
       "quit modal freezes outro progression");
    outro.Resume(20.0);
    ck(!outro.Done(20.3) && outro.Done(20.8),
       "outro resumes where the modal paused it");
    outro.Reset();
    ck(!outro.Active() && outro.Frame(10.0).resultBlackOpacity == 0.0f,
       "retry and screen exits reset transition");
    if (ok) std::cout << "PLAY_OUTRO_PASS departure=1 reveal=1\n";
    return ok ? 0 : 1;
}
