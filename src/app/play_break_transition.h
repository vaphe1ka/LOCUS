#pragma once

#include "app/play_intro_skip.h"
#include "app/transition_easing.h"
#include "core/timed_route.h"

#include <algorithm>
#include <cmath>

namespace locus::app {

enum class RouteBreakPhase { None, Departing, Hidden, Returning };
struct RouteBreakFrame {
    RouteBreakPhase phase = RouteBreakPhase::None;
    core::GridPoint cameraAnchor{};
    double cameraBlend = 0.0;
};

// Presentation-only gap detection. The exact note times, movement speed,
// square viewport and skin extents decide whether the entire sequence fits.
// No audio analysis, transport seek, chart mutation or judgement changes.
// A long empty interval is traversed at the ordinary player speed; the
// camera relocates along the same straight run only while nothing is visible.
inline RouteBreakFrame SampleRouteBreak(
    const core::TimedRoute& route, const core::TempoProjection& tempo,
    double songSeconds, double pixelsPerSongSecond, double clockRate,
    double lookaheadSeconds, double halfViewport, double visualMargin) noexcept {
    if (!route.Ready() || !std::isfinite(songSeconds) ||
        !std::isfinite(pixelsPerSongSecond) || pixelsPerSongSecond <= 0.0 ||
        !std::isfinite(clockRate) || clockRate <= 0.0 ||
        !std::isfinite(lookaheadSeconds) || lookaheadSeconds <= 0.0 ||
        !std::isfinite(halfViewport) || halfViewport <= 0.0 ||
        !std::isfinite(visualMargin) || visualMargin < 0.0) return {};

    const auto& turns = route.Turns();
    const auto next = std::upper_bound(turns.begin(), turns.end(), songSeconds,
        [](double time, const core::TimedTurn& turn) {
            return time < turn.songSeconds;
        });
    if (next == turns.begin() || next == turns.end()) return {};
    const auto& previous = *(next - 1);
    // Diagonal motion needs sqrt(2) times the distance to clear an axis
    // of the square. Include the avatar glow and ribbon outline in margin.
    const double travel = (halfViewport + visualMargin) *
        (core::IsDiagonal(previous.outgoing) ? std::sqrt(2.0) : 1.0) /
        pixelsPerSongSecond;
    const double minimumLead = kMinimumFirstNoteLeadSeconds * clockRate;
    constexpr double kMinimumBlankRealSeconds = 0.25;
    const double blank = kMinimumBlankRealSeconds * clockRate;
    // The usual dense-note path exits before any tempo lookup.
    if (next->songSeconds - previous.songSeconds <
        2.0 * travel + lookaheadSeconds + minimumLead + blank) return {};
    const auto lead = MeasureLeadStartSeconds(tempo, route.TicksPerBeat(),
        next->songSeconds, minimumLead);
    if (!lead || songSeconds >= *lead) return {};

    const double exit = previous.songSeconds + travel;
    // First the leading tip of the ribbon crosses the opposite edge,
    // then the marker. At the lead boundary the marker is exactly centered.
    const double enter = *lead - travel - lookaheadSeconds;
    if (enter - exit < blank) return {};
    if (songSeconds < exit) {
        const double settle = std::min(0.25 * clockRate, travel * 0.5);
        return {RouteBreakPhase::Departing, previous.position,
            EaseSmoothstep((songSeconds - previous.songSeconds) / settle)};
    }
    if (songSeconds < enter)
        return {RouteBreakPhase::Hidden, previous.position, 1.0};
    return {RouteBreakPhase::Returning, route.PositionAt(*lead), 1.0};
}

} // namespace locus::app
