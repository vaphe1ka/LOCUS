#pragma once
#include "app/account_protocol.h"
#include "app/online_catalog.h"
#include "app/online_review.h"
#include "app/online_attempt.h"
#include "app/replay_submission.h"
#include "app/online_score.h"
#include "app/online_publication.h"
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

namespace locus::app::account {
// This interface is used only by the session owner thread. Transport adapters
// may return a new session but must never publish a profile themselves.
struct PrivacyResult {
    online::FetchStatus status=online::FetchStatus::TransportFailed;
    std::optional<PrivacyPage> page;
};
class SessionBackend {
public:
    virtual ~SessionBackend() = default;
    virtual SignInResult SignIn(const std::atomic_bool& cancel) = 0;
    virtual SignInResult Restore(const std::atomic_bool&) { return {SignInStatus::NoSavedSession, {}}; }
    // Called only after the manager validates the new session; no access
    // token may be persisted. Default backend is volatile.
    virtual bool Remember(const Session&) { return true; }
    virtual bool Forget() { return true; }
    virtual void Close() noexcept {}
    virtual SignInResult Refresh(const Session& current, const std::atomic_bool& cancel) = 0;
    virtual bool Revoke(const Session& current, const std::atomic_bool& cancel) = 0;
    virtual bool OpenAccountManagement() { return false; }
    virtual PrivacyResult Privacy(const Session&,PrivacyAction,int,const std::atomic_bool&) {
        return {online::FetchStatus::Unavailable,{}};
    }
    virtual online::PrepareResult PrepareMap(const Session&,std::string_view,const std::atomic_bool&) {
        return {online::FetchStatus::Unavailable,{}};
    }
    virtual online::SpectatorPrepareResult PreparePublicReplay(const Session&,const online::SpectatorSelection&,const std::atomic_bool&) {
        return {online::FetchStatus::Unavailable,{}};
    }
    virtual std::optional<std::string> NewAttemptRequestId() { return {}; }
    virtual online::AttemptResult Issue(const Session&,const online::AttemptRequest&,const std::atomic_bool&) {
        return {online::AttemptStatus::Unavailable,{}};
    }
    virtual bool SupportsReplayOutbox() const noexcept { return false; }
    virtual online::AttemptRecoveryStatus RecoverAttempt(const Session&,const std::atomic_bool&) {
        return online::AttemptRecoveryStatus::Clean;
    }
    // Called only when no live playback or unsaved trace owns the intent.
    virtual void ReleaseAttemptIntent() noexcept {}
    // Local persistence is independent of live tokens: a completed taken
    // lease retains its original owner even if authentication has failed.
    virtual online::OutboxStatus SaveReplay(std::string_view,const online::AttemptReceipt&,
        double,const core::ReplayTrace&,std::string& error) {
        error="Replay outbox unavailable.";return online::OutboxStatus::LocalFailure;
    }
    virtual bool PendingReplays(const Session&,online::OutboxIndex&,std::string& error) {
        error="Replay outbox unavailable.";return false;
    }
    virtual online::SubmissionResult SubmitReplay(const Session&,std::string_view,const std::atomic_bool&) {
        return {online::SubmissionStatus::Unavailable,{}};
    }
    virtual bool DiscardReplay(const Session&,std::string_view,std::string& error){
        error="Replay discard unavailable.";return false;
    }
    virtual online::ScoreResult PollScore(const Session&,const online::AttemptReceipt&,
        std::size_t,const std::atomic_bool&) {
        return {online::ScoreStatus::Unavailable,{}};
    }
    virtual online::OwnerSetResult FetchOwnerSet(const Session&,std::string_view,const std::atomic_bool&) {
        return {online::FetchStatus::Unavailable,{}};
    }
    virtual online::OwnerSetResult ChangeOwnerSet(const Session&,const online::OwnerSet&,bool,const std::atomic_bool&) {
        return {online::FetchStatus::Unavailable,{}};
    }
    virtual online::PublicationResult PublishMap(const Session&,const online::PublicationRequest&,
        const std::filesystem::path&,bool,const std::atomic_bool&) {
        return {online::PublicationStatus::Unavailable,{}};
    }
    virtual online::ReviewResult FetchReview(const Session&,const online::ReviewRequest&,const std::atomic_bool&){
        return {online::FetchStatus::Unavailable,{}};
    }
    virtual online::RankingResult FetchRanking(const Session&,const std::atomic_bool&){
        return {online::FetchStatus::Unavailable,{}};
    }
    virtual online::ProfileResult FetchProfile(const Session&,std::string_view,const online::ProfileQuery&,const std::atomic_bool&){
        return {online::FetchStatus::Unavailable,{}};
    }
    virtual online::LeaderboardResult FetchLeaderboard(const Session&,std::string_view,const online::LeaderboardQuery&,const std::atomic_bool&){
        return {online::FetchStatus::Unavailable,{}};
    }
    virtual online::HistoryResult FetchHistory(const Session&,std::string_view,const std::atomic_bool&) {
        return {online::FetchStatus::Unavailable,{}};
    }
    virtual online::CatalogResult FetchCatalog(const Session&, std::string_view,const online::CatalogQuery&, const std::atomic_bool&) {
        return {online::FetchStatus::Unavailable,{}};
    }
    virtual online::DownloadQueueSnapshot LoadMapDownload(const Session&) {return {};}
    virtual bool DiscardMapDownload(const Session&,std::string_view) {return false;}
    virtual online::FetchStatus FetchMap(const Session&, std::string_view, const std::atomic_bool&,const online::MapProgress&) {
        return online::FetchStatus::Unavailable;
    }
};

enum class ManagementPhase { Idle, Queued, Running, Opened, Failed };
struct ManagementView {
    ManagementPhase phase=ManagementPhase::Idle;
    std::uint64_t revision=0;
};
enum class SessionPhase { SignedOut, Restoring, SigningIn, SignedIn, Refreshing, SigningOut, Failed };
struct SessionView {
    SessionPhase phase = SessionPhase::SignedOut;
    std::optional<Player> player;
    SignInStatus error = SignInStatus::Success;
    // True if the local session was discarded without confirmed remote revocation.
    bool revocationUnconfirmed = false;
    std::uint64_t revision = 0;
    std::string suspensionReason;
};

enum class MapFetchPhase { Idle, Queued, Running, Succeeded, Failed, Cancelled };
struct PrivacyView {
    MapFetchPhase phase=MapFetchPhase::Idle;
    std::string playerId;
    online::FetchStatus status=online::FetchStatus::Success;
    std::optional<PrivacyPage> page;
    std::uint64_t revision=0;
};
struct MapFetchView {
    MapFetchPhase phase = MapFetchPhase::Idle;
    std::string revisionId;
    std::string playerId;
    online::FetchStatus status = online::FetchStatus::Success;
    std::uint64_t revision = 0;
    online::MapTransferProgress progress;
    bool pending=false,journalError=false;
};

// Immutable page snapshots are shared rather than copied every UI frame.
struct CatalogView {
    MapFetchPhase phase = MapFetchPhase::Idle;
    std::string playerId;
    std::string after;
    online::FetchStatus status = online::FetchStatus::Success;
    std::shared_ptr<const online::CatalogPage> page;
    std::uint64_t revision = 0;
    online::CatalogQuery query;
    std::optional<online::InstalledTarget> installedTarget;
    std::optional<std::pair<int,core::ModFlags>> autoLaunch;
};

struct OwnerSetView {
    MapFetchPhase phase=MapFetchPhase::Idle;
    std::string playerId,authoringId;
    online::FetchStatus status=online::FetchStatus::Success;
    std::optional<online::OwnerSet> entry;
    std::uint64_t revision=0;
};
struct PublicationView {
    MapFetchPhase phase=MapFetchPhase::Idle;
    std::string playerId;
    online::PublicationRequest request;
    online::PublicationStatus status=online::PublicationStatus::Success;
    std::optional<online::PublicationReceipt> receipt;
    std::uint64_t revision=0;
};

struct ReviewView {
    MapFetchPhase phase=MapFetchPhase::Idle;
    std::string playerId;
    online::FetchStatus status=online::FetchStatus::Success;
    std::shared_ptr<const online::ReviewPage> page;
    std::uint64_t revision=0;
    online::ReviewRequest request;
    bool conflict=false;
};
struct RankingView {
    MapFetchPhase phase=MapFetchPhase::Idle;
    std::string playerId;
    online::FetchStatus status=online::FetchStatus::Success;
    std::shared_ptr<const online::RankingPage> page;
    std::uint64_t revision=0;
};
struct PublicProfileView {
    MapFetchPhase phase=MapFetchPhase::Idle;
    std::string playerId,targetId;
    online::FetchStatus status=online::FetchStatus::Success;
    std::shared_ptr<const online::PublicProfile> profile;
    std::uint64_t revision=0;
    online::ProfileQuery query;
};
struct LeaderboardView {
    MapFetchPhase phase=MapFetchPhase::Idle;
    std::string playerId,revisionId;
    online::FetchStatus status=online::FetchStatus::Success;
    std::shared_ptr<const online::LeaderboardPage> page;
    std::uint64_t revision=0;
    online::LeaderboardQuery query;
};
struct HistoryView {
    MapFetchPhase phase=MapFetchPhase::Idle;
    std::string playerId,after;
    online::FetchStatus status=online::FetchStatus::Success;
    std::shared_ptr<const online::HistoryPage> page;
    std::uint64_t revision=0;
};

enum class LaunchPhase { Idle, QueuedPrepare, Preparing, QueuedIssue, Issuing, Ready, Retryable,
    Failed, Cancelled, Taken };
struct LaunchView {
    LaunchPhase phase=LaunchPhase::Idle;
    std::string playerId, revisionId;
    int ratePercent=100;
    core::ModFlags flags=0;
    online::FetchStatus preparationStatus=online::FetchStatus::Success;
    online::AttemptStatus attemptStatus=online::AttemptStatus::Success;
    std::uint64_t revision=0;
    bool spectator=false;
};
// One-shot capability. The application owns it after Take, and must return
// it after stopping all audio/art consumers, before destroying the manager.
// No credential or arbitrary mutable server request is carried to gameplay.
class OnlineLaunch final {
public:
    const online::PreparedRevision& Map() const noexcept { return spectator_?*spectator_->map:*map_; }
    bool IsSpectator() const noexcept {return bool(spectator_);}
    const online::AttemptReceipt& Attempt() const { return receipt_.value(); }
    core::PlayMods Mods() const noexcept {
        if(receipt_)return receipt_->Mods();
        core::PlayMods mods;
        mods.flags=spectator_->detail.modFlags;mods.randomSeed=spectator_->detail.modSeed;
        mods.SetRatePercent(spectator_->detail.ratePercent);return mods;
    }
    const online::PublicScoreDetail* SpectatorDetail() const noexcept {return spectator_?&spectator_->detail:nullptr;}
    const std::shared_ptr<const online::VerifiedScore>& SpectatorScore() const noexcept {return spectatorScore_;}
    std::optional<core::ReplayTrace> TakeSpectatorTrace(){
        if(!spectator_||spectator_->trace.events.empty())return {};
        auto trace=std::move(spectator_->trace);
        spectator_->trace.events.clear();return trace;
    }
    const std::string& PlayerId() const noexcept { return playerId_; }
    ~OnlineLaunch()=default;
    OnlineLaunch(const OnlineLaunch&)=delete;
    OnlineLaunch& operator=(const OnlineLaunch&)=delete;
private:
    friend class SessionManager;
    OnlineLaunch(std::unique_ptr<online::PreparedRevision> map,online::AttemptReceipt receipt,std::string playerId)
        :map_(std::move(map)),receipt_(std::move(receipt)),playerId_(std::move(playerId)) {}
    OnlineLaunch(std::unique_ptr<online::PreparedSpectator> spectator,std::string playerId)
        :spectator_(std::move(spectator)),playerId_(std::move(playerId)) {
        const auto& d=spectator_->detail;
        online::VerifiedScore score;
        score.attemptId=d.attemptId;score.grades=d.grades;score.statistics=spectator_->statistics;
        score.accuracyPercent=d.accuracyPercent;score.pp=d.pp;score.stars=d.stars;
        score.difficultyVersion=d.difficultyVersion;score.performanceVersion=d.performanceVersion;
        score.rankApproved=d.rankApproved;score.modFlags=d.modFlags;score.ratePercent=d.ratePercent;
        spectatorScore_=std::make_shared<const online::VerifiedScore>(std::move(score));
    }
    std::unique_ptr<online::PreparedRevision> map_;
    std::optional<online::AttemptReceipt> receipt_;
    std::unique_ptr<online::PreparedSpectator> spectator_;
    std::shared_ptr<const online::VerifiedScore> spectatorScore_;
    std::string playerId_;
    bool completionCaptured_=false;
};

enum class ReplaySavePhase { Idle, Queued, Saving, Saved, Failed };
struct ReplaySaveView {
    ReplaySavePhase phase=ReplaySavePhase::Idle;
    std::string playerId,requestId;
    online::OutboxStatus status=online::OutboxStatus::Saved;
    std::uint64_t revision=0;
};
struct ReplayQueueEntry {
    std::string requestId;
    std::optional<online::SubmissionStatus> status; // last observed in this login
    std::optional<online::AttemptState> state;
};
enum class ReplayQueueAction { Refresh, Retry, Discard };
enum class QueueCommandStatus { Idle, Queued, Running, Done, Failed };
struct ReplayQueueView {
    std::string playerId,requestId;
    std::size_t pending=0;
    bool scanning=false,submitting=false,available=false;
    online::SubmissionStatus status=online::SubmissionStatus::Waiting;
    std::uint64_t revision=0;
    std::shared_ptr<const std::vector<ReplayQueueEntry>> entries;
    QueueCommandStatus commandStatus=QueueCommandStatus::Idle;
    std::string commandId;
    online::AttemptRecoveryStatus attemptRecovery=online::AttemptRecoveryStatus::Clean;
};

// One live result only; account history will use its own paged API.
struct OnlineScoreView {
    std::string playerId,requestId;
    bool accepted=false,polling=false;
    online::ScoreStatus status=online::ScoreStatus::Waiting;
    std::shared_ptr<const online::VerifiedScore> score;
    std::uint64_t revision=0;
};

// A UI frame observes all related account state under one lock.
// Page payloads remain immutable shared pointers; no page data is copied.
struct OnlineBrowserView {
    SessionView session;
    CatalogView catalog;
    MapFetchView fetch;
    LaunchView launch;
    ReplayQueueView queue;
    HistoryView history;
    LeaderboardView leaderboard;
    PublicProfileView profile;
    RankingView ranking;
    ReviewView review;
};
struct OnlineDeliveryView {
    ReplaySaveView save;
    ReplayQueueView queue;
    OnlineScoreView score;
};

// One sleeping worker owns credentials and all network operations. The UI
// sees a credential-free copy, never waits for I/O, and can invalidate a
// pending operation immediately. Destruction cancels and joins the worker.
class SessionManager {
public:
    explicit SessionManager(std::unique_ptr<SessionBackend> backend,std::string originKey={});
    ~SessionManager();
    SessionManager(const SessionManager&) = delete;
    SessionManager& operator=(const SessionManager&) = delete;
    bool BeginSignIn();
    bool BeginAccountManagement();
    ManagementView ManagementSnapshot() const;
    bool BeginRestore();
    void SignOut();
    SessionView Snapshot() const;
    bool BeginPrivacy(PrivacyAction action,std::string_view expectedOwner,std::uint64_t expectedRevision);
    PrivacyView PrivacySnapshot() const;
    OnlineBrowserView BrowserSnapshot() const;
    OnlineDeliveryView DeliverySnapshot() const;
    bool BeginMapFetch(std::string_view revisionId);
    bool RetryMapFetch(std::uint64_t revision);
    bool DiscardMapFetch(std::uint64_t revision);
    void CancelMapFetch();
    MapFetchView MapFetchSnapshot() const;
    bool BeginCatalog(bool nextPage = false);
    bool BeginCatalogSearch(const online::CatalogQuery& query,
        std::optional<std::uint64_t> expectedRevision={});
    bool BeginInstalledCatalog(const online::InstalledTarget& target,
        std::optional<std::pair<int,core::ModFlags>> play={});
    void CancelCatalog();
    CatalogView CatalogSnapshot() const;
    // Caller owns the already exported immutable archive and its identity.
    // No file IO on the calling thread; retry reconciles the same UUID.
    bool BeginPublication(const online::PublicationRequest& request,const std::filesystem::path& archive,
        std::string_view expectedOwner={});
    bool CancelPublication(std::uint64_t revision);
    bool RefreshPublication(std::uint64_t revision,bool retryUpload=false);
    PublicationView PublicationSnapshot() const;
    bool BeginOwnerSet(std::string_view authoringId);
    bool BeginSetVisibility(std::uint64_t revision,bool withdraw);
    void CancelOwnerSet();
    OwnerSetView OwnerSetSnapshot() const;
    bool BeginCompetition(std::string_view revisionId,std::uint64_t catalogRevision);
    bool BeginReviewQueue(std::optional<std::uint64_t> nextRevision={});
    bool BeginModeration(online::ModerationKind kind,std::string_view target={},std::uint64_t sourceRevision=0);
    bool BeginReport(const online::ReportSubmission& report,std::uint64_t sourceRevision,bool fromProfile);
    bool RefreshReview(std::uint64_t revision);
    bool BeginReviewDecision(std::uint64_t revision,std::string_view target,std::string_view operation,std::string_view reason);
    void CancelReview();
    ReviewView ReviewSnapshot() const;
    bool BeginRanking();
    void CancelRanking();
    RankingView RankingSnapshot() const;
    bool BeginProfile(std::string_view playerId,bool history=false,std::optional<std::uint64_t> nextRevision={});
    void CancelProfile();
    PublicProfileView ProfileSnapshot() const;
    bool BeginLeaderboard(std::string_view revisionId,std::uint64_t catalogRevision,
        online::LeaderboardQuery query={},std::optional<std::uint64_t> nextRevision={});
    void CancelLeaderboard();
    LeaderboardView LeaderboardSnapshot() const;
    bool BeginHistory(bool nextPage=false);
    void CancelHistory();
    HistoryView HistorySnapshot() const;
    // Selection is a revision UUID from the current visible page, not a row index.
    bool BeginCatalogMapFetch(std::string_view revisionId, std::uint64_t catalogRevision);
    bool BeginOnlineLaunch(std::string_view revisionId,std::uint64_t catalogRevision,
                           int ratePercent,core::ModFlags flags);
    bool BeginPublicReplay(std::string_view attemptId,std::uint64_t sourceRevision,bool fromProfile);
    bool RetryOnlineLaunch(std::uint64_t launchRevision);
    void CancelOnlineLaunch();
    LaunchView LaunchSnapshot() const;
    std::unique_ptr<OnlineLaunch> TakeOnlineLaunch(std::uint64_t launchRevision);
    // Leaves the caller's pointer intact on a mismatch; success transfers
    // destruction to the account worker (even after sign-out).
    bool ReturnOnlineLaunch(std::unique_ptr<OnlineLaunch>& launch);
    // Called only for a completed nonfailed live run. Moves the replay on
    // success, retaining its original owner even if the account signed out.
    bool CaptureOnlineReplay(OnlineLaunch& launch,core::ReplayTrace&& trace,std::size_t expectedKeys=0);
    OnlineScoreView ScoreSnapshot() const;
    ReplaySaveView ReplaySaveSnapshot() const;
    ReplayQueueView ReplayQueueSnapshot() const;
    bool BeginQueueAction(ReplayQueueAction action,std::string_view requestId,std::uint64_t revision);
private:
    static bool Busy(MapFetchPhase phase) noexcept;
    static std::chrono::steady_clock::time_point RefreshAt(const Session& session);
    void Run();
    bool QueueMapLocked(std::string_view id);
    bool QueueReviewLocked(online::ReviewRequest request);
    bool ContentBusyLocked() const noexcept;
    bool ContentQueuedLocked() const noexcept;
    bool CanBeginUserOperationLocked() const;
    void CancelContentLocked() noexcept;
    void ClearContentLocked();
    void ClearSessionOperationsLocked();
    void ServiceContentLocked(std::unique_lock<std::mutex>& lock,const Session& session);
    bool LaunchBusyLocked() const;
    bool LaunchCleanupNeededLocked() const;
    void ResetLaunchLocked(LaunchPhase phase);
    bool LaunchQueuedLocked() const noexcept;
    bool LaunchReadyExpiredLocked() const noexcept;
    std::chrono::steady_clock::time_point LaunchDeadlineLocked(
        std::chrono::steady_clock::time_point deadline) const noexcept;
    bool ServiceLaunchLocked(std::unique_lock<std::mutex>& lock,const Session& session);
    void ReleaseLaunchResourcesLocked(std::unique_lock<std::mutex>& lock,bool shutdown);
    struct SaveJob {
        std::string owner;
        online::AttemptReceipt attempt;
        double offset=0;
        core::ReplayTrace trace;
    };
    void SaveReplayLocked(std::unique_lock<std::mutex>& lock);
    bool SaveDueLocked() const;
    bool QueueEligibleLocked() const;
    void ServiceQueueLocked(std::unique_lock<std::mutex>& lock,const Session& session);
    bool ScoreEligibleLocked() const;
    void PollScoreLocked(std::unique_lock<std::mutex>& lock,const Session& session);
    void ClearScoreLocked();
    void ClearReplaySessionLocked();
    void Publish(SessionPhase phase, std::optional<Player> player = {},
                 SignInStatus error = SignInStatus::Success, bool unconfirmed = false,std::string suspensionReason={});
    std::unique_ptr<SessionBackend> backend_;
    const std::string originKey_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    SessionView view_;
    ManagementView management_;
    // User-requested content operations are mutually exclusive. Their
    // immutable views and cancellation flags share the session mutex.
    struct ContentState {
        MapFetchView mapFetch;
        CatalogView catalog;
        HistoryView history;
        LeaderboardView leaderboard;
        PublicProfileView profile;
        RankingView ranking;
        ReviewView review;
        std::atomic_bool reviewCancel{false};
        std::atomic_bool rankingCancel{false};
        std::atomic_bool profileCancel{false};
        std::atomic_bool leaderboardCancel{false};
        OwnerSetView ownerSet;
        std::optional<online::OwnerSet> visibilityBase;
        bool visibilityWithdraw=false;
        std::atomic_bool ownerSetCancel{false};
        PublicationView publication;
        PrivacyView privacy;
        PrivacyAction privacyAction=PrivacyAction::None;
        int privacyExpected=0;
        std::atomic_bool privacyCancel{false};
        std::filesystem::path publicationArchive;
        bool publicationRetry=false;
        std::atomic_bool publicationCancel{false};
        std::atomic_bool historyCancel{false};
        std::atomic_bool catalogCancel{false};
        std::atomic_bool mapCancel{false};
        bool mapDiscard=false;
    } content_;
    // A prepared revision and issued attempt are one single-use lease.
    // Taken leases are owned by the application, never by the account worker.
    struct LaunchState {
        LaunchView view;
        std::optional<online::InstalledTarget> installedTarget;
        std::optional<online::SpectatorSelection> spectatorSelection;
        std::atomic_bool cancel{false};
        std::unique_ptr<online::PreparedRevision> prepared;
        std::optional<online::AttemptRequest> request;
        std::unique_ptr<OnlineLaunch> ready, retired;
        const OnlineLaunch* outstanding=nullptr;
        std::chrono::steady_clock::time_point readyUntil{};
    } launch_;
    // All replay delivery state shares the account mutex and worker. The
    // pending save survives logout; queue and score views are login-scoped.
    struct ReplayState {
        bool supported=false;
        std::optional<SaveJob> saveJob;
        ReplaySaveView saveView;
        ReplayQueueView queueView;
        std::chrono::steady_clock::time_point saveAfter{},queueAfter{};
        std::string queueCursor;
        std::optional<ReplayQueueAction> queueAction;
        OnlineScoreView scoreView;
        std::optional<online::AttemptReceipt> scoreAttempt;
        std::size_t scoreKeys=0;
        std::chrono::steady_clock::time_point scoreAfter{};
    } replay_;
    bool shutdown_ = false;
    bool desired_ = false;
    bool restoring_ = false;
    bool logoutRequested_ = false;
    std::atomic_bool cancel_{false};
    std::atomic_bool stop_{false};
    std::thread worker_;
};

#ifdef _WIN32
std::unique_ptr<SessionBackend> CreateWindowsSessionBackend(Config config, std::filesystem::path dataDirectory = {});
#endif
} // namespace locus::app::account
