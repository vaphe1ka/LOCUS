#pragma once

#include "core/chart_json.h"
#include "core/chart_difficulty.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <optional>
#include <vector>

namespace locus::core {

// Physical direction totals: a diagonal counts itself and both keys.
std::array<int,8> CountDirectionPresses(const Chart& chart) noexcept;

// Editor values are owned in memory; platform adapters handle persistent files.
class ChartEditor {
public:
    // Pattern notes use beats relative to the beginning of a selected range.
    struct Pattern {
        // For clipboard entries, timeMs is the signed millisecond offset
        // from the source note's own musical grid tick; kNoTimeMs denotes
        // a legacy hand-built/snapped clipboard entry. This preserves
        // multiple notes in one tick without an additional heap allocation.
        std::vector<TurnEvent> notes;
        int span = 0;
        int ticksPerBeat = 1; // Clipboard survives grid-resolution changes.
    };
    ChartEditor();
    void NewDraft();
    void Load(const LoadedChart& source);
    bool SetSongDuration(double seconds);
    bool HasSongDuration() const noexcept { return songDurationSeconds_ > 0.0; }
    double SongDurationSeconds() const noexcept { return songDurationSeconds_; }

    const LoadedChart& Data() const noexcept { return chart_; }
    int SelectedBeat() const noexcept { return selectedBeat_; }
    // Exact event identity independent of snap resolution. Grid navigation
    // clears the timestamp selection; it does not modify authored time.
    std::optional<std::int64_t> SelectedTurnTimeMs() const noexcept {
        return selectedTurnTimeMs_;
    }
    bool SelectTurnAtTimeMs(std::int64_t timeMs) noexcept;
    // Actual song timestamp for a selected beat and its signed offset.
    double AudioSecondsAtBeat(int beat) const noexcept;
    bool Dirty() const noexcept { return dirty_; }
    // New difficulty created from shared Song Set metadata: the document is
    // unsaved, but template initialization must not appear in Undo history.
    void BeginUnsavedDocument() noexcept;
    // Monotonic presentation cache key, including document reloads, undo,
    // save replacement and audio-duration reflow (not cursor navigation).
    std::uint64_t RouteRevision() const noexcept { return routeRevision_; }
    // Recomputed once per authored revision, not on every rendered frame.
    const ChartDifficulty& Difficulty() const;
    const DifficultyTimeline& DifficultyGraph() const { Difficulty(); return difficultyGraph_; }
    const std::array<int,8>& DirectionPressCounts() const noexcept;
    void MarkSaved() noexcept;
    // Accept validated bytes after saving without resetting cursor/history.
    // Unlike Load(), this keeps the active editing session alive.
    void ApplySavedChart(LoadedChart saved);
    bool SetAudioPath(const std::string& relativePath);

    bool SelectBeat(int beat) noexcept;
    bool StepSelection(int deltaBeats) noexcept; // Tick steps, clamped.
    bool StepSnapSelection(int direction); // One valid subdivision, skipping BPM boundary gaps.
    // Change grid snapping independently of BPM and real audio timestamps.
    // Exact tick resolution grows only if needed (LCM); existing notes do
    // not shift and reducing snap density never destroys finer notes.
    bool SetSnapDivision(int division);
    bool ChangeBpm(int delta); // No arbitrary upper BPM cap.
    bool SetBpm(double bpm);
    // Atomically reproject every note's tick without touching its timeMs.
    bool SetTempoMap(const std::vector<TempoMarker>& markers);
    bool ChangeOffsetMs(int deltaMs); // signed milliseconds
    bool SetOffsetMs(double milliseconds);
    // Grid width and height are authored gameplay geometry, not time signature.
    // Reject a resize that would silently move an authored starting cell.
    bool SetGridSize(int width, int height);
    bool SetStart(Cell cell);
    void RotateHeading(int quarterTurns); // 90-degree steps.
    bool RotateHeading45(int eighthTurns);
    // Desktop authoring policy is opt-in: legacy SDK consumers and codecs
    // may still inspect old routes. Set before dispatching editor commands.
    void SetRejectReversals(bool enabled) noexcept { rejectReversals_ = enabled; }
    void ClearReversalRejection() noexcept { reversalRejected_ = false; }
    bool ReversalRejected() const noexcept { return reversalRejected_; }
    bool SetOutgoingHeading(Heading heading); // compass authoring on ROUTE
    bool SetTitle(const std::string& title);
    bool PutTurn(Heading heading);
    // Timestamp-keyed authoring: one tick can hold multiple distinct events.
    bool PutTurnAtTimeMs(std::int64_t timeMs, Heading heading);
    bool RemoveTurn();
    bool MoveTurn(int beats); // preserves sorted, unique turn events
    const TurnEvent* SelectedTurn() const noexcept;

    // Copy only from the first included note through the last included note.
    // Internal empty beats remain part of the pattern.
    Pattern CopyTurns(int firstBeat, int lastBeat) const;
    bool PasteTurns(int destinationBeat, const Pattern& pattern);
    bool ShiftTurns(int firstBeat, int lastBeat, int deltaBeats);
    bool MirrorTurnsHorizontal(int firstBeat, int lastBeat);
    bool MirrorTurnsVertical(int firstBeat, int lastBeat);
    // Rotate absolute headings by 90-degree steps around the selected time
    // range. Authored timestamps, tick positions and note order stay intact.
    bool RotateTurns(int firstBeat, int lastBeat, int quarterTurns);
    bool DeleteTurns(int firstBeat, int lastBeat);
    bool Undo();
    bool Redo();
    bool CanUndo() const noexcept { return !undo_.empty(); }
    bool CanRedo() const noexcept { return !redo_.empty(); }
    // Diagnostic: how many note records the 64-step history actually owns.
    // A single-note edit stores at most its old/new note, not every note.
    std::size_t HistoryStoredTurns() const noexcept;
    static constexpr std::size_t kHistoryByteBudget = 16U * 1024U * 1024U;
    // Owned payload estimate, including reserved vector/string capacity.
    std::size_t HistoryStoredBytes() const noexcept;

private:
    // Immutable chart metadata is cheap to snapshot; the potentially
    // enormous turns vector is deliberately excluded from this structure.
    struct HistoryMetadata {
        std::string title, audioPath;
        double offsetSeconds = 0.0, previewLeadBeats = 4.0;
        double bpm = 120.0;
        std::vector<TempoMarker> tempoMap;
        int ticksPerBeat = 1, snapDivision = 1;
        int gridWidth = 8, gridHeight = 8;
        Cell start{};
        Heading initialHeading = Heading::Right;
        int firstBeat = 0, lengthBeats = 32;
        int selectedBeat = 0;
        std::optional<std::int64_t> selectedTurnTimeMs;
        std::uint64_t revision = 0;
    };
    struct HistoryEdit {
        HistoryMetadata before, after;
        // Reversible splice at this vector index. Only events within the
        // touched beat range are owned; neighboring turns remain untouched.
        std::size_t turnIndex = 0;
        int firstTouchedBeat = 1, lastTouchedBeat = 0; // empty range
        std::vector<TurnEvent> beforeTurns, afterTurns;
    };
    static std::size_t HistoryBytes(const HistoryEdit& edit) noexcept;
    void PruneHistory() noexcept;
    HistoryMetadata CaptureMetadata() const;
    void RestoreMetadata(const HistoryMetadata& metadata);
    void SaveUndo(); // metadata-only
    void SaveUndo(int firstTouchedBeat, int lastTouchedBeat);
    void SaveUndoAllTurns();
    void ApplyHistory(const HistoryEdit& edit, bool undo);
    void MarkDirty();
    void ResetHistory() noexcept;
    bool ReflowSongRange() noexcept;
    bool TurnRangeFits(int firstBeat, int endBeat) const noexcept;
    static constexpr std::size_t kMaxHistory = 64;

    bool RejectEdge(Heading incoming, Heading outgoing) noexcept;
    bool RejectSplice(std::size_t first, std::size_t last,
                      const TurnEvent* replacement, std::size_t count) noexcept;
    bool RejectRoute(const std::vector<TurnEvent>& turns) noexcept;
    bool rejectReversals_ = false;
    bool reversalRejected_ = false;
    LoadedChart chart_;
    double songDurationSeconds_ = 0.0;
    int selectedBeat_ = 0;
    std::optional<std::int64_t> selectedTurnTimeMs_;
    bool dirty_ = false;
    std::uint64_t revision_ = 0;
    std::uint64_t routeRevision_ = 0;
    std::uint64_t savedRevision_ = 0;
    std::uint64_t nextRevision_ = 0;
    std::deque<HistoryEdit> undo_;
    std::deque<HistoryEdit> redo_;
    mutable std::uint64_t difficultyRevision_ =
        std::numeric_limits<std::uint64_t>::max();
    mutable ChartDifficulty difficulty_;
    mutable DifficultyTimeline difficultyGraph_;
    mutable std::uint64_t directionCountsRevision_ =
        std::numeric_limits<std::uint64_t>::max();
    mutable std::array<int,8> directionCounts_{};
};

} // namespace locus::core
