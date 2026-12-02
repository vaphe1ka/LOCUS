#pragma once

#include "core/timed_route.h"
#include "app/play_outro_transition.h"
#include "core/play_mods.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace locus::app {

// A single song-time snapshot shared by the camera, route ribbon and turn
// markers. Owned copies survive any reallocation of a source route.
struct RoutePreviewFrame {
    bool ready = false;
    bool markerVisible = true;
    bool outroTail = false;
    double songSeconds = 0.0;
    double horizonSeconds = 0.0;
    double fadeOriginSeconds = 0.0;
    double FadeAhead(double at) const noexcept { return at-fadeOriginSeconds; }
    double WidthAhead(double at) const noexcept {
        return outroTail ? at-songSeconds : FadeAhead(at);
    }
    int ticksPerBeat = 1;
    double hiddenFadeSeconds = 0.0;
    core::GridPoint marker{};
    std::vector<core::TimedRouteSpan> spans;
    // Draw distant events first. Imminent notes win at world-space overlaps.
    std::vector<core::TimedTurn> turnsFarToNear;
};

// All route consumers use an exact song-time window. The fade origin
// may differ from the moving playhead only for a finite departure tail.
inline void PrepareRouteWindow(const core::TimedRoute& route,double songSeconds,
        double fadeOrigin,double horizonSeconds,RoutePreviewFrame& out,
        core::ModFlags mods,double clockRate,core::RouteEndPolicy endPolicy) {
    out.ready = route.Ready() && std::isfinite(songSeconds);
    out.markerVisible = true;
    out.outroTail = false;
    out.songSeconds = songSeconds;
    out.fadeOriginSeconds=fadeOrigin;
    out.horizonSeconds = 0.0;
    out.hiddenFadeSeconds = 0.0;
    out.ticksPerBeat = route.TicksPerBeat();
    out.marker = route.Ready() ? route.PositionAt(songSeconds,endPolicy)
                               : core::GridPoint{};
    out.spans.clear();
    out.turnsFarToNear.clear();
    if (!out.ready || !std::isfinite(fadeOrigin) ||
        !std::isfinite(horizonSeconds) || horizonSeconds<=0.0) return;
    out.horizonSeconds=horizonSeconds;
    if (!std::isfinite(clockRate) || clockRate <= 0.0) clockRate = 1.0;
    if (core::HasMod(mods,core::PlayMod::Hidden))
        out.hiddenFadeSeconds = std::min(out.horizonSeconds*0.5,0.45*clockRate);
    const double end=out.fadeOriginSeconds+out.horizonSeconds;
    if (songSeconds>=end) return;
    route.Window(songSeconds,end,out.spans,endPolicy);
    const auto& turns = route.Turns();
    const auto first = std::lower_bound(
        turns.begin(), turns.end(), songSeconds,
        [](const core::TimedTurn& turn, double time) {
            return turn.songSeconds < time;
        });
    const auto last = std::lower_bound(
        first, turns.end(), end,
        [](const core::TimedTurn& turn, double time) {
            return turn.songSeconds < time;
        });
    out.turnsFarToNear.reserve(static_cast<std::size_t>(last - first));
    for (auto it = last; it != first;) {
        --it;
        out.turnsFarToNear.push_back(*it);
    }
}

// Caller-owned storage reuses capacity across successive render frames.
inline void PrepareRoutePreview(const core::TimedRoute& route,
        double songSeconds,float lookaheadMs,RoutePreviewFrame& out,
        core::ModFlags mods=0,double clockRate=1.0,
        core::RouteEndPolicy endPolicy=core::RouteEndPolicy::Clamp) {
    PrepareRouteWindow(route,songSeconds,songSeconds,
        static_cast<double>(lookaheadMs)/1000.0,out,mods,clockRate,endPolicy);
}

// Gameplay and its standalone rendering fallback use exactly the same
// finite tail window. Only live gameplay extrapolates the outgoing heading
// into the current lookahead; editor and spectator previews remain clamped.
inline void PrepareGameplayRoutePreview(const core::TimedRoute& route,double songSeconds,
        float lookaheadMs,RoutePreviewFrame& out,core::ModFlags mods,double rate,
        const PlayOutroFrame& outro,bool spectator=false) {
    if (!outro.active) {
        PrepareRoutePreview(route,songSeconds,lookaheadMs,out,mods,rate,
            spectator?core::RouteEndPolicy::Clamp:core::RouteEndPolicy::Extend);
        return;
    }
    const double horizon=OutroTailHorizon(route,outro.frozenSongSeconds,lookaheadMs/1000.0);
    PrepareRouteWindow(route,OutroRouteSeconds(outro,horizon),
        outro.frozenSongSeconds,horizon,out,mods,rate,core::RouteEndPolicy::Extend);
    out.outroTail = true;
}

// Hidden fades both the ribbon and the junctions before reaching the player.
inline float ModVisibility(const RoutePreviewFrame& preview,double ahead) noexcept {
    if (preview.hiddenFadeSeconds <= 0.0) return 1.0f;
    return static_cast<float>(std::clamp((ahead-preview.hiddenFadeSeconds*0.35)/
        (preview.hiddenFadeSeconds*0.65),0.0,1.0));
}

inline RoutePreviewFrame MakeRoutePreview(const core::TimedRoute& route,
                                          double songSeconds,
                                          float lookaheadMs) {
    RoutePreviewFrame result;
    PrepareRoutePreview(route, songSeconds, lookaheadMs, result);
    return result;
}

} // namespace locus::app
