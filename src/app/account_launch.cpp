#include "app/account_session.h"
#include "core/performance.h"
#include <algorithm>
#include <utility>

namespace locus::app::account {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
}

bool SessionManager::LaunchBusyLocked() const {
    switch(launch_.view.phase) {
    case LaunchPhase::QueuedPrepare: case LaunchPhase::Preparing:
    case LaunchPhase::QueuedIssue: case LaunchPhase::Issuing:
    case LaunchPhase::Ready: case LaunchPhase::Retryable: case LaunchPhase::Taken:
        return true;
    default:return launch_.prepared||launch_.ready||launch_.outstanding||launch_.retired;
    }
}
bool SessionManager::LaunchCleanupNeededLocked() const {
    const bool inactive=launch_.view.phase==LaunchPhase::Idle||launch_.view.phase==LaunchPhase::Cancelled||
        launch_.view.phase==LaunchPhase::Failed;
    return launch_.retired||(inactive&&(launch_.prepared||launch_.ready||launch_.request));
}
void SessionManager::ResetLaunchLocked(LaunchPhase phase) {
    launch_.cancel.store(true);
    launch_.installedTarget.reset();launch_.spectatorSelection.reset();
    launch_.view={phase,{},{},100,0,online::FetchStatus::Success,online::AttemptStatus::Success,launch_.view.revision+1};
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
    launch_.installedTarget.reset();launch_.spectatorSelection.reset();
    launch_.cancel.store(false);
    launch_.view={LaunchPhase::QueuedPrepare,view_.player->id,std::string(id),rate,flags,
        online::FetchStatus::Success,online::AttemptStatus::Success,launch_.view.revision+1};
    wake_.notify_one();
    return true;
}
bool SessionManager::BeginPublicReplay(std::string_view attemptId,std::uint64_t sourceRevision,bool fromProfile){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!CanBeginUserOperationLocked()||!online::PublicScorePath(attemptId))return false;
    online::SpectatorSelection selection;
    selection.attemptId=std::string(attemptId);
    if(fromProfile){
        const auto& p=content_.profile;
        if(p.revision!=sourceRevision||p.playerId!=view_.player->id||!p.profile||
            p.phase!=MapFetchPhase::Succeeded||p.targetId!=p.profile->id)return false;
        const auto found=std::find_if(p.profile->items.begin(),p.profile->items.end(),
            [&](const auto& score){return score.attemptId==attemptId;});
        if(found==p.profile->items.end())return false;
        selection.playerId=p.targetId;selection.revisionId=found->revisionId;
    }else{
        const auto& b=content_.leaderboard;
        if(b.revision!=sourceRevision||b.playerId!=view_.player->id||!b.page||
            b.phase!=MapFetchPhase::Succeeded||b.revisionId!=b.page->revisionId)return false;
        const auto found=std::find_if(b.page->items.begin(),b.page->items.end(),
            [&](const auto& score){return score.attemptId==attemptId;});
        if(found==b.page->items.end())return false;
        selection.playerId=found->playerId;
    }
    if(!online::PackagePath(selection.playerId)||
        (!selection.revisionId.empty()&&!online::PackagePath(selection.revisionId)))return false;
    launch_.installedTarget.reset();
    launch_.view={LaunchPhase::QueuedPrepare,view_.player->id,selection.revisionId,100,0,
        online::FetchStatus::Success,online::AttemptStatus::Success,launch_.view.revision+1,true};
    launch_.spectatorSelection=std::move(selection);
    launch_.cancel.store(false);wake_.notify_one();return true;
}
bool SessionManager::RetryOnlineLaunch(std::uint64_t revision) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(shutdown_||!desired_||view_.phase!=SessionPhase::SignedIn||!view_.player||
        view_.player->id!=launch_.view.playerId||launch_.view.phase!=LaunchPhase::Retryable||
        revision!=launch_.view.revision||!launch_.prepared||!launch_.request)return false;
    launch_.cancel.store(false);
    launch_.view.phase=LaunchPhase::QueuedIssue;
    ++launch_.view.revision;
    wake_.notify_one();
    return true;
}
void SessionManager::CancelOnlineLaunch() {
    std::lock_guard<std::mutex> lock(mutex_);
    switch(launch_.view.phase) {
    case LaunchPhase::Preparing: case LaunchPhase::Issuing:
        // Do not reuse a cancellation flag until the running call drains.
        launch_.cancel.store(true);break;
    case LaunchPhase::QueuedPrepare: case LaunchPhase::QueuedIssue:
    case LaunchPhase::Retryable: case LaunchPhase::Ready:
        ResetLaunchLocked(LaunchPhase::Cancelled);break;
    default:return;
    }
    wake_.notify_one();
}
LaunchView SessionManager::LaunchSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);return launch_.view;
}
std::unique_ptr<OnlineLaunch> SessionManager::TakeOnlineLaunch(std::uint64_t revision) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(shutdown_||!desired_||view_.phase!=SessionPhase::SignedIn||!view_.player||
        launch_.view.phase!=LaunchPhase::Ready||revision!=launch_.view.revision||!launch_.ready||launch_.outstanding||
        view_.player->id!=launch_.view.playerId||Clock::now()>=launch_.readyUntil)return {};
    launch_.outstanding=launch_.ready.get();
    if(!launch_.ready->IsSpectator())
        replay_.saveView={ReplaySavePhase::Idle,{},{},online::OutboxStatus::Saved,replay_.saveView.revision+1};
    launch_.view.phase=LaunchPhase::Taken;
    ++launch_.view.revision;
    wake_.notify_one();
    return std::move(launch_.ready);
}
bool SessionManager::ReturnOnlineLaunch(std::unique_ptr<OnlineLaunch>& launch) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(!launch||launch.get()!=launch_.outstanding||launch_.retired)return false;
    launch_.retired=std::move(launch);launch_.outstanding=nullptr;
    if(!launch_.retired->IsSpectator())ClearScoreLocked();
    if(launch_.view.phase==LaunchPhase::Taken)ResetLaunchLocked(LaunchPhase::Idle);
    wake_.notify_one();
    return true;
}

bool SessionManager::LaunchQueuedLocked() const noexcept {
    return launch_.view.phase==LaunchPhase::QueuedPrepare || launch_.view.phase==LaunchPhase::QueuedIssue;
}
bool SessionManager::LaunchReadyExpiredLocked() const noexcept {
    return launch_.view.phase==LaunchPhase::Ready && Clock::now()>=launch_.readyUntil;
}
Clock::time_point SessionManager::LaunchDeadlineLocked(Clock::time_point deadline) const noexcept {
    return launch_.view.phase==LaunchPhase::Ready ? std::min(deadline,launch_.readyUntil) : deadline;
}
void SessionManager::ReleaseLaunchResourcesLocked(std::unique_lock<std::mutex>& lock,bool shutdown) {
    auto retired=std::move(launch_.retired);
    std::unique_ptr<online::PreparedRevision> abandoned;
    std::unique_ptr<OnlineLaunch> unused;
    if (shutdown || launch_.view.phase==LaunchPhase::Idle || launch_.view.phase==LaunchPhase::Cancelled ||
        launch_.view.phase==LaunchPhase::Failed) {
        abandoned=std::move(launch_.prepared);
        unused=std::move(launch_.ready);
        launch_.request.reset();
    }
    const bool releaseIntent=!launch_.outstanding&&!replay_.saveJob&&
        (shutdown||launch_.view.phase==LaunchPhase::Idle||launch_.view.phase==LaunchPhase::Cancelled||
         launch_.view.phase==LaunchPhase::Failed);
    if(releaseIntent)replay_.queueAfter=Clock::now();
    // Prepared map cleanup may touch the disk. Never destroy its lease
    // under the account mutex, including during normal process shutdown.
    lock.unlock();
    retired.reset();abandoned.reset();unused.reset();
    if(releaseIntent)backend_->ReleaseAttemptIntent();
    lock.lock();
}

// Service at most one stage, then return to the scheduler so refresh,
// logout, save and cleanup retain priority between prepare and issue.
bool SessionManager::ServiceLaunchLocked(std::unique_lock<std::mutex>& lock,const Session& session) {
    if (Clock::now()>=RefreshAt(session)) return false;
    if(launch_.view.phase==LaunchPhase::QueuedPrepare&&launch_.spectatorSelection){
        const auto selection=*launch_.spectatorSelection;
        const auto owner=launch_.view.playerId;
        launch_.view.phase=LaunchPhase::Preparing;++launch_.view.revision;
        lock.unlock();
        online::SpectatorPrepareResult result;
        std::unique_ptr<OnlineLaunch> candidate;
        try{
            result=backend_->PreparePublicReplay(session,selection,launch_.cancel);
            if(result.status==online::FetchStatus::Success){
                const auto* p=result.prepared.get();
                if(!p||!p->map||p->detail.attemptId!=selection.attemptId||p->detail.playerId!=selection.playerId||
                    (!selection.revisionId.empty()&&p->detail.revisionId!=selection.revisionId)||
                    p->map->Identity().revisionId!=p->detail.revisionId||p->trace.events.empty())
                    result.status=online::FetchStatus::InvalidDescriptor;
                else candidate.reset(new OnlineLaunch(std::move(result.prepared),owner));
            }
        }catch(...){result.status=online::FetchStatus::LocalFailure;}
        lock.lock();
        if(shutdown_||!desired_||launch_.view.phase!=LaunchPhase::Preparing||
            launch_.view.playerId!=owner||launch_.cancel.load()){
            if(!shutdown_&&desired_&&launch_.view.phase==LaunchPhase::Preparing)
                ResetLaunchLocked(LaunchPhase::Cancelled);
            lock.unlock();candidate.reset();result.prepared.reset();lock.lock();return true;
        }
        launch_.spectatorSelection.reset();
        launch_.view.preparationStatus=result.status;
        if(result.status==online::FetchStatus::Success&&candidate){
            launch_.view.revisionId=candidate->Map().Identity().revisionId;
            launch_.view.ratePercent=candidate->Mods().RatePercent();
            launch_.view.flags=candidate->Mods().flags;
            launch_.ready=std::move(candidate);launch_.readyUntil=Clock::now()+60s;
            launch_.view.phase=LaunchPhase::Ready;
        }else launch_.view.phase=result.status==online::FetchStatus::Cancelled?LaunchPhase::Cancelled:LaunchPhase::Failed;
        ++launch_.view.revision;
        lock.unlock();candidate.reset();result.prepared.reset();lock.lock();return true;
    }
    if (launch_.view.phase==LaunchPhase::QueuedPrepare) {
        const auto id=launch_.view.revisionId, owner=launch_.view.playerId;
        const auto rate=launch_.view.ratePercent;
        const auto flags=launch_.view.flags;
        const auto installed=launch_.installedTarget;
        launch_.view.phase=LaunchPhase::Preparing;++launch_.view.revision;
        lock.unlock();
        online::PrepareResult result;
        std::optional<online::AttemptRequest> request;
        try {
            result=backend_->PrepareMap(session,id,launch_.cancel);
            if(installed&&result.lease&&!online::MatchesInstalledRevision(result.lease->Identity(),*installed))
                result.status=online::FetchStatus::IntegrityFailed;
            if(result.status==online::FetchStatus::Success&&result.lease&&
                result.lease->Identity().revisionId==id&&!launch_.cancel.load()) {
                const auto key=backend_->NewAttemptRequestId();
                if(key)request=online::MakeAttemptRequest(result.lease->Identity(),*key,rate,flags);
            }
        } catch(...) {result.status=online::FetchStatus::TransportFailed;}
        lock.lock();
        if(shutdown_||!desired_||launch_.view.phase!=LaunchPhase::Preparing||
            launch_.view.playerId!=owner||launch_.view.revisionId!=id||launch_.cancel.load()) {
            if(!shutdown_&&desired_&&launch_.view.phase==LaunchPhase::Preparing)
                ResetLaunchLocked(LaunchPhase::Cancelled);
            lock.unlock();result.lease.reset();lock.lock();return true;
        }
        launch_.view.preparationStatus=result.status;
        if(result.status!=online::FetchStatus::Success||!result.lease||!request) {
            if(result.status==online::FetchStatus::Success)
                launch_.view.preparationStatus=online::FetchStatus::LocalFailure;
            launch_.view.phase=result.status==online::FetchStatus::Cancelled?LaunchPhase::Cancelled:LaunchPhase::Failed;
            ++launch_.view.revision;
            lock.unlock();result.lease.reset();lock.lock();return true;
        }
        launch_.prepared=std::move(result.lease);
        launch_.request=std::move(request);
        launch_.view.phase=LaunchPhase::QueuedIssue;++launch_.view.revision;
        // Reenter the worker loop: refresh can now take priority
        // after a long download/extraction, before issuing a score.
        return true;
    }
    if (launch_.view.phase==LaunchPhase::QueuedIssue) {
        const auto request=*launch_.request;
        const auto owner=launch_.view.playerId;
        launch_.view.phase=LaunchPhase::Issuing;++launch_.view.revision;
        lock.unlock();
        online::AttemptResult result;
        try {result=backend_->Issue(session,request,launch_.cancel);}catch(...){}
        lock.lock();
        if(shutdown_||!desired_||launch_.view.phase!=LaunchPhase::Issuing||
            launch_.view.playerId!=owner||launch_.cancel.load()) {
            if(!shutdown_&&desired_&&launch_.view.phase==LaunchPhase::Issuing)
                ResetLaunchLocked(LaunchPhase::Cancelled);
            return true;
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
        launch_.view.attemptStatus=result.status;
        if(result.status==online::AttemptStatus::Success) {
            launch_.ready.reset(new OnlineLaunch(std::move(launch_.prepared),std::move(*result.receipt),owner));
            launch_.request.reset();
            launch_.readyUntil=Clock::now()+60s;
            launch_.view.phase=LaunchPhase::Ready;
        } else if(result.status==online::AttemptStatus::TransportFailed||
            result.status==online::AttemptStatus::InvalidResponse||
            result.status==online::AttemptStatus::Unauthorized||
            result.status==online::AttemptStatus::RateLimited||
            result.status==online::AttemptStatus::LocalFailure) {
            // Explicit retry uses the exact same request and lease.
            launch_.view.phase=LaunchPhase::Retryable;
        } else launch_.view.phase=result.status==online::AttemptStatus::Cancelled?LaunchPhase::Cancelled:LaunchPhase::Failed;
        ++launch_.view.revision;
        return true;
    }
    return false;
}

} // namespace locus::app::account
