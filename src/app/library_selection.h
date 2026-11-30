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
enum class LibrarySort { Title, Artist, Mapper, Difficulty, Bpm };
enum class LibrarySearchField { All, Title, Artist, Mapper, Tags, DifficultyName };
struct LibraryFilter {
    LibrarySort sort = LibrarySort::Title;
    LibrarySearchField field = LibrarySearchField::All;
    bool descending = false;
    std::optional<double> minimumDifficulty, maximumDifficulty;
    bool operator==(const LibraryFilter& other) const noexcept {
        return std::tie(sort,field,descending,minimumDifficulty,maximumDifficulty) ==
            std::tie(other.sort,other.field,other.descending,other.minimumDifficulty,other.maximumDifficulty);
    }
};
struct LibrarySearchMatch {
    int song = 0;
    std::vector<int> charts;
    double highestDifficulty = 0.0;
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
    std::size_t matchedChartCount = 0;
    std::size_t Position(int song) const noexcept;
    const LibrarySearchMatch* Find(int song) const noexcept;
    std::string query;
    std::string normalizedQuery;
    bool queryValid = false;
    LibraryFilter filter;
    std::uint64_t matchGeneration = 0;
    void Refresh(const SongLibrary& library);
    const std::vector<LibrarySearchMatch>& Match(
        const SongLibrary& library, const std::string& text,
        const LibraryFilter& settings = {});
};

// Flattened rows are a projection of catalog revision, query and expanded
// song, not of the focused difficulty. All browser consumers borrow it.
struct LibraryTreeCache {
    const SongLibrary* source = nullptr;
    std::uint64_t sourceRevision = 0;
    std::uint64_t generation = 0;
    int expandedSong = -1;
    std::uint64_t matchGeneration = 0;
    std::vector<LibraryTreeEntry> rows;
    std::vector<std::size_t> parents, children, matchedCounts;
    std::size_t Find(int song, int chart) const noexcept;
};

// Only the selected difficulty is materialized for modified ratings. The
// catalog itself remains compact, and rate adjustment never reparses a file.
struct SelectedRateDifficultyCache {
    const SongLibrary* source = nullptr;
    std::uint64_t revision = 0;
    int song = -1, chart = -1;
    int rate = 0;
    core::ModFlags transforms=0;
    std::uint32_t seed=0;
    bool attemptedLoad = false;
    std::optional<core::LoadedChart> payload;
    std::optional<core::ChartDifficulty> rating;
};

// Shared exact-rate evaluator. The caller owns an isolated cache and may
// run this off the frame thread using a copied compact catalog record.
std::optional<core::ChartDifficulty> EvaluateSelectedRateDifficulty(
    SelectedRateDifficultyCache& cache,const LibraryChart* selected,bool demo,
    int rate,core::ModFlags transforms,std::uint32_t seed);

struct SongSelectUi {
    core::PlayMods mods;
    bool modsOpen=false;
    void ToggleMod(core::PlayMod mod) noexcept;
    // 0 = the built-in demo, 1..N = permanent user Songs.
    int selectedSong = 0;
    int selectedChart = 0;
    bool treeChartFocused = true;
    std::string search;
    LibraryFilter filter;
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
    const LibraryChart* Selected(const SongLibrary& songs) const;
    std::optional<core::ChartDifficulty> SelectedDifficulty(const SongLibrary& songs) const;
    mutable SelectedRateDifficultyCache rateDifficulty;
};

// Immutable, unmodified built-in chart rating shared by summary and rows.
const core::ChartDifficulty& DemoChartDifficulty();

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
