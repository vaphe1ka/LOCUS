#pragma once

#include "core/route.h"
#include "core/timed_route.h"
#include "app/transition_easing.h"

#include <algorithm>
#include <cmath>

namespace locus::app {

// Presentation-only post-judgement phase. The transport keeps streaming.
// The frame describes time/progress, not route geometry or skin dimensions.
struct PlayOutroFrame {
    bool active = false;
    double frozenSongSeconds = 0.0;
    float departureProgress = 0.0f;
    float cameraProgress = 0.0f;
    float blackOpacity = 0.0f;
    float resultBlackOpacity = 0.0f;
};

// A short lookahead can be smaller than the early hit window. Still
// traverse the authored final corner and leave a finite outgoing tail.
inline double OutroTailHorizon(const core::TimedRoute& route,double clickSeconds,
                               double lookaheadSeconds) noexcept {
    const double horizon=std::max(0.001,lookaheadSeconds);
    const double last=route.Turns().empty()?clickSeconds:route.Turns().back().songSeconds;
    return std::max(horizon,last-clickSeconds+std::min(horizon,0.05));
}

inline double OutroRouteSeconds(const PlayOutroFrame& frame,double horizon) noexcept {
    return frame.frozenSongSeconds+frame.departureProgress*horizon;
}

inline core::GridPoint OutroCameraTarget(const core::TimedRoute& route,
                                        const PlayOutroFrame& frame) noexcept {
    const double last=route.Turns().empty()?frame.frozenSongSeconds:route.Turns().back().songSeconds;
    return route.PositionAt(std::max(last,frame.frozenSongSeconds),core::RouteEndPolicy::Extend);
}

inline constexpr double kPlayOutroSeconds = 0.96;
inline constexpr double kResultsRevealSeconds = 0.34;

class PlayOutroTransition {
public:
    void Reset() noexcept {
        active_ = false;
        resultsAt_ = -1.0;
        paused_ = false;
    }
    void Pause(double now) noexcept {
        if (!paused_) { paused_ = true; pausedAt_ = now; }
    }
    void Resume(double now) noexcept {
        if (!paused_) return;
        const double held = std::max(0.0, now - pausedAt_);
        if (active_) start_ += held;
        if (resultsAt_ >= 0.0) resultsAt_ += held;
        paused_ = false;
    }
    double Time(double now) const noexcept {
        return paused_ ? pausedAt_ : now;
    }

    void Begin(double songSeconds, double now) noexcept {
        if (active_ || !std::isfinite(songSeconds)) return;
        anchorSongSeconds_=songSeconds;
        start_=now;
        active_=true;
        resultsAt_=-1.0;
    }

    bool Active() const noexcept { return active_; }
    bool Done(double now) const noexcept {
        return active_ && Time(now) - start_ >= kPlayOutroSeconds;
    }
    void BeginResults(double now) noexcept {
        active_ = false;
        resultsAt_ = now;
    }

    PlayOutroFrame Frame(double now) const noexcept {
        PlayOutroFrame result;
        now = Time(now);
        if (active_) {
            result.active = true;
            result.frozenSongSeconds = anchorSongSeconds_;
            const double t = std::clamp(
                (now - start_) / kPlayOutroSeconds, 0.0, 1.0);
            // The marker reaches the fixed invisible tail tip before the
            // results blackout. The camera reaches its own target earlier.
            result.departureProgress=static_cast<float>(EaseSmoothstep(t/0.80));
            result.cameraProgress=static_cast<float>(EaseSmoothstep(t/0.32));
            result.blackOpacity=static_cast<float>(EaseSmoothstep((t-0.80)/0.20));
        } else if (resultsAt_ >= 0.0) {
            const double t = (now - resultsAt_) / kResultsRevealSeconds;
            result.resultBlackOpacity = static_cast<float>(1.0 - EaseSmoothstep(t));
        }
        return result;
    }

private:
    bool active_ = false;
    bool paused_ = false;
    double pausedAt_ = 0.0;
    double start_ = 0.0;
    double resultsAt_ = -1.0;
    double anchorSongSeconds_ = 0.0;
};

} // namespace locus::app
