#pragma once
#include "core/judgement.h"
#include "core/performance.h"
#include <vector>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <map>
#include <memory>
#include <string_view>
#include <tuple>
#include <string>

namespace locus::app {

// Immutable compact summary. Replay payloads are separate, loaded on demand.
// Both Song Set and difficulty IDs survive title and filename changes. The
// gameplay revision marks which recorded attempts used older authored notes.
struct RunResult {
    std::string id;
    std::string songSetId;
    std::string difficultyId;
    std::string gameplayRevision;
    int judgementVersion = core::kJudgementRulesVersion;
    std::string songTitle;
    std::string chartTitle;
    std::int64_t completedAtMs = 0; // UTC Unix milliseconds.
    core::GradeCounts grades;
    int notesJudged = 0;
    double accuracyPercent = 0.0;
    double practiceRate = 1.0;
    // The saved rate is the FINAL rate. True means one or more earlier
    // segments were played at another rate; it is not a fixed-rate result.
    bool variablePracticeRate = false;
    // Missing for attempts created before timing telemetry was introduced.
    std::optional<core::RunStatistics> statistics;
    bool hasReplay = false;
    core::ModFlags modFlags = 0;
    std::uint32_t modSeed = 0;
    std::string playerId; // local owner; never an authenticated account ID
    std::optional<core::PerformanceDifficulty> performanceDifficulty;
};

struct RunKey {
    std::string songSetId;
    std::string difficultyId;
    bool operator==(const RunKey& other) const noexcept {
        return songSetId == other.songSetId &&
               difficultyId == other.difficultyId;
    }
    bool operator!=(const RunKey& other) const noexcept {
        return !(*this == other);
    }
    bool Empty() const noexcept {
        return songSetId.empty() || difficultyId.empty();
    }
};

// Increment when gameplay judgement windows, grade semantics or scoring
// rules change. Keep historical scores visible but never mark them current.
inline constexpr int kJudgementRulesVersion = core::kJudgementRulesVersion;

enum class RunRevisionState { Current, OlderChart, OlderRules, Unknown };

inline RunRevisionState CompareRunRevision(
        const RunResult& run, const std::string& currentGameplayRevision) noexcept {
    if (currentGameplayRevision.empty()) return RunRevisionState::Unknown;
    if (run.judgementVersion != kJudgementRulesVersion)
        return RunRevisionState::OlderRules;
    return run.gameplayRevision == currentGameplayRevision
        ? RunRevisionState::Current : RunRevisionState::OlderChart;
}

// Snapshot at the completed-outro transition. Consumers supply the exact
// scored judge counts; this is the sole source for the local attempt snapshot.
// Invalid or ineligible transitions are silently ignored with no disk writes.
struct CompletedRunContext {
    bool completedThisFrame = false;
    bool editorTest = false;
    bool launchedFromEditor = false;
    RunKey key;
    std::string songTitle;
    std::string chartTitle;
    core::GradeCounts grades;
    std::size_t scorableCount = 0;
    double practiceRate = 1.0;
    std::string gameplayRevision;
    bool variablePracticeRate = false;
    // Missing for attempts created before timing telemetry was introduced.
    std::optional<core::RunStatistics> statistics;
    const core::ReplayTrace* replay = nullptr; // borrowed during capture
    bool spectator = false;
    core::ModFlags modFlags = 0;
    std::uint32_t modSeed = 0;
    std::optional<core::PerformanceDifficulty> performanceDifficulty;
};

// Build an eligible attempt without touching the filesystem or assigning
// persistence identity/time. The owner-scoped store assigns player and attempt IDs.
// An ineligible transition returns nullopt with an empty error.
std::optional<RunResult> BuildCompletedRun(const CompletedRunContext& completion,
                                           std::string& error);
bool ValidRunResult(const RunResult& result) noexcept;
std::optional<double> RunPerformance(const RunResult& result) noexcept;
// Rated attempts first by PP; unrated attempts follow by accuracy.
void SortRunHistory(std::vector<RunResult>& results);
struct PlayerPerformanceSummary {
    double totalPp=0.0;
    std::size_t playCount=0;
    std::size_t ratedDifficulties=0;
    double weightedAccuracy=0.0; // percent across unique completed attempts
};
struct PlayerBestScore {
    RunResult result;
    double pp=0.0;
    double weightedPp=0.0;
};
// Best completion grade is independent of PP and selected rate/mods.
// Key includes the authored gameplay revision so an edited chart never
// inherits the grade of different notes. Transparent lookup allocates nothing.
class BestChartRanks {
public:
    void Record(const RunResult& run);
    core::ResultRank Find(std::string_view set,std::string_view chart,
                          std::string_view revision) const;
private:
    using Key=std::tuple<std::string,std::string,std::string>;
    using KeyView=std::tuple<std::string_view,std::string_view,std::string_view>;
    struct Less {
        using is_transparent=void;
        bool operator()(const KeyView& a,const KeyView& b) const noexcept { return a<b; }
    };
    std::map<Key,core::ResultRank,Less> ranks_;
};

struct PlayerProfileSnapshot {
    PlayerPerformanceSummary summary;
    std::vector<PlayerBestScore> bestScores;
    std::shared_ptr<const BestChartRanks> bestRanks;
};
PlayerProfileSnapshot ProjectPlayerProfile(
    const std::string& playerId,const std::vector<RunResult>& results);
// Owner-scoped, order-independent projection. One best per stable difficulty
// across rates, mods and revisions; duplicate attempt IDs are ignored.
PlayerPerformanceSummary SummarizePlayerPerformance(
    const std::string& playerId,const std::vector<RunResult>& results);
// Check a local summary against the shared authoritative scoring engine.
// This is consistency verification, not authentication or rank eligibility.
bool VerifyRunReplay(const RunResult& run, const core::ReplayTrace& replay,
                     const core::Chart& chart,
                     const std::string& loadedGameplayRevision,
                     double authoritativeOffsetSeconds);
} // namespace locus::app
