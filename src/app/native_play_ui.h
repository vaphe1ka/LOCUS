#pragma once

#include "app/menu_controller.h"
#include "app/library_virtual_list.h"
#include <future>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace Rml { class ElementDocument; class Event; }

namespace locus::app {

// PLAY owns its virtual-list DOM, cached presentation and typed commands.
// Library and selection remain borrowed only while a frame is dispatched.
class NativePlayUi final {
public:
    struct ScrollPosition { float treeDp = 0.0f; float historyDp = 0.0f; };

    void Attach(Rml::ElementDocument* document) noexcept;
    void SetSearch(const std::string& search);
    ScrollPosition ReadScrollPosition(float density) const;
    void RestoreScrollPosition(ScrollPosition position, float density);
    void BeginFrame(const SongLibrary& library, SongSelectUi& ui, float density) noexcept;
    void Sync();
    void ProcessEvent(Rml::Event& event);
    void ProcessKeyboard(FrameInput& input);
    void FocusSelectedDifficulty();
    void DragScroll(float x,float y,bool pressed,bool held);
    struct TreePointerDispatch { bool nativeButtons=true; bool clickOnRelease=false; };
    TreePointerDispatch RouteTreePointer(float x,float y,bool pressed,bool held,bool released);
    MenuEvents EndFrame() noexcept;

private:
    void Rebuild(const SongLibrary& library, SongSelectUi& ui);
    void UpdateSummary(const SongLibrary& library, SongSelectUi& ui);
    void RebuildRows(const SongLibrary& library, SongSelectUi& ui);
    void SyncTreeSelection(const SongLibrary& library,const SongSelectUi& ui);
    void SyncFilterControls(const SongSelectUi& ui);
    bool SyncSelectedRating(const SongLibrary& library,const SongSelectUi& ui,bool hasSelection);
    std::string SelectedStarText() const;
    void RebuildResults(SongSelectUi& ui);
    void SetText(const char* id, const std::string& value);
    bool IsFilterInputFocused() const;

    Rml::ElementDocument* document_ = nullptr;
    const SongLibrary* currentLibrary_ = nullptr;
    SongSelectUi* currentUi_ = nullptr;
    MenuEvents pending_;
    float lastDensity_ = 1.0f;
    // Compare model values directly; do not serialize a cache key each frame.
    using SummaryKey = std::tuple<std::uint64_t, int, int, core::RateMod,
        int, int, bool, bool, core::ModFlags, std::uint32_t, bool, bool>;
    std::optional<SummaryKey> lastSummaryKey_;
    std::string lastNotice_;
    std::optional<LibraryFilter> lastFilter_;
    std::optional<core::ChartDifficulty> selectedRating_;
    // One in-flight exact evaluation. No DOM/model pointer is used by the
    // worker; its cache retains at most one chart payload between requests.
    using RatingKey=std::tuple<const SongLibrary*,std::uint64_t,int,int,int,core::ModFlags,std::uint32_t>;
    std::optional<RatingKey> displayedRatingKey_, completedRatingKey_, workerRatingKey_;
    SelectedRateDifficultyCache ratingCache_;
    std::future<SelectedRateDifficultyCache> ratingWorker_;
    bool ratingPending_=false;
    bool focusSelectedRow_ = false;
    bool ensureSelectionVisible_ = false;
    bool treePointerCaptured_ = false, treePointerDragged_ = false;
    float treePointerX_ = 0.0f, treePointerY_ = 0.0f, treePointerLastY_ = 0.0f;
    bool dragScroll_ = false;
    float dragY_ = 0.0f;
    std::optional<std::uint64_t> lastResultsRevision_;
    const LibraryTreeCache* lastTreeCache_ = nullptr; // identity only
    std::uint64_t lastTreeGeneration_ = 0;
    std::vector<float> treeOffsets_;
    std::size_t treeFirst_ = static_cast<std::size_t>(-1);
    std::size_t treeEnd_ = static_cast<std::size_t>(-1);
    int lastSelectedSong_ = -1;
    int lastSelectedChart_ = -1;
    bool lastTreeChartFocused_ = false;
    std::size_t resultFirst_ = static_cast<std::size_t>(-1);
    std::size_t resultEnd_ = static_cast<std::size_t>(-1);
    float resultRowStep_ = 43.0f;
};

} // namespace locus::app
