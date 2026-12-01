#include "app/editor_comparison.h"
#include "app/chart_editor_layout.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <utility>
#include <vector>

namespace locus::app {

bool PlanEditorComparisonFocus(const EditorUiState& ui,
                               const std::filesystem::path& active,
                               const std::filesystem::path& target,
                               EditorComparisonFocusOrder& result) {
    if (active.empty() || target.empty() || active == target ||
        ui.comparisonFiles.size() > 2 ||
        std::find(ui.comparisonFiles.begin(), ui.comparisonFiles.end(),
                  active) != ui.comparisonFiles.end()) return false;

    EditorComparisonFocusOrder candidate;
    candidate.references = ui.comparisonFiles;
    const int currentSlot = std::clamp(ui.comparisonFocusedSlot, 0,
                          static_cast<int>(candidate.references.size()));
    const auto targetRef = std::find(candidate.references.begin(),
                                     candidate.references.end(), target);
    if (targetRef == candidate.references.end()) {
        if (candidate.references.size() >= 2) return false;
        candidate.focusedSlot = static_cast<int>(candidate.references.size()) + 1;
    } else {
        candidate.focusedSlot = ComparisonDisplaySlotForReference(
            static_cast<int>(targetRef - candidate.references.begin()),
            currentSlot);
    }
    const bool alreadyVisible = targetRef != candidate.references.end();
    candidate.references.insert(candidate.references.begin() + currentSlot,
                                active);
    if (alreadyVisible) {
        const auto chosen = std::find(candidate.references.begin(),
                                      candidate.references.end(), target);
        if (chosen == candidate.references.end()) return false;
        candidate.references.erase(chosen);
    }
    // An unseen target becomes the focused final pane after the existing
    // visual slots, provided the three-chart limit is not exceeded.
    result = std::move(candidate);
    return true;
}

bool HasEditorComparison(const EditorUiState& ui,
                         const std::filesystem::path& file) noexcept {
    return !file.empty() && std::find(ui.comparisonFiles.begin(),
        ui.comparisonFiles.end(), file) != ui.comparisonFiles.end();
}

bool ToggleEditorComparison(EditorUiState& ui, const EditorSetView& set,
                            int optionIndex) {
    if (optionIndex < 0 ||
        optionIndex >= static_cast<int>(set.comparisonOptions.size()))
        return false;
    const auto& option = set.comparisonOptions[
        static_cast<std::size_t>(optionIndex)];
    if (!option.available || option.file.empty() ||
        optionIndex == set.current)
        return false; // Never duplicate the editable chart.
    const auto selected = std::find(ui.comparisonFiles.begin(),
        ui.comparisonFiles.end(), option.file);
    if (selected != ui.comparisonFiles.end()) {
        const int removedIndex = static_cast<int>(
            selected - ui.comparisonFiles.begin());
        if (removedIndex < ui.comparisonFocusedSlot)
            --ui.comparisonFocusedSlot;
        ui.comparisonFiles.erase(selected);
        return true;
    }
    if (ui.comparisonFiles.size() >= 2) return false;
    ui.comparisonFiles.push_back(option.file);
    return true;
}

void ReconcileEditorComparisons(EditorUiState& ui,
                                const EditorSetView& set) {
    if (!set.managed) {
        ui.comparisonFiles.clear();
        ui.comparisonFocusedSlot = 0;
        ui.comparisonPickerOpen = false;
        return;
    }
    auto& files=ui.comparisonFiles;
    const int oldFocus = std::clamp(ui.comparisonFocusedSlot, 0,
                                   static_cast<int>(files.size()));
    std::size_t kept=0;
    int focusedSlot=0;
    // Compact the at-most-two references in place. Idle frames preserve
    // both vector storage and filesystem path strings.
    for (std::size_t i=0;i<files.size() && kept<2;++i) {
        const auto& file=files[i];
        const auto found = std::find_if(set.comparisonOptions.begin(),
            set.comparisonOptions.end(),
            [&](const EditorComparisonOption& option) {
                return option.file == file && option.available;
            });
        if (found == set.comparisonOptions.end() ||
            found - set.comparisonOptions.begin() == set.current ||
            std::find(files.begin(),files.begin()+kept,file)!=files.begin()+kept)
            continue;
        if (static_cast<int>(i)<oldFocus) ++focusedSlot;
        if (kept!=i) files[kept]=std::move(files[i]);
        ++kept;
    }
    files.resize(kept);
    ui.comparisonFocusedSlot = focusedSlot;
}

int EditorComparisonIndex(const EditorSetView& set,
                          const std::filesystem::path& file) noexcept {
    if (file.empty()) return -1;
    const auto found = std::find_if(set.comparisonOptions.begin(),
        set.comparisonOptions.end(), [&](const EditorComparisonOption& option) {
            return option.file == file && option.available;
        });
    return found == set.comparisonOptions.end() ? -1 :
        static_cast<int>(found - set.comparisonOptions.begin());
}

bool CanOpenEditorComparison(const EditorSetView& set) noexcept {
    if (!set.managed) return false;
    for (std::size_t i=0; i<set.comparisonOptions.size(); ++i)
        if (static_cast<int>(i) != set.current && set.comparisonOptions[i].available &&
            !set.comparisonOptions[i].file.empty()) return true;
    return false;
}

void HandleEditorComparisonControls(EditorUiState& ui,
                                    const EditorSetView& set,
                                    const EditorControls& input) {
    ReconcileEditorComparisons(ui, set);
    if ((input.escape || input.compareAction == ComparePickerAction::Dismiss) &&
        ui.comparisonPickerOpen) {
        ui.comparisonPickerOpen = false;
        return;
    }
    if (input.compareAction == ComparePickerAction::Toggle) {
        const bool alternatives = CanOpenEditorComparison(set);
        ui.comparisonPickerOpen = alternatives && !ui.comparisonPickerOpen;
        if (!alternatives) {
            ui.feedback = "OPEN A SONG SET WITH MULTIPLE CHARTS";
            ui.feedbackError = true;
        }
        return;
    }
    if (input.compareAction == ComparePickerAction::Select) {
        if (!ui.comparisonPickerOpen) return;
        const int index = EditorComparisonIndex(set, input.compareFile);
        if (!ToggleEditorComparison(ui, set, index)) {
            ui.feedback = "MAX THREE ROUTES / ACTIVE CHART IS ALREADY SHOWN";
            ui.feedbackError = true;
        }
        return;
    }
}

bool EditorComparisonCache::Pending() const noexcept {
    for (std::size_t i=0;i<jobs_.size();++i)
        if (jobs_[i].result.valid() || reference_[i].requested) return true;
    return false;
}

void EditorComparisonCache::Drain(std::size_t slot) noexcept {
    auto& job=jobs_[slot];
    if (!job.result.valid() ||
        job.result.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
    try {
        auto prepared=job.result.get();
        if (job.generation==generations_[slot] && prepared) {
            auto& cache=reference_[slot];
            cache.route=std::move(*prepared);
            cache.ready=true;
        }
    } catch (...) {
        // A failed materialization is retried only after the next
        // relevant catalog/identity change, not on every render frame.
    }
}

void EditorComparisonCache::ClearReference(std::size_t slot) noexcept {
    if (reference_[slot].attempted) {
        ++generations_[slot];
        reference_[slot]=Cached{};
    }
    Drain(slot);
}

void EditorComparisonCache::Reset() noexcept {
    active_=Cached{};
    activeRevision_=~std::uint64_t{0};
    for (std::size_t i=0;i<reference_.size();++i) ClearReference(i);
    previewFrames_={};
}

EditorComparisonFrame EditorComparisonCache::Prepare(
    const core::ChartEditor& draft, const EditorUiState& ui,
    const EditorSetView& set, double songDurationSeconds,
    double songSeconds, float lookaheadMs,
    std::function<const core::ChartEditor*(
        const std::filesystem::path&)> parkedDraft) {
    EditorComparisonFrame frame;
    // The editor can reset its history to revision 0 on Open or New. Use
    // monotonic RouteRevision instead of revision or a borrowed Chart* key.
    if (activeRevision_ != draft.RouteRevision()) {
        activeRevision_ = draft.RouteRevision();
        active_.ready = active_.route.Compile(
            draft.Data().route, draft.Data().offsetSeconds);
    }
    frame.directionPressCounts=draft.DirectionPressCounts();
    // Build the visual slots from file identities, not from which chart is
    // currently being edited. A click only moves the EDIT marker, never a pane.
    std::array<const EditorComparisonOption*,2> visible{};
    std::size_t visibleCount=0;
    int focusedSlot=0;
    if (set.managed && std::isfinite(songDurationSeconds) &&
        songDurationSeconds > 0.0) {
        const int oldFocus = std::clamp(ui.comparisonFocusedSlot, 0,
                                       static_cast<int>(ui.comparisonFiles.size()));
        for (std::size_t i = 0; i < ui.comparisonFiles.size(); ++i) {
            const auto& file = ui.comparisonFiles[i];
            const auto found = std::find_if(set.comparisonOptions.begin(),
                set.comparisonOptions.end(),
                [&](const EditorComparisonOption& option) {
                    return option.file == file && option.available;
                });
            if (found == set.comparisonOptions.end() ||
                static_cast<int>(found - set.comparisonOptions.begin()) ==
                    set.current ||
                visibleCount>=visible.size()) continue;
            if (static_cast<int>(i)<oldFocus) ++focusedSlot;
            visible[visibleCount++]=&*found;
        }
    }
    frame.count=1+static_cast<int>(visibleCount);
    auto& activePreview = previewFrames_[static_cast<std::size_t>(focusedSlot)];
    PrepareRoutePreview(active_.route, songSeconds, lookaheadMs, activePreview);
    frame.panes[static_cast<std::size_t>(focusedSlot)] = {
        active_.ready ? &active_.route : nullptr,
        draft.Data().title, true, &activePreview, draft.Dirty()};

    for (int i=0;i<static_cast<int>(visibleCount);++i) {
        const auto& option = *visible[static_cast<std::size_t>(i)];
        const auto& file = option.file;
        const core::ChartEditor* parked = parkedDraft
            ? parkedDraft(file) : nullptr;
        const std::uint64_t revision = parked ? parked->RouteRevision() : 0;
        auto& cached = reference_[static_cast<std::size_t>(i)];
        const bool changed = !cached.attempted || cached.file != file ||
            cached.parked != parked || cached.draftRevision != revision ||
            cached.fileSize != option.fileSize ||
            cached.modified != option.modified ||
            cached.contentFingerprint != option.contentFingerprint ||
            cached.gameplayRevision != option.gameplayRevision ||
            cached.duration != songDurationSeconds ||
            (!parked && !cached.ready &&
             cached.attemptedCatalogRevision!=set.catalogRevision);
        const auto slot=static_cast<std::size_t>(i);
        if (changed) {
            ++generations_[slot];
            cached.requested=false;
            cached.ready = false;
            cached.attempted = true;
            cached.attemptedCatalogRevision=set.catalogRevision;
            cached.file = file;
            cached.parked = parked;
            cached.draftRevision = revision;
            cached.fileSize = option.fileSize;
            cached.modified = option.modified;
            cached.contentFingerprint = option.contentFingerprint;
            cached.gameplayRevision = option.gameplayRevision;
            cached.duration = songDurationSeconds;
            // A live draft never reads disk. Saved references prepare
            // immutable copies off-thread, including route compilation.
            if (parked) {
                auto prepared=parked->Data();
                std::string error;
                if (core::PrepareChartForSong(prepared,songDurationSeconds,error))
                    cached.ready=cached.route.Compile(prepared.route,prepared.offsetSeconds);
            } else cached.requested=true;
        }
        Drain(slot);
        auto& job=jobs_[slot];
        if (cached.requested && !job.result.valid()) {
            cached.requested=false;
            try {
                auto reader=set.captureComparison?set.captureComparison(file):
                    EditorSetView::ComparisonReader{};
                if (reader) {
                    job.generation=generations_[slot];
                    job.result=std::async(std::launch::async,
                        [reader=std::move(reader),songDurationSeconds]() mutable
                            -> std::optional<core::TimedRoute> {
                            core::LoadedChart prepared;
                            std::string error;
                            core::TimedRoute route;
                            if (!reader(prepared,error) ||
                                !core::PrepareChartForSong(prepared,songDurationSeconds,error) ||
                                !route.Compile(prepared.route,prepared.offsetSeconds)) return {};
                            return std::optional<core::TimedRoute>{std::move(route)};
                        });
                }
            } catch (...) {
                // Allocation or worker-start failure leaves this pane
                // unavailable; the active document is unaffected.
            }
        }
        const int paneSlot = ComparisonDisplaySlotForReference(i, focusedSlot);
        auto& paneFrame = previewFrames_[static_cast<std::size_t>(paneSlot)];
        if (cached.ready)
            PrepareRoutePreview(cached.route, songSeconds, lookaheadMs, paneFrame);
        frame.panes[static_cast<std::size_t>(paneSlot)] = {
            cached.ready ? &cached.route : nullptr,
            parked ? parked->Data().title : option.title, false,
            cached.ready ? &paneFrame : nullptr, parked && parked->Dirty()};
    }
    // A closed pane releases compiled route storage and failed attempts.
    for (std::size_t i=visibleCount;i<reference_.size();++i)
        ClearReference(i);
    return frame;
}

} // namespace locus::app
