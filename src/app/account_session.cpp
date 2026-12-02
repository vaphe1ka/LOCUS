#include "app/account_session.h"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace locus::app::account {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

// Best-effort clearing of the worker's owned token buffers. This does not
// claim to erase every transient allocator/transport copy of a credential.
void Clear(std::string& value) noexcept {
    volatile char* bytes = value.data();
    for (std::size_t i = 0; i < value.size(); ++i) bytes[i] = 0;
    value.clear();
}
void Discard(std::optional<Session>& session) noexcept {
    if (session) {
        Clear(session->tokens.access);
        Clear(session->tokens.refresh);
        session.reset();
    }
}
bool Usable(const Session& session) {
    return !session.player.id.empty() && !session.player.displayName.empty() &&
        net::ValidBearer(session.tokens.access) && net::ValidBearer(session.tokens.refresh) &&
        session.tokens.expiresIn >= 30 && session.tokens.expiresIn <= 600 &&
        session.expiresAt > Clock::now() + 5s;
}
}

Clock::time_point SessionManager::RefreshAt(const Session& session) {
    return session.expiresAt - std::min(30s, std::chrono::seconds(session.tokens.expiresIn / 2));
}

SessionManager::SessionManager(std::unique_ptr<SessionBackend> backend,std::string originKey)
    : backend_(std::move(backend)),originKey_(std::move(originKey)) {
    if (!backend_) throw std::invalid_argument("Account session backend required");
    replay_.supported=backend_->SupportsReplayOutbox();
    worker_ = std::thread([this] { Run(); });
}
SessionManager::~SessionManager() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        shutdown_ = true;
        desired_ = false;
        cancel_.store(true, std::memory_order_relaxed);
        stop_.store(true, std::memory_order_relaxed);
        CancelContentLocked();
        launch_.cancel.store(true);
    }
    wake_.notify_one();
    worker_.join();
}
void SessionManager::Publish(SessionPhase phase, std::optional<Player> player,
                             SignInStatus error, bool unconfirmed,std::string suspensionReason) {
    view_ = {phase, std::move(player), error, unconfirmed, view_.revision + 1,std::move(suspensionReason)};
}
bool SessionManager::BeginAccountManagement() {
    std::lock_guard<std::mutex> lock(mutex_);
    using P=SessionPhase;using M=ManagementPhase;
    if(shutdown_||management_.phase==M::Queued||management_.phase==M::Running||
        (view_.phase!=P::SignedOut&&view_.phase!=P::Failed&&view_.phase!=P::SignedIn))
        return false;
    management_.phase=M::Queued;++management_.revision;
    wake_.notify_one();
    return true;
}
ManagementView SessionManager::ManagementSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return management_;
}
bool SessionManager::BeginSignIn() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (shutdown_ || (view_.phase != SessionPhase::SignedOut && view_.phase != SessionPhase::Failed))
        return false;
    cancel_.store(false, std::memory_order_relaxed);
    desired_ = true;
    logoutRequested_ = false;
    restoring_ = false;
    Publish(SessionPhase::SigningIn);
    wake_.notify_one();
    return true;
}
bool SessionManager::BeginRestore() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (shutdown_ || view_.phase != SessionPhase::SignedOut) return false;
    cancel_.store(false, std::memory_order_relaxed);
    desired_ = true;
    logoutRequested_ = false;
    restoring_ = true;
    Publish(SessionPhase::Restoring);
    wake_.notify_one();
    return true;
}
void SessionManager::SignOut() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (view_.phase == SessionPhase::SignedOut || view_.phase == SessionPhase::SigningOut) return;
    // A failed local credential deletion must be retried by the worker.
    logoutRequested_ = true;
    desired_ = false;
    cancel_.store(true, std::memory_order_relaxed);
    ClearSessionOperationsLocked();
    // Clear the public identity now, even if a blocking transport call has
    // not yet returned. No new login until the old operation is drained.
    Publish(SessionPhase::SigningOut);
    wake_.notify_one();
}
SessionView SessionManager::Snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return view_;
}

void SessionManager::ClearSessionOperationsLocked() {
    ClearContentLocked();
    ResetLaunchLocked(LaunchPhase::Idle);
    ClearReplaySessionLocked();
}

void SessionManager::Run() {
    std::optional<Session> session;
    std::unique_lock<std::mutex> lock(mutex_);
    auto forget = [&]() {
        try { return backend_->Forget(); }
        catch (...) { return false; }
    };
    auto revoke = [&](const Session& value) {
        try { return backend_->Revoke(value, stop_); }
        catch (...) { return false; }
    };
    bool finalSaveAttempted=false;
    while (!shutdown_||replay_.saveJob) {
        if(replay_.saveJob&&(shutdown_||SaveDueLocked())){
            const bool finalAttempt=shutdown_;
            SaveReplayLocked(lock);
            if(shutdown_){finalSaveAttempted=finalAttempt;break;} // one final local attempt, never network
            continue;
        }
        if(shutdown_)break;
        if(management_.phase==ManagementPhase::Queued){
            management_.phase=ManagementPhase::Running;++management_.revision;
            lock.unlock();
            bool opened=false;
            try{opened=backend_->OpenAccountManagement();}catch(...){}
            lock.lock();
            if(!shutdown_){
                management_.phase=opened?ManagementPhase::Opened:ManagementPhase::Failed;
                ++management_.revision;
            }
            continue;
        }
        if (LaunchReadyExpiredLocked()) ResetLaunchLocked(LaunchPhase::Cancelled);
        if (LaunchCleanupNeededLocked()) {
            ReleaseLaunchResourcesLocked(lock,false);
            continue;
        }
        if (!desired_) {
            if (view_.phase == SessionPhase::SigningOut) {
                lock.unlock();
                const bool forgotten = forget();
                const bool confirmed = !session || revoke(*session);
                Discard(session);
                if (forgotten) backend_->Close();
                lock.lock();
                if (forgotten) logoutRequested_ = false;
                if (!shutdown_) Publish(forgotten ? SessionPhase::SignedOut : SessionPhase::Failed, {},
                    forgotten ? SignInStatus::Success : SignInStatus::CredentialStorageFailed, !confirmed);
                continue;
            }
            const auto predicate=[this] { return shutdown_ || desired_ || view_.phase == SessionPhase::SigningOut ||
                LaunchCleanupNeededLocked()||SaveDueLocked()||management_.phase==ManagementPhase::Queued; };
            if(replay_.saveJob)wake_.wait_until(lock,replay_.saveAfter,predicate);
            else wake_.wait(lock,predicate);
            continue;
        }

        const bool refreshing = session.has_value();
        const bool restoring = !refreshing && restoring_;
        restoring_ = false;
        if (refreshing) {
            auto wakeAt=LaunchDeadlineLocked(RefreshAt(*session));
            if(replay_.saveJob)wakeAt=std::min(wakeAt,replay_.saveAfter);
            if(QueueEligibleLocked())wakeAt=std::min(wakeAt,replay_.queueAfter);
            if(ScoreEligibleLocked())wakeAt=std::min(wakeAt,replay_.scoreAfter);
            const auto runnable=[this] {
                return shutdown_ || !desired_ || LaunchCleanupNeededLocked() || SaveDueLocked() ||
                    (QueueEligibleLocked()&&Clock::now()>=replay_.queueAfter) ||
                    (ScoreEligibleLocked()&&Clock::now()>=replay_.scoreAfter) ||
                    LaunchQueuedLocked()||
                    ContentQueuedLocked()||management_.phase==ManagementPhase::Queued;
            };
            // Recompute deadlines after notifications (e.g. a new disk
            // save due earlier than the previous refresh deadline).
            if(!runnable()&&Clock::now()<wakeAt)wake_.wait_until(lock,wakeAt);
            if (shutdown_ || !desired_ || LaunchCleanupNeededLocked() || SaveDueLocked() ||
                LaunchReadyExpiredLocked()||management_.phase==ManagementPhase::Queued) continue;
            if (ServiceLaunchLocked(lock,*session)) continue;
            if(Clock::now()<RefreshAt(*session)&&ScoreEligibleLocked()&&Clock::now()>=replay_.scoreAfter){
                PollScoreLocked(lock,*session);continue;
            }
            if(Clock::now()<RefreshAt(*session)&&QueueEligibleLocked()&&Clock::now()>=replay_.queueAfter){
                ServiceQueueLocked(lock,*session);continue;
            }
            // Refresh first when due, even with queued content work.
            // A wake for cleanup/ready expiry is not a refresh deadline.
            if (Clock::now()<RefreshAt(*session)) {
                ServiceContentLocked(lock,*session);
                continue;
            }
            Publish(SessionPhase::Refreshing, session->player);
        }
        lock.unlock();
        SignInResult result;
        try {
            result = refreshing ? backend_->Refresh(*session, cancel_) :
                restoring ? backend_->Restore(cancel_) : backend_->SignIn(cancel_);
        } catch (...) {
            result.status = SignInStatus::TransportFailed;
        }
        lock.lock();
        if (shutdown_) {
            Discard(result.session);
            break;
        }
        if (!desired_) {
            // Sign-out won the race. Keep any newly rotated credential
            // exclusively for revocation; never publish its identity.
            if (result.session) {
                Discard(session);
                session = std::move(result.session);
            }
            continue;
        }
        if (restoring && result.status == SignInStatus::NoSavedSession && !result.session) {
            desired_ = false;
            lock.unlock();
            backend_->Close();
            lock.lock();
            if (!shutdown_ && view_.phase != SessionPhase::SigningOut)
                Publish(SessionPhase::SignedOut);
            continue;
        }
        const bool wrongOwner = refreshing && result.session &&
            session->player.id != result.session->player.id;
        const bool reusedRefresh = refreshing && result.session &&
            session->tokens.refresh == result.session->tokens.refresh;
        if (result.status == SignInStatus::Success && result.session && !wrongOwner &&
            !reusedRefresh && Usable(*result.session)) {
            // Persist only an accepted identity. Never hold the UI mutex
            // across credential-store operations. Sign-out can still win.
            lock.unlock();
            bool remembered = false;
            online::DownloadQueueSnapshot downloads;
            try { remembered = backend_->Remember(*result.session); } catch (...) {}
            if(remembered&&!refreshing){
                try {downloads=backend_->LoadMapDownload(*result.session);}
                catch(...){downloads.readable=false;}
            }
            lock.lock();
            Discard(session);
            session = std::move(result.session);
            if (shutdown_) break;
            if (!desired_) continue;
            if (remembered) {
                Publish(SessionPhase::SignedIn, session->player);
                if(!refreshing){
                    replay_.queueAfter=Clock::now();replay_.queueCursor.clear();
                    auto& map=content_.mapFetch;
                    if(downloads.pending){
                        const auto& r=downloads.pending->revision;
                        map={MapFetchPhase::Cancelled,r.revisionId,session->player.id,online::FetchStatus::Cancelled,
                            map.revision+1,{online::TransferPhase::Resolving,0,r.archive.bytes},true,false};
                    }else if(!downloads.readable){
                        map={MapFetchPhase::Failed,{},session->player.id,online::FetchStatus::LocalFailure,
                            map.revision+1,{},false,true};
                    }
                }
                continue;
            }
            result.session.reset();
            result.status = SignInStatus::CredentialStorageFailed;
        }
        const auto error = wrongOwner ? SignInStatus::PlayerRejected :
            result.status == SignInStatus::Success ? SignInStatus::ExchangeFailed : result.status;
        // A refresh request can have consumed the old token even if its
        // response was lost. Do not retry it, and do not retain old access.
        if (result.session) {
            Discard(session);
            session = std::move(result.session);
        }
        desired_ = false;
        ClearSessionOperationsLocked();
        Publish(SessionPhase::SigningOut, {}, error);
        lock.unlock();
        const bool forgotten = forget();
        const bool confirmed = !session || revoke(*session);
        Discard(session);
        if (forgotten) backend_->Close();
        lock.lock();
        if (!shutdown_) Publish(SessionPhase::Failed, {},
            forgotten ? error : SignInStatus::CredentialStorageFailed, !confirmed,
            forgotten&&error==SignInStatus::Suspended?std::move(result.suspensionReason):std::string{});
    }
    // Shutdown during another blocking call may have bypassed the loop.
    if(replay_.saveJob&&!finalSaveAttempted)SaveReplayLocked(lock);
    const bool pendingLogout = logoutRequested_;
    ReleaseLaunchResourcesLocked(lock,true);
    lock.unlock();
    // Explicit logout followed immediately by application exit still
    // deletes the saved token. Do not block shutdown on remote revocation.
    if (pendingLogout) (void)forget();
    Discard(session);
    backend_->Close();
}
} // namespace locus::app::account
