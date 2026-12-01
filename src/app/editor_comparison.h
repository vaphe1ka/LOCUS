#pragma once

#include "app/chart_editor_ui.h"
#include "app/route_preview.h"
#include "core/timed_route.h"
#include "core/tempo_map.h"

#include <array>
#include <cstdint>
#include <cmath>
#include <filesystem>
#include <functional>
#include <future>
#include <optional>
#include <string>
#include <vector>

namespace locus::app {

struct EditorComparisonPane {
    const core::TimedRoute* route = nullptr; // Frame-local borrow, never persists.
    std::string title;
    bool editable = false;
    const RoutePreviewFrame* preview = nullptr; // Frame-only borrow.
    bool dirty = false; // Unsaved parked drafts remain visible when not focused.
};

struct EditorComparisonFrame {
    std::array<EditorComparisonPane, 3> panes{};
    // Aggregate counts for the entire active difficulty, cached by revision.
    std::array<int, 8> directionPressCounts{};
    int count = 0;
};

// The workspace uses absolute song time, never the tick index from a
// different difficulty. This cursor projection changes no chart data and
// works with different tick resolutions and tempo-marker positions.
inline int EditorFocusTickAtSeconds(const core::ChartEditor& editor,
                                   double songSeconds) noexcept {
    const auto& data = editor.Data();
    const auto& route = data.route;
    if (!std::isfinite(songSeconds) || route.ticksPerBeat <= 0 ||
        route.lengthBeats <= route.firstBeat) return editor.SelectedBeat();
    const double tick = core::TempoBeatAtSeconds(
        route, data.offsetSeconds, songSeconds) * route.ticksPerBeat;
    if (!std::isfinite(tick)) return editor.SelectedBeat();
    return static_cast<int>(std::llround(std::clamp(tick,
        static_cast<double>(route.firstBeat),
        static_cast<double>(route.lengthBeats - 1))));
}

// Visual pane order stays fixed when editing focus moves. comparisonFiles
// stores every visible file except the focused one, in left-to-right order.
// The focused document is inserted at comparisonFocusedSlot.
constexpr int ComparisonDisplaySlotForReference(int referenceIndex,
                                                 int focusedSlot) noexcept {
    return referenceIndex < focusedSlot ? referenceIndex : referenceIndex + 1;
}
constexpr int ComparisonReferenceIndexForSlot(int displaySlot,
                                               int focusedSlot) noexcept {
    return displaySlot == focusedSlot ? -1
         : displaySlot < focusedSlot ? displaySlot : displaySlot - 1;
}

// Pure, transactional focus-order plan, shared by the editor and tests.
// References exclude the active file. An unseen file is appended at the end;
// an already visible file keeps exactly its current visual slot.
struct EditorComparisonFocusOrder {
    std::vector<std::filesystem::path> references;
    int focusedSlot = 0;
};
bool PlanEditorComparisonFocus(const EditorUiState& ui,
                               const std::filesystem::path& active,
                               const std::filesystem::path& target,
                               EditorComparisonFocusOrder& result);

// Pure selection policy. Paths identify difficulties across library reorders;
// any pane may be focused without moving the chart in its visual slot.
bool ToggleEditorComparison(EditorUiState& ui, const EditorSetView& set,
                            int optionIndex);
bool HasEditorComparison(const EditorUiState& ui,
                         const std::filesystem::path& file) noexcept;
// Drop missing/now-active references after file removal or library refresh.
void ReconcileEditorComparisons(EditorUiState& ui,
                                const EditorSetView& set);
// Resolve an event against the current library, never trust a stale row index.
int EditorComparisonIndex(const EditorSetView& set,
                          const std::filesystem::path& file) noexcept;
bool CanOpenEditorComparison(const EditorSetView& set) noexcept;
// Handles a ROUTE picker command exclusively, including opening from
// COMPARE+. The caller must not pass the same click to note/transport input.
void HandleEditorComparisonControls(EditorUiState& ui,
                                    const EditorSetView& set,
                                    const EditorControls& input);

// Owns compiled routes for the focused draft and up to two other panes.
// Other drafts may be dirty in their separate EditorFileActions workspace;
// each pane uses the SAME one-song timestamp and audio stream.
class EditorComparisonCache {
public:
    EditorComparisonFrame Prepare(const core::ChartEditor& draft,
                                  const EditorUiState& ui,
                                  const EditorSetView& set,
                                  double songDurationSeconds,
                                  double songSeconds = 0.0,
                                  float lookaheadMs = 800.0f,
                                  std::function<const core::ChartEditor*(
                                      const std::filesystem::path&)> parkedDraft = {});
    void Reset() noexcept;
    bool Pending() const noexcept;

private:
    struct Cached {
        core::TimedRoute route;
        std::filesystem::path file;
        const core::ChartEditor* parked = nullptr;
        std::uint64_t draftRevision = 0;
        std::uintmax_t fileSize = 0;
        std::filesystem::file_time_type modified{};
        std::uint64_t contentFingerprint = 0;
        std::string gameplayRevision;
        double duration = 0.0;
        std::uint64_t attemptedCatalogRevision = 0;
        bool attempted = false;
        bool ready = false;
        bool requested=false;
    };
    // Two physical reference slots bound concurrent I/O. Invalidating
    // a slot never destroys a running std::async future on the UI thread.
    struct ReadJob {
        std::uint64_t generation=0;
        std::future<std::optional<core::TimedRoute>> result;
    };
    std::array<ReadJob,2> jobs_{};
    std::array<std::uint64_t,2> generations_{};
    void Drain(std::size_t slot) noexcept;
    void ClearReference(std::size_t slot) noexcept;
    Cached active_;
    std::uint64_t activeRevision_ = ~std::uint64_t{0};
    std::array<Cached, 2> reference_{};
    // Reused for every render frame; all panes use the same songSeconds.
    std::array<RoutePreviewFrame, 3> previewFrames_{};
};

} // namespace locus::app
