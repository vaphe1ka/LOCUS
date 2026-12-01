#pragma once

#include "app/song_library.h"
#include "app/run_results.h"
#include "core/play_mods.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace locus::app {

enum class LibraryDeletePending { None, Difficulty, SongSet };

struct LibraryTreeEntry {
    int song = 0; // 0 is the built-in demo.
    int chart = -1; // -1 is the parent Song row.
};

// Cached Unicode-normalized fields for the currently published catalog.
// The index is refreshed by generation, not rebuilt on every search keypress
// or drawing frame. It never owns a copy of the heavy chart note vectors.
enum class LibrarySort { Title, Artist, Mapper, Difficulty, Bpm, DifficultyName };
struct LibraryFilter {
    LibrarySort sort = LibrarySort::Title;
    bool descending = false;
    bool chartsOnly = false;
    bool Flat() const noexcept {
        return chartsOnly || sort==LibrarySort::Difficulty || sort==LibrarySort::DifficultyName;
    }
    std::optional<double> minimumDifficulty, maximumDifficulty;
    bool operator==(const LibraryFilter& other) const noexcept {
        return std::tie(sort,descending,chartsOnly,minimumDifficulty,maximumDifficulty) ==
            std::tie(other.sort,other.descending,other.chartsOnly,other.minimumDifficulty,other.maximumDifficulty);
    }
};
struct LibrarySearchMatch {
    int song = 0;
    std::vector<int> charts;
};

// A complete, immutable-by-convention rating publication. Only the owner
// thread replaces it; the worker produces an independent result matrix.
struct LibraryRatings {
    const SongLibrary* source=nullptr;
    std::uint64_t catalogRevision=0, generation=0;
    bool modified=false, pending=false;
    std::size_t failed=0;
    std::vector<std::vector<std::optional<core::ChartDifficulty>>> values;
    const core::ChartDifficulty* Find(const SongLibrary& library,int song,int chart) const;
};

struct LibrarySearchCache {
    const SongLibrary* source = nullptr;
    std::uint64_t sourceRevision = std::numeric_limits<std::uint64_t>::max();
    struct SearchEntry {
        std::string title, artist, mapper, tags;
        std::vector<std::string> chartTitles;
    };
    // Index zero is the demo, just like the selection model.
    std::vector<SearchEntry> index;
    // Query, filter and ordering are independent of the expanded Song Set.
    // Retain compact matching difficulty indices, never note payloads.
    std::vector<LibrarySearchMatch> matches;
    std::vector<std::size_t> matchPositions;
    std::vector<LibraryTreeEntry> orderedCharts;
    std::vector<std::vector<std::size_t>> chartPositions;
    std::size_t ChartPosition(int song,int chart) const noexcept;
    std::size_t matchedChartCount = 0;
    std::size_t Position(int song) const noexcept;
    const LibrarySearchMatch* Find(int song) const noexcept;
    std::string query;
    std::string normalizedQuery;
    bool queryValid = false;
    LibraryFilter filter;
    std::uint64_t matchGeneration = 0;
    std::uint64_t ratingGeneration = 0;
    void Refresh(const SongLibrary& library);
    const std::vector<LibrarySearchMatch>& Match(
        const SongLibrary& library, const std::string& text,
        const LibraryFilter& settings = {}, const LibraryRatings* ratings=nullptr);
};

// Flattened rows are a projection of catalog revision, query and expanded
// song, not of the focused difficulty. All browser consumers borrow it.
struct LibraryTreeCache {
    const SongLibrary* source = nullptr;
    std::uint64_t sourceRevision = 0;
    std::uint64_t generation = 0;
    int expandedSong = -1;
    bool flat = false;
    std::vector<std::vector<std::size_t>> flatPositions;
    std::uint64_t matchGeneration = 0;
    std::vector<LibraryTreeEntry> rows;
    std::vector<std::size_t> parents, children, matchedCounts;
    std::size_t Find(int song, int chart) const noexcept;
};

// Borrowed only until the catalog changes. Copy to RunKey for persistence
// or a background request, not for per-frame identity comparisons.
struct LibraryChartIdentity {
    std::string_view set,chart,revision;
    bool Empty() const noexcept { return set.empty() || chart.empty(); }
    bool Matches(const RunKey& key) const noexcept {
        return set==std::string_view(key.songSetId) && chart==std::string_view(key.difficultyId);
    }
    RunKey Key() const { return {std::string(set),std::string(chart)}; }
};
LibraryChartIdentity ChartIdentity(const SongLibrary& library,int song,int chart);

struct SongSelectUi {
    core::PlayMods mods;
    bool modsOpen=false;
    void ToggleMod(core::PlayMod mod) noexcept;
    // 0 = the built-in demo, 1..N = permanent user Songs.
    int selectedSong = 0;
    int selectedChart = 0;
    std::string search;
    LibraryFilter filter;
    LibraryRatings ratings;
    std::shared_ptr<const BestChartRanks> bestRanks;
    core::ResultRank BestRank(const SongLibrary& library,int song,int chart) const;
    mutable LibrarySearchCache searchCache;
    mutable LibraryTreeCache treeCache;
    RunKey resultKey;
    std::string resultGameplayRevision;
    std::vector<RunResult> results;
    bool resultsLoading = false;
    std::uint64_t resultsRevision = 0;
    // The run history is replaced atomically on selection/load, never edited
    // per frame. This lets UI consumers detect changes in O(1) time.
    void ReplaceResults(RunKey key, std::vector<RunResult> loaded,
                        std::string gameplayRevision = {});
    std::string notice;
    LibraryDeletePending pendingDelete = LibraryDeletePending::None;
    std::string replayNotice; // explicit Results replay launch error

    void SelectSong(int index, const SongLibrary& songs);
    void MoveSong(int delta, const SongLibrary& songs);
    void SelectChart(int index, const SongLibrary& songs);
    void MoveChart(int delta, const SongLibrary& songs);
    void MoveTree(int delta, const SongLibrary& songs);
    // Retain a visible selection, or choose the first matching difficulty.
    bool ReconcileFilteredSelection(const SongLibrary& songs);
    bool HasFilteredSelection(const SongLibrary& songs) const;
    LibraryChartIdentity VisibleIdentity(const SongLibrary& songs) const;
    RunKey VisibleRunKey(const SongLibrary& songs) const;
    bool HistoryMatchesSelection(const SongLibrary& songs) const;
    const LibraryChart* Selected(const SongLibrary& songs) const;
    // Synchronous diagnostic/reference calculation; UI uses LibraryDifficultyWorker.
    std::optional<core::ChartDifficulty> SelectedDifficulty(const SongLibrary& songs) const;
};

// HOME retains the selected song even if the last library filter is
// empty; Song Select only previews a visible result. No borrowed pointer
// survives catalog publication.
const LibrarySong* SelectedMenuSong(const SongLibrary& library,
    const SongSelectUi& ui,bool requireVisible);
// Initial random selection is uniform over installed Song Sets, never
// over individual difficulties; preserve a preexisting user selection.
bool SelectStartupSong(const SongLibrary& library,SongSelectUi& ui,std::uint32_t seed);

// Immutable, unmodified built-in chart rating shared by summary and rows.
const core::ChartDifficulty& DemoChartDifficulty();
const std::string& DemoGameplayRevision();

// Borrowed until the next structural projection change. Copy an individual
// row before changing selection/search/catalog, never keep a row reference.
const std::vector<LibraryTreeEntry>& LibraryTreeRows(const SongLibrary& songs,
                                                     const SongSelectUi& ui);
// Returns rows.size() when the identity is absent.
std::size_t FindLibraryTreeRow(const std::vector<LibraryTreeEntry>& rows,
                               int song, int chart) noexcept;

// Sync and background publishes preserve selection with the same contract.
struct LibrarySelectionBookmark {
    std::filesystem::path file;
    std::string songSetId;
    std::string difficultyId;
    int song = 0;
    int chart = 0;
};
LibrarySelectionBookmark CaptureLibrarySelection(
    const SongLibrary& library, const SongSelectUi& ui);
void RestoreLibrarySelection(SongLibrary& library, SongSelectUi& ui,
    const LibrarySelectionBookmark& bookmark, std::string notice,
    std::string& menuStatus);

} // namespace locus::app
