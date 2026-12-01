#pragma once

#include "app/run_result_model.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <deque>
#include <future>
#include <optional>
#include <string>
#include <vector>

namespace locus::app {

// One JSON file per *completed* attempt, outside the Song Set and chart.
// Disk I/O happens only on completion/selection; never per judging frame.
class RunResultsStore {
public:
    RunResultsStore(std::filesystem::path root,std::string playerId)
        : root_(std::move(root)), playerId_(std::move(playerId)) {}

    // Creates a new attempt file without overwriting an existing one.
    // Retryable is set only for a failed filesystem publication, not
    // malformed score data. A successfully published summary is final.
    bool Save(RunResult& result, std::string& error,
              const core::ReplayTrace* replay = nullptr,bool* retryable=nullptr) const;
    // Stage atomically persists the complete attempt (summary + replay).
    // Only Stage allocates an ID. CommitStaged is idempotent and can resume
    // after either publication step, including from another process.
    bool Stage(RunResult& result,std::string& error,const core::ReplayTrace* replay=nullptr,
               bool* retryable=nullptr) const;
    bool CommitStaged(const RunResult& result,std::string& error,bool* retryable=nullptr) const;
    std::size_t RecoverPending(std::string& error) const;
    // The summary is the commit marker. Missing/corrupt sidecars never
    // invalidate the score history; payloads are read only on demand.
    bool LoadReplay(const RunResult& run, core::ReplayTrace& replay,
                    std::string& error) const;

    // Rated PP descending, then accuracy; unrated attempts follow by
    // accuracy. Time and ID break ties. Malformed files are skipped.
    std::vector<RunResult> Load(const RunKey& key,
                                std::string& error,
                                const std::atomic<bool>* cancelled = nullptr) const;

    // Full owner-scoped scan. No chart catalog or replay payload access;
    // deleted charts remain represented in the local profile.
    bool LoadPlayerProfile(PlayerProfileSnapshot& snapshot,std::string& error,
                           const std::atomic<bool>* cancelled=nullptr) const;
    bool LoadPlayerSummary(PlayerPerformanceSummary& summary,std::string& error,
                           const std::atomic<bool>* cancelled=nullptr) const;

private:
    bool ReadDirectory(const std::filesystem::path& dir,const RunKey* key,
                       std::vector<RunResult>& records,std::string& error,
                       const std::atomic<bool>* cancelled) const;
    std::filesystem::path Directory(const RunKey& key) const;
    std::filesystem::path PendingDirectory() const;
    bool PublishPending(const RunResult& result,std::string_view replayBytes,
                        std::string& error,bool* retryable) const;
    std::filesystem::path root_;
    const std::string playerId_;
};

// Returns true only after a durable result is written. On ineligible calls
// returns false with empty error, leaving saved unchanged. A storage failure
// returns false with its real error, which the application displays.
bool CaptureCompletedRun(const RunResultsStore& store,
                         const CompletedRunContext& completion,
                         RunResult& saved, std::string& error);

// Immutable completion input. The replay is moved out of the judge and
// the optional chart is a snapshot, never a borrowed active editor object.
struct RunSaveJob {
    std::uint64_t ticket=0;
    RunResult record;
    std::optional<core::ReplayTrace> replay;
    std::optional<core::Chart> chart;
    double offsetSeconds=0.0;
    bool staged=false;
};
struct RunSaveOutcome {
    std::uint64_t ticket=0;
    std::optional<RunResult> saved;
    std::string error;
    bool retryable=false;
    bool retrying=false;
    std::size_t recovered=0; // ticket zero is reserved for startup recovery
};

// One writer, bounded FIFO. The main thread only submits and polls.
// A failed transient write retains the same immutable completion for retry.
// Normal shutdown drains accepted attempts rather than cancelling writes.
class AsyncRunWriter {
public:
    explicit AsyncRunWriter(const RunResultsStore& store) : store_(store) {}
    ~AsyncRunWriter();
    bool Submit(RunSaveJob job,std::string& error);
    void StartRecovery();
    std::optional<RunSaveOutcome> Poll();
    void Finish();
private:
    struct Pending {
        RunSaveJob job;
        unsigned failures=0;
        std::chrono::steady_clock::time_point notBefore{};
    };
    static RunSaveOutcome Execute(const RunResultsStore& store,RunSaveJob& job);
    RunSaveOutcome AcceptOutcome(RunSaveOutcome outcome);
    RunResultsStore store_;
    // Keep the front entry until its final outcome. Starting a worker must
    // never transfer the only copy of an unsaved attempt.
    std::deque<std::shared_ptr<Pending>> pending_;
    std::future<RunSaveOutcome> worker_;
    std::future<RunSaveOutcome> recovery_;
};

std::string FormatRunMods(const RunResult& result);
std::string FormatRunTimestamp(std::int64_t unixMs);
// Denominator belongs to the recorded chart revision, not the current chart.
std::string FormatRunCombo(const RunResult& result);

} // namespace locus::app
