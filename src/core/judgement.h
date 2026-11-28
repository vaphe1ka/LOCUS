#pragma once

#include "core/route.h"
#include "core/replay.h"

#include <array>
#include <cstddef>
#include <optional>
#include <utility>

namespace locus::core {

// The single authoritative scoring-rule revision. Bump this when timing
// windows, diagonal resolution, grade weights or other judging rules change.
// Completed results retain the revision at which they were earned.
inline constexpr int kJudgementRulesVersion = 1;

// Provisional, symmetric timing windows for the first playable demo.
// These are gameplay defaults, not measured device latency or calibration.
constexpr double kPerfectWindowSeconds = 0.050;
constexpr double kGoodWindowSeconds = 0.110;
constexpr double kBadWindowSeconds = 0.180;

enum class Grade { Perfect, Good, Bad, Miss };

struct Judgement {
    Grade grade = Grade::Miss;
    int beat = 0;
    double timingErrorSeconds = 0.0; // Negative means early.
    bool wrongDirection = false;
    // A diagonal turn yields one judgement for each cardinal component.
    // This is the physical arrow whose result was recorded.
    Heading arrow = Heading::Up;
};

struct GradeCounts {
    int perfect = 0;
    int good = 0;
    int bad = 0;
    int miss = 0;

    int Resolved() const noexcept { return perfect + good + bad + miss; }

    // The player's requested weighted accuracy in percent. Misses count
    // in the denominator, despite contributing zero points. An unplayed
    // chart starts at 100% until the first note is judged.
    double AccuracyPercent() const noexcept {
        const int resolved = Resolved();
        return resolved == 0 ? 100.0
            : static_cast<double>(100LL * perfect + 75LL * good + 50LL * bad)
                / static_cast<double>(resolved);
    }
};

// Final result rank is derived, not persisted. Match mania-style inclusive
// cutoffs using the unrounded accuracy, with no independent miss restriction.
enum class ResultRank { None, D, C, B, A, S, SS };
constexpr ResultRank RankForAccuracy(double accuracy, int resolved) noexcept {
    if (resolved<=0 || !(accuracy>=0.0 && accuracy<=100.0)) return ResultRank::None;
    if (accuracy==100.0) return ResultRank::SS;
    if (accuracy>=95.0) return ResultRank::S;
    if (accuracy>=90.0) return ResultRank::A;
    if (accuracy>=80.0) return ResultRank::B;
    if (accuracy>=70.0) return ResultRank::C;
    return ResultRank::D;
}
constexpr const char* ResultRankName(ResultRank rank) noexcept {
    switch (rank) {
        case ResultRank::SS: return "SS";
        case ResultRank::S: return "S";
        case ResultRank::A: return "A";
        case ResultRank::B: return "B";
        case ResultRank::C: return "C";
        case ResultRank::D: return "D";
        default: return "--";
    }
}

// Compact completed-attempt telemetry, in original song milliseconds.
// Misses (including wrong directions) are not timing samples.
// 36 equal-width bins covering the complete Bad window, in song time.
// Each bin is 10 ms in NM, scaled by EZ/HR. Missing old telemetry is explicit.
inline constexpr std::size_t kHitErrorBinCount = 36;
using HitErrorHistogram = std::array<int, kHitErrorBinCount>;

struct RunStatistics {
    int maxCombo = 0;
    int timedHits = 0;
    double meanErrorMs = 0.0;
    double unstableRate = 0.0; // 10 * population standard deviation (ms).
    std::optional<HitErrorHistogram> histogram;
};

const char* GradeName(Grade grade) noexcept;
const char* DirectionName(Heading heading) noexcept;

// One judgement per *physical arrow*. A diagonal supplies two notes with
// identical target timestamps, independently graded, in four direction
// queues. A pending diagonal half never blocks later notes of other arrows,
// even when their timing windows overlap. Wrong input against a cardinal
// target remains Miss; unrelated keys against diagonals are ignored.
// The authored route and geometry remain independent of judgement.
class TurnJudge {
public:
    explicit TurnJudge(const Chart& chart) noexcept : sourceChart_(chart) { Reset(); }

    // Offset is audio time at which chart beat zero occurs. Call between sessions.
    void SetOffsetSeconds(double offset) noexcept {
        offsetSeconds_ = offset;
        Reset();
    }

    void SetMods(ModFlags flags, std::uint32_t seed=0);
    const Chart& EffectiveChart() const noexcept { return transformed_ ? *transformed_ : sourceChart_; }
    std::uint32_t ModSeed() const noexcept { return modSeed_; }
    bool Failed() const noexcept {
        return (HasMod(mods_,PlayMod::SuddenDeath) && counts_.miss>0) ||
               (HasMod(mods_,PlayMod::Perfect) && (counts_.good+counts_.bad+counts_.miss)>0);
    }
    ModFlags Mods() const noexcept { return mods_; }
    double BadWindowSeconds() const noexcept { return kBadWindowSeconds * WindowScale(mods_); }
    void Reset() noexcept;
    // Only complete normal PLAY attempts are captured. A reset invalidates
    // the previous trace; allocation failure disables capture, not scoring.
    void BeginReplayCapture(int ratePercent = 100) noexcept;
    const ReplayTrace* CompletedReplay() const noexcept {
        return captureReplay_ && AllScorableJudged() ? &replay_ : nullptr;
    }
    // Transfer a completed trace once without copying its event buffer.
    std::optional<ReplayTrace> TakeCompletedReplay() noexcept {
        if(!CompletedReplay())return {};
        captureReplay_=false;
        return std::move(replay_);
    }
    // Skip earlier turns without recording misses in a midway practice test.
    void ResetFromBeat(int firstScoredBeat) noexcept;
    // Editor TEST excludes only notes before this exact audio timestamp.
    void ResetFromAudioSeconds(double audioSeconds) noexcept;

    // Mark every unplayed event whose late window has elapsed as Miss.
    void Advance(double songSeconds) noexcept;
    void FinishRemainingMisses() noexcept;

    // Fresh key-down only, timestamped in the same song-time domain as
    // marker animation. Returns nullopt for ignored/out-of-window presses.
    // One fresh physical arrow key-down; accepts Up/Right/Down/Left only.
    // For a diagonal each expected arrow is resolved once, in any order.
    std::optional<Judgement> PressHeading(Heading outgoing, double songSeconds);

    const GradeCounts& Counts() const noexcept { return counts_; }
    // Live streak of resolved physical arrows; only Miss breaks it.
    int Combo() const noexcept { return combo_; }
    int MaxCombo() const noexcept { return maxCombo_; }
    RunStatistics Statistics() const noexcept;
    const std::optional<Judgement>& Last() const noexcept { return last_; }
    const TurnEvent* NextEvent() const noexcept;

    // Total includes only notes at/after the editor TEST start position.
    // Once every playable note has a judgement (hit or Miss), Results may
    // open immediately without waiting for the audio file to finish.
    std::size_t ScorableCount() const noexcept { return scorableCount_; }
    bool AllScorableJudged() const noexcept {
        return ScorableCount() != 0 && NextEvent() == nullptr;
    }

private:
    void RecordReplay(ReplayAction action, double songSeconds) noexcept;
    void AdvanceImpl(double songSeconds) noexcept;
    void Resolve(Grade grade, double errorSeconds, bool wrongDirection,
                 Heading arrow) noexcept;
    void RecountScorable() noexcept;
    void ResetArrowQueues() noexcept;
    std::size_t FindNextArrow(std::size_t from, unsigned bit) const noexcept;
    std::size_t NextEventIndex() const noexcept;

    const Chart& sourceChart_;
    std::optional<Chart> transformed_;
    std::uint32_t modSeed_=0;
    double offsetSeconds_ = 0.0;
    ModFlags mods_ = 0;
    std::size_t firstScoredEvent_ = 0;
    std::size_t scorableCount_ = 0;
    // Four independent lane cursors, one for each physical arrow.
    // A fully resolved authored turn disappears only when none of the
    // queues still reference it.
    std::array<std::size_t, 4> nextByArrow_{};
    GradeCounts counts_;
    int combo_ = 0;
    int maxCombo_ = 0;
    int timedHits_ = 0;
    double meanErrorMs_ = 0.0;
    double errorM2Ms_ = 0.0;
    HitErrorHistogram histogram_{};
    std::optional<Judgement> last_;
    ReplayTrace replay_;
    bool captureReplay_ = false;
};

// Shared replay dispatch for both offline verification and live spectator mode.
std::optional<Judgement> ApplyReplayEvent(TurnJudge& judge, const ReplayEvent& event);

} // namespace locus::core
