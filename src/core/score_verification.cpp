#include "core/score_verification.h"

#include <cmath>

namespace locus::core {

std::optional<VerifiedReplayScore> EvaluateCompletedReplay(
    const Chart& chart, double authoritativeOffsetSeconds,
    const ReplayTrace& trace) {
    if (!std::isfinite(authoritativeOffsetSeconds) ||
        trace.offsetSeconds != authoritativeOffsetSeconds)
        return std::nullopt;
    TurnJudge judge(chart);
    if (!RejudgeReplay(trace,judge) || judge.Failed() ||
        !judge.AllScorableJudged() ||
        static_cast<std::size_t>(judge.Counts().Resolved()) != judge.ScorableCount())
        return std::nullopt;
    return VerifiedReplayScore{judge.Counts(),judge.Statistics()};
}

bool ValidOnlineReplaySettings(const OnlineReplaySettings& s) noexcept {
    return s.audioDurationMs>0 && s.audioDurationMs<=86400000 &&
        ValidModRate(s.ratePercent) && ValidModFlags(s.modFlags) &&
        !Assisted(s.modFlags) && (HasMod(s.modFlags,PlayMod::Random)||s.modSeed==0);
}

bool OnlineReplayMatchesSettings(const ReplayTrace& trace,const OnlineReplaySettings& s) noexcept {
    if (!ValidOnlineReplaySettings(s) || trace.events.empty() ||
        trace.judgementVersion!=kJudgementRulesVersion || trace.ratePercent!=s.ratePercent ||
        trace.modFlags!=s.modFlags || trace.modSeed!=s.modSeed || !ValidReplay(trace))
        return false;
    // Calibrated song time: +/-1s of real calibration scaled by rate, plus
    // a silent tail. Preserve actual dispatch order; timestamps need not sort.
    const double duration=s.audioDurationMs/1000.0,margin=s.ratePercent/100.0+1.0;
    for (const auto& event:trace.events)
        if (event.action==ReplayAction::Finish || event.songSeconds < -margin ||
            event.songSeconds > duration+margin) return false;
    return true;
}

std::optional<VerifiedReplayScore> EvaluateOnlineReplay(
    const Chart& chart,double authoritativeOffsetSeconds,const ReplayTrace& trace,
    const OnlineReplaySettings& settings) {
    if (!OnlineReplayMatchesSettings(trace,settings)) return std::nullopt;
    return EvaluateCompletedReplay(chart,authoritativeOffsetSeconds,trace);
}

} // namespace locus::core
