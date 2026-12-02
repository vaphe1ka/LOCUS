#pragma once
#include "app/https_transport.h"
#include "app/publication_revision.h"
#include "core/chart_difficulty.h"
#include <optional>
#include <vector>

namespace locus::app::online {
inline constexpr std::size_t DescriptorLimit = 8192;
inline constexpr std::uint64_t OnlineArchiveBudget=8ULL*1024*1024*1024;
inline constexpr std::size_t OnlineArchiveCountLimit=4096;
// Pure admission policy, including extraction and a free-space reserve.
bool FitsArchiveBudget(std::uint64_t available,std::uint64_t stored,std::size_t count,
    std::uint64_t archiveBytes,bool cached) noexcept;
struct Revision {
    std::string revisionId, difficultyId, setId, publicationId, authoringDifficultyId;
    std::string gameplaySha256, manifestSha256, chartSha256, audioSha256;
    net::DownloadIdentity archive;
    std::uint64_t audioDurationMs = 0;
    int difficultyVersion = 0;
};
bool ValidRevision(const Revision& revision);
std::optional<std::string> PackagePath(std::string_view revisionId);
std::optional<Revision> ParseRevision(const net::HttpResult& response, std::string_view expectedId);

// Move-only lease for one verified, extracted revision. The directory is
// private to this lease. Destroy it off the UI thread after all audio/image
// consumers release paths. A crash can leave staging entries for later GC.
// This is a content capability, NOT permission to submit an online score.
class PreparedRevision final {
public:
    ~PreparedRevision();
    PreparedRevision(const PreparedRevision&)=delete;
    PreparedRevision& operator=(const PreparedRevision&)=delete;
    const Revision& Identity() const noexcept { return revision_; }
    const core::LoadedChart& Chart() const noexcept { return chart_; }
    const std::filesystem::path& Audio() const noexcept { return audio_; }
    const std::filesystem::path& Background() const noexcept { return background_; }
    const std::string& Title() const noexcept { return title_; }
    const std::string& Artist() const noexcept { return artist_; }
private:
    PreparedRevision()=default;
    friend bool InstallRevisionLocked(const std::filesystem::path&,const Revision&,
        const std::filesystem::path&,std::string&,const std::atomic_bool*,
        std::unique_ptr<PreparedRevision>*,bool);
    std::filesystem::path stage_,audio_,background_;
    Revision revision_;
    core::LoadedChart chart_;
    std::string title_,artist_;
};

// A store root is exclusively controlled by the application, separate from
// Songs and scoped to one trusted API origin. All paths passed by callers
// are trusted local paths, never names obtained from HTTP. No UI-thread I/O.
// Store original archives once per digest and immutable revision receipts.
// Failure may leave an unreferenced complete archive, never a new receipt
// pointing at a partially written archive in normal execution. The caller
// retains its downloaded file; archive may be empty if already cached.
// A power-loss or filesystem failure is detected by revalidation on open.
bool InstallRevision(const std::filesystem::path& root, const Revision& revision,
                     const std::filesystem::path& archive, std::string& error,
                     const std::atomic_bool* cancel = nullptr,
                     std::unique_ptr<PreparedRevision>* prepared = nullptr);

// Trusted API origin namespace; no server-supplied paths. Parent is the
// application's private data directory; create only on the worker.
// Pure canonical origin key, identical to the on-disk namespace.
std::optional<std::string> StoreKeyForOrigin(std::string_view origin);
std::optional<std::filesystem::path> StoreForOrigin(const std::filesystem::path& parent,
                                                     std::string_view origin);

// Worker-only adapter. Its concrete implementation owns the authenticated
// transport; neither this protocol nor the UI receives the bearer token.
class RevisionSource {
public:
    virtual ~RevisionSource() = default;
    virtual net::HttpResult Describe(std::string_view path, const std::atomic_bool& cancel) = 0;
    virtual net::HttpResult Download(std::string_view path, const net::DownloadIdentity& expected,
        const std::filesystem::path& target, const std::atomic_bool& cancel,
        const net::TransferProgress& progress) = 0;
};
enum class FetchStatus { Success, Cancelled, Unauthorized, Unavailable, RateLimited,
    TransportFailed, InvalidDescriptor, IntegrityFailed, LocalFailure };
enum class TransferPhase { Resolving, Downloading, Verifying };
struct MapTransferProgress {
    TransferPhase phase=TransferPhase::Resolving;
    std::uint64_t received=0,total=0;
};
using MapProgress=std::function<void(const MapTransferProgress&)>;
// One durable explicit transfer per authenticated owner/origin. Only an
// exact verified descriptor is persisted; credentials and partial bytes are
// never kept. Recovery reauthorizes the same immutable revision.
struct PendingDownload {
    Revision revision;
};
struct DownloadQueueSnapshot {
    bool readable=true;
    std::optional<PendingDownload> pending;
};
DownloadQueueSnapshot LoadPendingDownload(const std::filesystem::path& root,std::string_view owner);
bool DiscardPendingDownload(const std::filesystem::path& root,std::string_view owner,std::string_view revisionId);
FetchStatus FetchRevision(RevisionSource& source, const std::filesystem::path& root,
                          std::string_view id, const std::atomic_bool& cancel,const MapProgress& progress={},
                          std::string_view owner={});

// Stream a small bounded immutable replay into a private disposable stage.
// Returns bytes only after exact file size and hash verification. No cache
// receipt, no Songs write and no attempt authorization.
FetchStatus DownloadReplayBytes(RevisionSource& source,const std::filesystem::path& root,
    std::string_view path,const net::DownloadIdentity& expected,
    const std::atomic_bool& cancel,std::string& bytes);

struct PrepareResult {
    FetchStatus status=FetchStatus::TransportFailed;
    std::unique_ptr<PreparedRevision> lease;
};
// Same authenticated fetch/install pipeline, retaining the validated
// extraction instead of parsing/unpacking the archive a second time.
PrepareResult PrepareRevision(RevisionSource& source,const std::filesystem::path& root,
                              std::string_view id,const std::atomic_bool& cancel);

// Fail closed when the desktop decoder disagrees with the server duration.
// One millisecond accounts for server integer quantization/float rounding.
// The authoritative chart range is always derived from server milliseconds.
bool ValidatePlaybackDuration(const PreparedRevision& prepared,double actualSeconds,
                              std::string& error);

// Cheap worker-only cache presence probe. Does not hash, unpack or
// authorize anything. The full archive is always reverified before play.
std::optional<Revision> FindCachedRevision(const std::filesystem::path& root,
    std::string_view revisionId);

// Lightweight installed archive inventory. Each entry describes a complete
// immutable publication, not just the difficulty used to download it.
// No network or authorization; callers must reauthorize online play.
// Worker-only; reads a compact derived index, rebuilding missing/stale indexes
// from verified archives. Malformed receipts fail closed; output stays unchanged.
struct InstalledDifficulty {
    std::string authoringId,title,gameplaySha256,chartSha256;
    std::string revisionId; // empty until an authoritative descriptor is received
    std::size_t notes=0;
    std::string localGameplayRevision;
    core::ChartDifficulty rating;
};
struct InstalledPublication {
    Revision representative;
    std::vector<std::string> knownRevisionIds;
    std::string title,artist,mapper;
    std::vector<std::string> tags;
    double bpm=120;
    int previewStartMs=0;
    std::vector<InstalledDifficulty> difficulties;
};
bool ListInstalledPublications(const std::filesystem::path& root,
    std::vector<InstalledPublication>& publications,std::string& error);

// Discover existing origin stores without network, credentials or creating a store.
// A failed origin is reported separately so local Songs stay usable. Worker-only.
struct InstalledOrigin {
    std::filesystem::path root;
    std::vector<InstalledPublication> publications;
};
bool ListInstalledOrigins(const std::filesystem::path& parent,
    std::vector<InstalledOrigin>& origins,std::size_t& skipped,std::string& error,
    const std::atomic_bool* cancel=nullptr);

// Offline-only chart lease. Deliberately has no server revision/attempt
// capability, even if the chosen difficulty has a known server ID.
class PreparedOfflineChart final {
public:
    ~PreparedOfflineChart();
    PreparedOfflineChart(const PreparedOfflineChart&)=delete;
    PreparedOfflineChart& operator=(const PreparedOfflineChart&)=delete;
    const core::LoadedChart& Chart() const noexcept {return chart_;}
    const std::filesystem::path& Audio() const noexcept {return audio_;}
    const std::filesystem::path& Background() const noexcept {return background_;}
    const std::string& Title() const noexcept {return title_;}
    const std::string& Artist() const noexcept {return artist_;}
    const std::string& GameplaySha256() const noexcept {return gameplaySha256_;}
    std::uint64_t AudioDurationMs() const noexcept {return audioDurationMs_;}
private:
    PreparedOfflineChart()=default;
    friend std::unique_ptr<PreparedOfflineChart> PrepareInstalledChart(
        const std::filesystem::path&,std::string_view,std::string_view,
        std::string&,const std::atomic_bool*);
    std::filesystem::path stage_,audio_,background_;
    core::LoadedChart chart_;
    std::string title_,artist_,gameplaySha256_;
    std::uint64_t audioDurationMs_=0;
};
// Worker-only: revalidate archive and effective content, never trust the
// derived inventory as proof of bytes. The representative receipt identifies
// the complete archive; authoringId selects any difficulty within it.
std::unique_ptr<PreparedOfflineChart> PrepareInstalledChart(
    const std::filesystem::path& root,std::string_view representativeRevision,
    std::string_view authoringId,std::string& error,const std::atomic_bool* cancel=nullptr);

// Batch payload read for modified ratings. One verified extraction per
// publication, no persistent expanded archive or audio lease.
bool ReadInstalledCharts(const std::filesystem::path& root,std::string_view representativeRevision,
    std::map<std::string,core::LoadedChart>& charts,std::string& error,
    const std::atomic_bool* cancel=nullptr);

// Materialize into an exclusively owned, empty directory outside the store
// and Songs. Caller cleans it even on failure. Revalidates archive identity
// and effective gameplay identity; does not decode audio or authorize play.
bool MaterializeRevision(const std::filesystem::path& root, std::string_view revisionId,
                         const std::filesystem::path& stage, Revision& revision,
                         ValidatedPackage& package, std::string& error);
}
