#pragma once

#include "core/chart_json.h"
#include "core/chart_difficulty.h"
#include "core/tempo_map.h"

#include <atomic>
#include <cstdint>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#include <unordered_map>
#include <utility>

namespace locus::app::online { class PreparedOfflineChart; }
namespace locus::app {

// LOCUS local user data survives executable rebuilds, working-directory
// changes and application restarts. On Windows: %LOCALAPPDATA%/LOCUS.
std::filesystem::path UserDataDirectory();

// Disk-only export of an explicitly selected saved set. Safe to call
// off the frame thread: no borrowed catalog or editor state. Publication
// requires playable charts; an ordinary backup export may preserve old charts.
bool ExportSavedSongSet(const std::filesystem::path& root,const std::filesystem::path& setFolder,
    const std::string& expectedSetId,const std::filesystem::path& archive,std::string& error,
    bool requirePlayable=false);

// UI-facing catalog record, owned independently of the heavy gameplay payload.
// This boundary allows lazy chart loading without redesigning menu presenters.
struct LibraryChartMetadata {
    std::string title;
    std::string difficultyId;
    std::size_t noteCount = 0;
};

// Shared typed identity for an immutable downloaded snapshot. It has no
// writable Songs path; server identities never replace local authoring IDs.
struct InstalledSetRef {
    std::filesystem::path root;
    std::string setId,publicationId,representativeRevision;
};
struct LibraryChart {
    LibraryChartMetadata metadata;
    std::filesystem::path file;
    // Catalog records contain no authored note storage.
    bool CopyPayload(core::LoadedChart& result,std::string& error) const;
    bool HasPayload() const noexcept {
        return !songSetId.empty() && (installed||indexedFingerprintValid) && !gameplayRevision.empty();
    }
    void RefreshMetadata(const core::LoadedChart& chart) {
        metadata = {chart.title,chart.difficultyId,chart.route.turns.size()};
    }
    std::filesystem::path audioFile; // Actual revision for this difficulty.
    // Calculated once from validated gameplay, reused across library views.
    // Display title, file rename or metadata-only editor changes do not alter it.
    std::string gameplayRevision;
    std::string songSetId; // identity of the manifest that authorized this chart
    core::ChartDifficulty difficulty; // Reused while file and timing are unchanged.
    // Transient index fingerprint, not serialized with charts or Song Sets.
    std::uintmax_t indexedFileSize = 0;
    std::filesystem::file_time_type indexedWriteTime{};
    std::uint64_t indexedContentFingerprint = 0;
    bool indexedFingerprintValid = false;
    std::shared_ptr<const InstalledSetRef> installed;
    std::string onlineRevisionId,onlineGameplaySha256;
    bool MatchesInstalledPayload(const core::LoadedChart& chart) const;
    std::unique_ptr<online::PreparedOfflineChart> OpenInstalled(
        std::string& error,const std::atomic_bool* cancel=nullptr) const;
};

struct LibrarySong {
    std::filesystem::path audioFile; // Representative; play LibraryChart::audioFile.
    std::string title; // Original filename, without version metadata.
    std::vector<LibraryChart> charts; // Different authored difficulties.
    std::string id;             // Stable identity from Song Set metadata.
    std::string artist;         // Song Set artist.
    std::string mapper;         // Song Set-wide mapper.
    std::vector<std::string> tags; // Shared by all difficulties.
    std::filesystem::path folder; // Parent of all managed chart files.
    bool managed = false;       // True after a valid current Song Set manifest is indexed.
    int previewStartMs = 0; // Song Set menu preview, independent of BPM/offset.
    double bpm = 120.0; // Authoritative Song Set tempo.
    int offsetMs = 0; // Shared beat-zero position.
    std::vector<core::TempoMarker> tempoMap;
    std::filesystem::path backgroundImage; // Optional Song Set art (not chart timing).
    std::shared_ptr<const InstalledSetRef> installed; // read-only downloaded publication
};

// Reuse compact summaries only when file signatures and authoritative
// timing are unchanged.
struct LibraryRefreshStats {
    std::size_t parsedCharts = 0;
    std::size_t reusedCharts = 0;
    std::size_t calculatedDifficulties = 0;
    // Maximum notes in any single parsed chart, not total catalog notes.
    std::size_t peakParsedNotes = 0;
    // Chart JSON bytes read through fingerprint-only and parse paths.
    // Excludes manifests, audio and OS filesystem/cache overhead.
    std::uintmax_t fingerprintBytes = 0;
    std::uintmax_t parsedBytes = 0;
    // OS canonicalization probes for shared audio during the chart walk.
    // Should scale with distinct audio files, not difficulty count.
    std::size_t resolvedAudioPaths = 0;
    // First-pass manifest attempts, including missing/invalid sets.
    std::size_t manifestReads = 0;
};

// One outcome per selected file, including committed-but-unindexed data.
struct LibraryImportResult {
    std::filesystem::path source, installed;
    bool package = false;
    bool indexed = false;
    std::string error;
};
struct LibraryImportBatch {
    std::vector<LibraryImportResult> files;
    std::size_t ImportedCount() const noexcept;
    std::string Summary() const;
};

// Exact receipt of an exclusive chart publication. A later catalog scan
// or reopen cannot redefine the generation written by this transaction.
struct CreatedDifficulty {
    std::filesystem::path file;
    std::uint64_t fingerprint=0;
    std::string difficultyId;
};

// On-disk Songs folders are authoritative. The RAM index can be seeded by
// an optional derived persistent cache and is refreshed at startup/import,
// or explicit rescan, never for every play.
// Notes and audio are materialized only for the selected difficulty.
class SongLibrary {
public:
    explicit SongLibrary(std::filesystem::path root,std::filesystem::path onlineParent={})
        : root_(std::move(root)),onlineParent_(std::move(onlineParent)) {}

    bool Refresh(std::string& message,
                 const std::atomic<bool>* cancelled = nullptr,
                 bool persistentCache = false);
    // Publish an isolated scan only on the main thread, once its original
    // catalog generation was validated by the caller.
    bool PublishScannedIndex(SongLibrary&& scanned);
    // A worker for metadata/tempo needs only one compact set, not a copy
    // of the entire catalog. Publish only a nonstructural update of that
    // set and only if the owner generation still matches the request.
    SongLibrary SnapshotSet(int songIndex) const;
    bool PublishSetUpdate(SongLibrary&& snapshot,std::uint64_t revision,
                          std::uint64_t diskEpoch);
    // Import stages shared Song Set audio, then atomically saves the chart JSON.
    // Repeat imports update a difficulty without modifying any other chart's
    // audio; multiple revisions still appear under one logical song.
    bool Import(const std::filesystem::path& sourceChart,
                std::filesystem::path& installedChart, std::string& error);
    // Save a new difficulty directly to a Song Set. An optional target folder
    // adds the difficulty to an existing set after verifying shared audio.
    // Explicitly add a foreign chart to an existing Song Set. The audio
    // must be byte-identical to the Set's shared audio; never replace it.
    // Import/export portable .locuspack (ZIP store-only) bundles, merging
    // existing sets by identity and retaining unmentioned difficulties.
    // Import one empty authoring draft for each distinct audio/timing combination.
    LibraryImportBatch ImportOsuTiming(const std::filesystem::path& source,
                                       const std::atomic<bool>* cancelled = nullptr);
    bool ImportPackage(const std::filesystem::path& archive,
                       std::filesystem::path& installedSet,
                       std::string& error);
    LibraryImportBatch ImportFiles(const std::vector<std::filesystem::path>& sources,
                                   const std::filesystem::path& targetSet = {},
                                   const std::atomic<bool>* cancelled = nullptr);
    bool ExportPackage(const std::filesystem::path& setFolder,
                       const std::filesystem::path& archive,
                       std::string& error);
    bool ImportIntoSet(const std::filesystem::path& sourceChart,
                       const std::filesystem::path& targetSet,
                       std::filesystem::path& installedChart,
                       std::string& error);
    bool CreateDifficulty(const std::filesystem::path& sourceAudio,
                          const core::LoadedChart& chart,
                          std::filesystem::path& installedChart,
                          std::string& error,
                          const std::filesystem::path& targetSet = {});
    // Disk transaction only. Caller owns the eventual index refresh;
    // a receipt is issued only after the chart and its manifest commit.
    // An expectedSetId additionally guards the opened identity and timing.
    bool CreateDifficultyOnDisk(const std::filesystem::path& sourceAudio,
                          const core::LoadedChart& chart,CreatedDifficulty& receipt,
                          std::string& error,const std::filesystem::path& targetSet = {},
                          const std::string& expectedSetId = {});
    bool DuplicateDifficulty(const std::filesystem::path& original,
                             std::filesystem::path& copied,
                             std::string& error);
    bool DuplicateDifficultyOnDisk(const std::filesystem::path& original,
                                     CreatedDifficulty& receipt,std::string& error);
    bool TrashDifficultyOnDisk(const std::filesystem::path& chart,std::string& error);
    bool TrashSongSetOnDisk(const std::filesystem::path& folder,std::string& error);
    bool RestoreLastDeletedOnDisk(std::string& error);
    bool TrashDifficulty(const std::filesystem::path& chart,
                         std::string& error);
    bool TrashSongSet(const std::filesystem::path& folder,
                      std::string& error);
    bool RestoreLastDeleted(std::string& error);
    // Atomically update the whole Song Set's display fields, not charts.
    bool SetSongMetadata(int songIndex, const std::string& title,
                         const std::string& artist, const std::string& mapper,
                         const std::vector<std::string>& tags,
                         std::string& error);
    bool SetPreviewStartMs(int songIndex, int timeMs, std::string& error);
    // Validates all difficulties before publishing Song Set timing.
    bool SetSongTiming(int songIndex, double bpm, int offsetMs,
                       const core::LoadedChart* currentDraft, std::string& error);
    bool SetSongTempoMap(int songIndex,
                         const std::vector<core::TempoMarker>& markers,
                         const core::LoadedChart* currentDraft,
                         std::string& error);
    // Empty source removes art; otherwise installs an independent library copy.
    bool SetBackgroundImage(int songIndex, const std::filesystem::path& source,
                            std::string& error);
    bool FindChart(const std::filesystem::path& path,
                   int& songIndex, int& chartIndex) const;
    bool FindChartById(const std::string& songSetId,const std::string& difficultyId,
                       int& songIndex,int& chartIndex) const;

    const std::filesystem::path& Root() const noexcept { return root_; }
    const std::filesystem::path& OnlineParent() const noexcept { return onlineParent_; }
    const std::vector<LibrarySong>& Songs() const noexcept { return songs_; }
    const LibraryRefreshStats& LastRefreshStats() const noexcept { return lastRefreshStats_; }
    // Monotonically changes whenever the in-memory library index is modified.
    // Presenters use this in place of inspecting all song/chart strings every frame.
    std::uint64_t Revision() const noexcept { return revision_; }
    // Separate from UI/index revision. Mark before any potential write, even
    // when a disk commit can succeed but the subsequent rescan fails.
    void MarkDiskMutation() noexcept { ++diskMutationEpoch_; }
    std::uint64_t DiskMutationEpoch() const noexcept { return diskMutationEpoch_; }
    std::size_t ChartCount() const noexcept;

private:
    bool ImportChart(const std::filesystem::path& sourceChart,
                     const std::filesystem::path& targetSet,
                     std::filesystem::path& installedChart, std::string& error);
    bool ImportChartOnDisk(const std::filesystem::path& sourceChart,
                           const std::filesystem::path& targetSet,
                           std::filesystem::path& installedChart, std::string& error);
    bool ImportPackageOnDisk(const std::filesystem::path& archive,
                             std::filesystem::path& installedSet,
                             std::vector<std::string>& incomingIds, std::string& error);
    void VerifyImports(LibraryImportBatch& batch,
                       const std::vector<std::vector<std::string>>& packageIds);
    struct CatalogLookup {
        std::unordered_map<std::filesystem::path,std::pair<int,int>> files;
        std::unordered_map<std::string,int> sets;
        std::vector<std::unordered_map<std::string,int>> difficulties;
        std::size_t chartCount=0;
    };
    static CatalogLookup BuildLookup(const std::vector<LibrarySong>& songs);
    void UpdateSongPositions(int songIndex);
    std::filesystem::path root_,onlineParent_;
    std::vector<LibrarySong> songs_;
    CatalogLookup lookup_;
    LibraryRefreshStats lastRefreshStats_{};
    std::uint64_t revision_ = 0;
    std::uint64_t diskMutationEpoch_ = 0;
};

} // namespace locus::app
