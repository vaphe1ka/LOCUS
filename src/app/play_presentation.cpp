#include "app/play_presentation.h"
#include "app/movement_speed.h"
#include "core/timed_route.h"
#include <utility>

namespace locus::app {
void PlayPresentation::ResetCamera() noexcept {
    camera_.Reset();
    wasPlaying_ = false;
    lastVisualSeconds_ = 0.0;
    outroCameraCaptured_=false;
    lastCameraAnchor_={};
}
void PlayPresentation::EnterPlay() noexcept {
    outro_.Reset();
    routeReady_ = false; // Chart may have changed under the stable address.
    tempo_.reset();
    preview_ = RoutePreviewFrame{};
    ResetCamera();
}
void PlayPresentation::ShowAdjustment(std::string message, double now) {
    adjustmentNotice_ = std::move(message);
    adjustmentNoticeUntil_ = now + 1.5;
}
GameplayView PlayPresentation::Prepare(GameplayView view, bool playing,
                                       bool quitConfirmation, double now) {
    view.outro = outro_.Frame(now);
    view.adjustmentNoticeUntil = adjustmentNoticeUntil_;
    view.adjustmentNotice = adjustmentNotice_.c_str();
    if (!playing) {
        ResetCamera();
        return view;
    }
    // Compile once per activated chart, never once per visual frame.
    // Chart mutations cannot change the cached route during an active play.
    if (!routeReady_) {
        routeReady_ = route_.Compile(view.chart, view.offsetSeconds);
        if (routeReady_)
            tempo_.emplace(view.chart.bpm, view.offsetSeconds, view.chart.ticksPerBeat,
                core::EffectiveTempoMap(view.chart, view.offsetSeconds));
    }
    view.timedRoute = routeReady_ ? &route_ : nullptr;
    if (!routeReady_) return view;

    // Presentation uses song seconds. The editor tick grid never enters
    // camera placement, route projection or outro freeze.
    const double visualSeconds = view.outro.active
        ? view.outro.frozenSongSeconds : view.songSeconds;
    if (!wasPlaying_ || (!view.outro.active && visualSeconds < lastVisualSeconds_ - 0.01))
        camera_.Reset();
    const bool hadCamera=wasPlaying_;
    wasPlaying_ = true;
    lastVisualSeconds_ = visualSeconds;
    const float step = StepForTimedRoute(
        view.skin.baseSpeedPxPerSecond, route_, view.practiceSpeed);
    const double margin = std::max(view.skin.playerRadius * 1.65,
        view.skin.pathWidth * view.skin.outlineScale * 0.5 + 2.0);
    const auto gap = !view.outro.active && tempo_
        ? SampleRouteBreak(route_, *tempo_, visualSeconds,
            step * route_.UnitsPerSecond(), view.practiceSpeed,
            view.skin.lookaheadMs / 1000.0, kGameplayWorldViewport.width * 0.5, margin)
        : RouteBreakFrame{};
    if (gap.phase == RouteBreakPhase::Hidden) {
        PrepareRouteWindow(route_, visualSeconds, visualSeconds, 0.0, preview_,
            view.judge.Mods(), view.practiceSpeed, core::RouteEndPolicy::Clamp);
        preview_.markerVisible = false;
    } else {
        PrepareGameplayRoutePreview(route_,visualSeconds,view.skin.lookaheadMs,preview_,
            view.judge.Mods(),view.practiceSpeed,view.outro,view.spectator);
    }
    view.routePreview=&preview_;
    if (view.outro.active) {
        const auto target=OutroCameraTarget(route_,view.outro);
        if (!outroCameraCaptured_) {
            outroCameraStart_=hadCamera?lastCameraAnchor_:route_.PositionAt(
                view.outro.frozenSongSeconds,core::RouteEndPolicy::Extend);
            outroCameraCaptured_=true;
        }
        const double t=view.outro.cameraProgress;
        view.cameraAnchor={outroCameraStart_.x+(target.x-outroCameraStart_.x)*t,
                           outroCameraStart_.y+(target.y-outroCameraStart_.y)*t};
    } else {
        outroCameraCaptured_=false;
        if (gap.phase == RouteBreakPhase::Hidden ||
            gap.phase == RouteBreakPhase::Returning) {
            camera_.Reset(); // No accumulated lag across an invisible relocation.
            view.cameraAnchor = gap.cameraAnchor;
        } else {
            const auto follow = camera_.Follow(preview_.marker,step,now,
                view.paused || quitConfirmation,view.skin.cameraLagMs);
            const double t = gap.cameraBlend;
            view.cameraAnchor = {follow.x + (gap.cameraAnchor.x - follow.x) * t,
                                 follow.y + (gap.cameraAnchor.y - follow.y) * t};
        }
    }
    lastCameraAnchor_=view.cameraAnchor;
    view.hasCameraAnchor = true;
    return view;
}
} // namespace locus::app
