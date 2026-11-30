#include "app/account_session.h"
#include "core/performance.h"
#include <algorithm>
#include <iostream>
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

SessionManager::SessionManager(std::unique_ptr<SessionBackend> backend)
    : backend_(std::move(backend)) {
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
        launchCancel_.store(true);
    }
    wake_.notify_one();
    worker_.join();
}
void SessionManager::Publish(SessionPhase phase, std::optional<Player> player,
                             SignInStatus error, bool unconfirmed) {
    view_ = {phase, std::move(player), error, unconfirmed, view_.revision + 1};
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

bool SessionManager::LaunchBusyLocked() const {
    switch(launch_.phase) {
    case LaunchPhase::QueuedPrepare: case LaunchPhase::Preparing:
    case LaunchPhase::QueuedIssue: case LaunchPhase::Issuing:
    case LaunchPhase::Ready: case LaunchPhase::Retryable: case LaunchPhase::Taken:
        return true;
    default:return prepared_||ready_||outstanding_||retired_;
    }
}
bool SessionManager::LaunchCleanupNeededLocked() const {
    const bool inactive=launch_.phase==LaunchPhase::Idle||launch_.phase==LaunchPhase::Cancelled||
        launch_.phase==LaunchPhase::Failed;
    return retired_||(inactive&&(prepared_||ready_||launchRequest_));
}
void SessionManager::ResetLaunchLocked(LaunchPhase phase) {
    launchCancel_.store(true);
    launch_={phase,{},{},100,0,online::FetchStatus::Success,online::AttemptStatus::Success,launch_.revision+1};
}
bool SessionManager::BeginOnlineLaunch(std::string_view id,std::uint64_t pageRevision,int rate,core::ModFlags flags) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(!CanBeginUserOperationLocked()||replay_.saveJob||
        !online::PackagePath(id)||!core::ValidModRate(rate)||!core::ValidModFlags(flags)||core::Assisted(flags)||
        !content_.catalog.page||content_.catalog.revision!=pageRevision||content_.catalog.playerId!=view_.player->id) return false;
    const auto& rows=content_.catalog.page->items;
    if(std::none_of(rows.begin(),rows.end(),[id](const auto& row){
        return row.revisionId==id&&row.difficultyVersion==core::kChartDifficultyVersion;
    }))return false;
    launchCancel_.store(false);
    launch_={LaunchPhase::QueuedPrepare,view_.player->id,std::string(id),rate,flags,
        online::FetchStatus::Success,online::AttemptStatus::Success,launch_.revision+1};
    wake_.notify_one();
    return true;
}
bool SessionManager::RetryOnlineLaunch(std::uint64_t revision) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(shutdown_||!desired_||view_.phase!=SessionPhase::SignedIn||!view_.player||
        view_.player->id!=launch_.playerId||launch_.phase!=LaunchPhase::Retryable||
        revision!=launch_.revision||!prepared_||!launchRequest_)return false;
    launchCancel_.store(false);
    launch_.phase=LaunchPhase::QueuedIssue;
    ++launch_.revision;
    wake_.notify_one();
    return true;
}
void SessionManager::CancelOnlineLaunch() {
    std::lock_guard<std::mutex> lock(mutex_);
    switch(launch_.phase) {
    case LaunchPhase::Preparing: case LaunchPhase::Issuing:
        // Do not reuse a cancellation flag until the running call drains.
        launchCancel_.store(true);break;
    case LaunchPhase::QueuedPrepare: case LaunchPhase::QueuedIssue:
    case LaunchPhase::Retryable: case LaunchPhase::Ready:
        ResetLaunchLocked(LaunchPhase::Cancelled);break;
    default:return;
    }
    wake_.notify_one();
}
LaunchView SessionManager::LaunchSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);return launch_;
}
std::unique_ptr<OnlineLaunch> SessionManager::TakeOnlineLaunch(std::uint64_t revision) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(shutdown_||!desired_||view_.phase!=SessionPhase::SignedIn||!view_.player||
        launch_.phase!=LaunchPhase::Ready||revision!=launch_.revision||!ready_||outstanding_||
        view_.player->id!=launch_.playerId||Clock::now()>=readyUntil_)return {};
    outstanding_=ready_.get();
    replay_.saveView={ReplaySavePhase::Idle,{},{},online::OutboxStatus::Saved,replay_.saveView.revision+1};
    launch_.phase=LaunchPhase::Taken;
    ++launch_.revision;
    wake_.notify_one();
    return std::move(ready_);
}
bool SessionManager::ReturnOnlineLaunch(std::unique_ptr<OnlineLaunch>& launch) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(!launch||launch.get()!=outstanding_||retired_)return false;
    retired_=std::move(launch);outstanding_=nullptr;
    ClearScoreLocked();
    if(launch_.phase==LaunchPhase::Taken)ResetLaunchLocked(LaunchPhase::Idle);
    wake_.notify_one();
    return true;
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
        if(launch_.phase==LaunchPhase::Ready&&Clock::now()>=readyUntil_)
            ResetLaunchLocked(LaunchPhase::Cancelled);
        if(LaunchCleanupNeededLocked()) {
            auto retired=std::move(retired_);
            std::unique_ptr<online::PreparedRevision> abandoned;
            std::unique_ptr<OnlineLaunch> unused;
            if(launch_.phase==LaunchPhase::Idle||launch_.phase==LaunchPhase::Cancelled||launch_.phase==LaunchPhase::Failed) {
                abandoned=std::move(prepared_);unused=std::move(ready_);launchRequest_.reset();
            }
            lock.unlock();
            retired.reset();abandoned.reset();unused.reset();
            lock.lock();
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
                LaunchCleanupNeededLocked()||SaveDueLocked(); };
            if(replay_.saveJob)wake_.wait_until(lock,replay_.saveAfter,predicate);
            else wake_.wait(lock,predicate);
            continue;
        }

        const bool refreshing = session.has_value();
        const bool restoring = !refreshing && restoring_;
        restoring_ = false;
        if (refreshing) {
            auto wakeAt=launch_.phase==LaunchPhase::Ready?std::min(RefreshAt(*session),readyUntil_):RefreshAt(*session);
            if(replay_.saveJob)wakeAt=std::min(wakeAt,replay_.saveAfter);
            if(QueueEligibleLocked())wakeAt=std::min(wakeAt,replay_.queueAfter);
            if(ScoreEligibleLocked())wakeAt=std::min(wakeAt,replay_.scoreAfter);
            const auto runnable=[this] {
                return shutdown_ || !desired_ || LaunchCleanupNeededLocked() || SaveDueLocked() ||
                    (QueueEligibleLocked()&&Clock::now()>=replay_.queueAfter) ||
                    (ScoreEligibleLocked()&&Clock::now()>=replay_.scoreAfter) ||
                    launch_.phase==LaunchPhase::QueuedPrepare||launch_.phase==LaunchPhase::QueuedIssue||
                    ContentQueuedLocked();
            };
            // Recompute deadlines after notifications (e.g. a new disk
            // save due earlier than the previous refresh deadline).
            if(!runnable()&&Clock::now()<wakeAt)wake_.wait_until(lock,wakeAt);
            if (shutdown_ || !desired_ || LaunchCleanupNeededLocked() || SaveDueLocked() ||
                (launch_.phase==LaunchPhase::Ready&&Clock::now()>=readyUntil_)) continue;
            if(Clock::now()<RefreshAt(*session)&&launch_.phase==LaunchPhase::QueuedPrepare) {
                const auto id=launch_.revisionId, owner=launch_.playerId;
                const auto rate=launch_.ratePercent;
                const auto flags=launch_.flags;
                launch_.phase=LaunchPhase::Preparing;++launch_.revision;
                lock.unlock();
                online::PrepareResult result;
                std::optional<online::AttemptRequest> request;
                try {
                    result=backend_->PrepareMap(*session,id,launchCancel_);
                    if(result.status==online::FetchStatus::Success&&result.lease&&
                        result.lease->Identity().revisionId==id&&!launchCancel_.load()) {
                        const auto key=backend_->NewAttemptRequestId();
                        if(key)request=online::MakeAttemptRequest(result.lease->Identity(),*key,rate,flags);
                    }
                } catch(...) {result.status=online::FetchStatus::TransportFailed;}
                lock.lock();
                if(shutdown_||!desired_||launch_.phase!=LaunchPhase::Preparing||
                    launch_.playerId!=owner||launch_.revisionId!=id||launchCancel_.load()) {
                    if(!shutdown_&&desired_&&launch_.phase==LaunchPhase::Preparing)
                        ResetLaunchLocked(LaunchPhase::Cancelled);
                    lock.unlock();result.lease.reset();lock.lock();continue;
                }
                launch_.preparationStatus=result.status;
                if(result.status!=online::FetchStatus::Success||!result.lease||!request) {
                    if(result.status==online::FetchStatus::Success)
                        launch_.preparationStatus=online::FetchStatus::LocalFailure;
                    launch_.phase=result.status==online::FetchStatus::Cancelled?LaunchPhase::Cancelled:LaunchPhase::Failed;
                    ++launch_.revision;
                    lock.unlock();result.lease.reset();lock.lock();continue;
                }
                prepared_=std::move(result.lease);
                launchRequest_=std::move(request);
                launch_.phase=LaunchPhase::QueuedIssue;++launch_.revision;
                // Reenter the worker loop: refresh can now take priority
                // after a long download/extraction, before issuing a score.
                continue;
            }
            if(Clock::now()<RefreshAt(*session)&&launch_.phase==LaunchPhase::QueuedIssue) {
                const auto request=*launchRequest_;
                const auto owner=launch_.playerId;
                launch_.phase=LaunchPhase::Issuing;++launch_.revision;
                lock.unlock();
                online::AttemptResult result;
                try {result=backend_->Issue(*session,request,launchCancel_);}catch(...){}
                lock.lock();
                if(shutdown_||!desired_||launch_.phase!=LaunchPhase::Issuing||
                    launch_.playerId!=owner||launchCancel_.load()) {
                    if(!shutdown_&&desired_&&launch_.phase==LaunchPhase::Issuing)
                        ResetLaunchLocked(LaunchPhase::Cancelled);
                    continue;
                }
                // The transport parser is authoritative; defensively check
                // the backend handoff against the immutable request too.
                if(result.status==online::AttemptStatus::Success) {
                    const auto* receipt=result.receipt?&*result.receipt:nullptr;
                    if(!receipt||receipt->state!=online::AttemptState::Issued||receipt->replay||
                        !online::AttemptPath(receipt->id)||
                        receipt->judgementVersion!=core::kJudgementRulesVersion||
                        receipt->difficultyVersion!=core::kChartDifficultyVersion||
                        receipt->performanceVersion!=core::kPerformanceVersion||
                        (!core::HasMod(request.modFlags,core::PlayMod::Random)&&receipt->modSeed!=0)||
                        receipt->request.requestId!=request.requestId||receipt->request.revisionId!=request.revisionId||
                        receipt->request.gameplaySha256!=request.gameplaySha256||
                        receipt->request.audioDurationMs!=request.audioDurationMs||
                        receipt->request.ratePercent!=request.ratePercent||receipt->request.modFlags!=request.modFlags)
                        result.status=online::AttemptStatus::InvalidResponse;
                }
                launch_.attemptStatus=result.status;
                if(result.status==online::AttemptStatus::Success) {
                    ready_.reset(new OnlineLaunch(std::move(prepared_),std::move(*result.receipt),owner));
                    launchRequest_.reset();
                    readyUntil_=Clock::now()+60s;
                    launch_.phase=LaunchPhase::Ready;
                } else if(result.status==online::AttemptStatus::TransportFailed||
                    result.status==online::AttemptStatus::InvalidResponse||
                    result.status==online::AttemptStatus::Unauthorized||
                    result.status==online::AttemptStatus::RateLimited) {
                    // Explicit retry uses the exact same request and lease.
                    launch_.phase=LaunchPhase::Retryable;
                } else launch_.phase=result.status==online::AttemptStatus::Cancelled?LaunchPhase::Cancelled:LaunchPhase::Failed;
                ++launch_.revision;
                continue;
            }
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
            try { remembered = backend_->Remember(*result.session); } catch (...) {}
            lock.lock();
            Discard(session);
            session = std::move(result.session);
            if (shutdown_) break;
            if (!desired_) continue;
            if (remembered) {
                Publish(SessionPhase::SignedIn, session->player);
                if(!refreshing){replay_.queueAfter=Clock::now();replay_.queueCursor.clear();}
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
            forgotten ? error : SignInStatus::CredentialStorageFailed, !confirmed);
    }
    // Shutdown during another blocking call may have bypassed the loop.
    if(replay_.saveJob&&!finalSaveAttempted)SaveReplayLocked(lock);
    const bool pendingLogout = logoutRequested_;
    auto abandoned=std::move(prepared_);
    auto unused=std::move(ready_);
    auto retired=std::move(retired_);
    lock.unlock();
    abandoned.reset();unused.reset();retired.reset();
    // Explicit logout followed immediately by application exit still
    // deletes the saved token. Do not block shutdown on remote revocation.
    if (pendingLogout) (void)forget();
    Discard(session);
    backend_->Close();
}
} // namespace locus::app::account
