#include "app/account_session.h"
#include <algorithm>
#include <iostream>
#include <utility>

namespace locus::app::account {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
}

// Replay persistence, submission queue and live score polling are one
// delivery lifecycle. SessionManager retains credential and worker ownership.
void SessionManager::ClearReplaySessionLocked() {
    const auto queueRevision=replay_.queueView.revision+1;
    replay_.queueView={};replay_.queueView.revision=queueRevision;replay_.queueAction.reset();replay_.queueCursor.clear();replay_.queueAfter={};
    ClearScoreLocked();
}

bool SessionManager::CaptureOnlineReplay(OnlineLaunch& launch,core::ReplayTrace&& trace,std::size_t expectedKeys) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(launch.IsSpectator())return false;
    const auto& a=launch.Attempt();
    const double offset=launch.Map().Chart().offsetSeconds;
    if(shutdown_||!replay_.supported||launch_.outstanding!=&launch||launch.completionCaptured_||replay_.saveJob||
        trace.events.empty()||trace.events.size()>core::kMaxReplayEvents||
        trace.judgementVersion!=a.judgementVersion||trace.ratePercent!=a.request.ratePercent||
        trace.modFlags!=a.request.modFlags||trace.modSeed!=a.modSeed||trace.offsetSeconds!=offset)return false;
    // Copy only small identity fields, then move the potentially large trace.
    replay_.saveJob.emplace(SaveJob{launch.PlayerId(),a,offset,std::move(trace)});
    launch.completionCaptured_=true;
    if(expectedKeys>0&&expectedKeys<=2000000&&view_.player&&view_.player->id==launch.PlayerId()){
        replay_.scoreAttempt=a;replay_.scoreKeys=expectedKeys;
        replay_.scoreView={launch.PlayerId(),a.request.requestId,false,false,online::ScoreStatus::Waiting,{},replay_.scoreView.revision+1};
    }
    replay_.saveView={ReplaySavePhase::Queued,launch.PlayerId(),a.request.requestId,
        online::OutboxStatus::Saved,replay_.saveView.revision+1};
    replay_.saveAfter=Clock::now();
    wake_.notify_one();
    return true;
}
OnlineDeliveryView SessionManager::DeliverySnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return {replay_.saveView,replay_.queueView,replay_.scoreView};
}
ReplaySaveView SessionManager::ReplaySaveSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);return replay_.saveView;
}
ReplayQueueView SessionManager::ReplayQueueSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);return replay_.queueView;
}
bool SessionManager::SaveDueLocked() const {
    return replay_.saveJob&&Clock::now()>=replay_.saveAfter;
}
void SessionManager::SaveReplayLocked(std::unique_lock<std::mutex>& lock) {
    // Only this worker can remove the job; the main thread cannot replace it
    // while the mutex is released. Shutdown drains local persistence too.
    const auto& job=*replay_.saveJob;
    replay_.saveView.phase=ReplaySavePhase::Saving;++replay_.saveView.revision;
    lock.unlock();
    std::string error;
    auto status=online::OutboxStatus::LocalFailure;
    try {status=backend_->SaveReplay(job.owner,job.attempt,job.offset,job.trace,error);}catch(...){}
    lock.lock();
    replay_.saveView.status=status;
    ++replay_.saveView.revision;
    if(status==online::OutboxStatus::Saved||status==online::OutboxStatus::AlreadySaved){
        if(view_.player&&view_.player->id==job.owner)replay_.queueAfter=Clock::now();
        replay_.saveView.phase=ReplaySavePhase::Saved;
        // Deallocate the trace without holding the UI mutex.
        auto done=std::move(replay_.saveJob);replay_.saveJob.reset();
        lock.unlock();done.reset();lock.lock();
    }else{
        replay_.saveView.phase=ReplaySavePhase::Failed;
        // Retain the only copy in memory. New launches are blocked until
        // persistence succeeds. Retry transient disk failures slowly.
        replay_.saveAfter=Clock::now()+5s;
        if(shutdown_)std::cerr<<"ONLINE_REPLAY_NOT_SAVED "<<error<<'\n';
    }
}
bool SessionManager::BeginQueueAction(ReplayQueueAction action,std::string_view id,std::uint64_t revision){
    std::lock_guard<std::mutex> lock(mutex_);
    if(shutdown_||!desired_||view_.phase!=SessionPhase::SignedIn||!view_.player||
        !QueueEligibleLocked()||launch_.outstanding||replay_.queueAction||replay_.queueView.scanning||replay_.queueView.submitting||
        replay_.queueView.playerId!=view_.player->id||replay_.queueView.revision!=revision)return false;
    if(action!=ReplayQueueAction::Refresh){
        if(!replay_.queueView.available||!online::AttemptPath(id)||!replay_.queueView.entries||
            std::none_of(replay_.queueView.entries->begin(),replay_.queueView.entries->end(),
                [id](const auto& row){return row.requestId==id;}))return false;
    }else if(!id.empty())return false;
    replay_.queueAction=action;replay_.queueView.commandId=std::string(id);
    replay_.queueView.commandStatus=QueueCommandStatus::Queued;
    ++replay_.queueView.revision;replay_.queueAfter=Clock::now();wake_.notify_one();
    return true;
}
bool SessionManager::QueueEligibleLocked() const {
    // Do not compete with preparing or actively playing a map. A taken
    // lease may submit after its completion is durably saved.
    return replay_.supported&&(!launch_.outstanding||replay_.saveView.phase==ReplaySavePhase::Saved||replay_.saveView.phase==ReplaySavePhase::Failed)&&
        !ContentBusyLocked()&&
        (launch_.view.phase==LaunchPhase::Idle||launch_.view.phase==LaunchPhase::Failed||
         launch_.view.phase==LaunchPhase::Cancelled||launch_.view.phase==LaunchPhase::Taken);
}
void SessionManager::ServiceQueueLocked(std::unique_lock<std::mutex>& lock,const Session& session) {
    const auto owner=session.player.id;
    if(replay_.queueView.playerId!=owner){
        const auto revision=replay_.queueView.revision+1;
        replay_.queueView={};replay_.queueView.revision=revision;replay_.queueView.playerId=owner;replay_.queueCursor.clear();
    }
    const auto manual=replay_.queueAction;
    const auto manualId=replay_.queueView.commandId;
    if(manual)replay_.queueView.commandStatus=QueueCommandStatus::Running;
    const bool recover=!launch_.outstanding&&!replay_.saveJob;
    auto recovery=replay_.queueView.attemptRecovery;
    replay_.queueView.scanning=true;++replay_.queueView.revision;
    lock.unlock();
    if(recover){
        try{recovery=backend_->RecoverAttempt(session,cancel_);}
        catch(...){recovery=online::AttemptRecoveryStatus::LocalFailure;}
    }
    online::OutboxIndex index;
    std::string error;
    bool listed=false;
    try{listed=backend_->PendingReplays(session,index,error);}catch(...){}
    lock.lock();
    if(shutdown_||!desired_||!view_.player||view_.player->id!=owner)return;
    replay_.queueView.scanning=false;replay_.queueView.available=listed;
    replay_.queueView.attemptRecovery=recovery;++replay_.queueView.revision;
    replay_.queueView.pending=listed?index.requestIds.size():0;
    auto rows=std::make_shared<std::vector<ReplayQueueEntry>>();
    if(listed){
        for(const auto& id:index.requestIds){
            ReplayQueueEntry row{id,{},{}};
            if(replay_.queueView.entries)for(const auto& previous:*replay_.queueView.entries)
                if(previous.requestId==id){row=previous;break;}
            rows->push_back(std::move(row));
        }
    }
    replay_.queueView.entries=rows;
    const auto completeManual=[&](bool ok){
        if(manual){replay_.queueAction.reset();replay_.queueView.commandStatus=ok?QueueCommandStatus::Done:QueueCommandStatus::Failed;++replay_.queueView.revision;}
    };
    if(!listed){completeManual(false);replay_.queueView.status=online::SubmissionStatus::LocalFailure;replay_.queueAfter=Clock::now()+30s;return;}
    if(manual&&*manual==ReplayQueueAction::Refresh){completeManual(true);replay_.queueAfter=Clock::now()+1s;return;}
    if(index.requestIds.empty()){
        completeManual(false);replay_.queueAfter=Clock::now()+30s;return;
    }
    // User content commands may have arrived during enumeration.
    if(!QueueEligibleLocked()||Clock::now()>=RefreshAt(session))return;
    // Round robin over bounded disk index. Terminal/corrupt records cannot
    // starve later valid records; no unbounded in-memory retry queue.
    std::string id;
    if(manual){
        if(!std::binary_search(index.requestIds.begin(),index.requestIds.end(),manualId)){
            completeManual(false);replay_.queueAfter=Clock::now()+1s;return;
        }
        id=manualId;
    }else{
        auto it=std::upper_bound(index.requestIds.begin(),index.requestIds.end(),replay_.queueCursor);
        const auto start=static_cast<std::size_t>(it-index.requestIds.begin());
        for(std::size_t n=0;n<rows->size();++n){
            const auto& row=(*rows)[(start+n)%rows->size()];
            // Do not hammer terminal or conflicting attempts. Explicit
            // retry can reconcile again; a new login starts a fresh scan.
            if(row.status==online::SubmissionStatus::Terminal||row.status==online::SubmissionStatus::Conflict)continue;
            id=row.requestId;break;
        }
        if(id.empty()){replay_.queueAfter=Clock::now()+30s;return;}
    }
    replay_.queueCursor=id;
    if(manual&&*manual==ReplayQueueAction::Discard){
        replay_.queueView.submitting=true;++replay_.queueView.revision;
        lock.unlock();
        bool removed=false;
        try{removed=backend_->DiscardReplay(session,id,error);}catch(...){}
        lock.lock();
        if(shutdown_||!desired_||!view_.player||view_.player->id!=owner)return;
        replay_.queueView.submitting=false;
        if(removed){
            auto updated=std::make_shared<std::vector<ReplayQueueEntry>>(*replay_.queueView.entries);
            updated->erase(std::remove_if(updated->begin(),updated->end(),
                [&](const auto& row){return row.requestId==id;}),updated->end());
            replay_.queueView.entries=std::move(updated);replay_.queueView.pending=replay_.queueView.entries->size();
            if(replay_.saveJob&&replay_.saveJob->owner==owner)replay_.saveAfter=Clock::now();
        }
        completeManual(removed);replay_.queueAfter=Clock::now()+1s;return;
    }
    replay_.queueView.requestId=id;replay_.queueView.submitting=true;++replay_.queueView.revision;
    lock.unlock();
    online::SubmissionResult result;
    try{result=backend_->SubmitReplay(session,id,cancel_);}catch(...){}
    lock.lock();
    if(shutdown_||!desired_||!view_.player||view_.player->id!=owner)return;
    replay_.queueView.submitting=false;replay_.queueView.status=result.status;++replay_.queueView.revision;
    auto updated=std::make_shared<std::vector<ReplayQueueEntry>>(*replay_.queueView.entries);
    if(result.status==online::SubmissionStatus::Accepted){
        updated->erase(std::remove_if(updated->begin(),updated->end(),
            [&](const auto& row){return row.requestId==id;}),updated->end());
    }else for(auto& row:*updated)if(row.requestId==id){row.status=result.status;row.state=result.state;break;}
    replay_.queueView.entries=std::move(updated);replay_.queueView.pending=replay_.queueView.entries->size();
    completeManual(result.status==online::SubmissionStatus::Accepted||result.status==online::SubmissionStatus::Waiting);
    replay_.queueAfter=Clock::now()+(result.status==online::SubmissionStatus::Accepted?1s:15s);
    if(replay_.scoreAttempt&&replay_.scoreView.playerId==owner&&replay_.scoreView.requestId==id){
        if(result.status==online::SubmissionStatus::Accepted&&result.acceptedReplay){
            replay_.scoreAttempt->replay=std::move(result.acceptedReplay);
            replay_.scoreView.accepted=true;replay_.scoreView.status=online::ScoreStatus::Waiting;
            replay_.scoreAfter=Clock::now();++replay_.scoreView.revision;
        }else if(result.status==online::SubmissionStatus::Terminal&&result.state){
            using A=online::AttemptState;using S=online::ScoreStatus;
            replay_.scoreView.status=*result.state==A::Expired?S::Expired:
                (*result.state==A::Rejected||*result.state==A::Revoked||*result.state==A::Abandoned)?S::Rejected:S::Failed;
            ++replay_.scoreView.revision;
        }
    }
}

OnlineScoreView SessionManager::ScoreSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);return replay_.scoreView;
}
void SessionManager::ClearScoreLocked(){
    replay_.scoreAttempt.reset();replay_.scoreKeys=0;
    const auto revision=replay_.scoreView.revision+1;
    replay_.scoreView={};replay_.scoreView.revision=revision;
}
bool SessionManager::ScoreEligibleLocked() const{
    using S=online::ScoreStatus;
    return launch_.outstanding&&replay_.scoreAttempt&&replay_.scoreAttempt->replay&&replay_.scoreView.accepted&&
        view_.player&&view_.player->id==replay_.scoreView.playerId&&QueueEligibleLocked()&&
        replay_.scoreView.status!=S::Verified&&replay_.scoreView.status!=S::Rejected&&
        replay_.scoreView.status!=S::Failed&&replay_.scoreView.status!=S::Expired;
}
void SessionManager::PollScoreLocked(std::unique_lock<std::mutex>& lock,const Session& session){
    const auto attempt=*replay_.scoreAttempt;
    const auto keys=replay_.scoreKeys;
    const auto owner=replay_.scoreView.playerId;
    replay_.scoreView.polling=true;++replay_.scoreView.revision;
    lock.unlock();
    online::ScoreResult result{online::ScoreStatus::TransportFailed,{}};
    try{result=backend_->PollScore(session,attempt,keys,cancel_);}catch(...){}
    lock.lock();
    // Returning a launch or logging out invalidates a late response.
    if(shutdown_||!desired_||!replay_.scoreAttempt||replay_.scoreView.playerId!=owner||
        replay_.scoreView.requestId!=attempt.request.requestId)return;
    using S=online::ScoreStatus;
    replay_.scoreView.polling=false;
    if(result.status==S::Verified&&(!result.score||result.score->attemptId!=attempt.id||
        result.score->grades.Resolved()!=static_cast<int>(keys)))result.status=S::InvalidResponse;
    replay_.scoreView.status=result.status;
    if(result.status==S::Verified)
        replay_.scoreView.score=std::make_shared<const online::VerifiedScore>(std::move(*result.score));
    ++replay_.scoreView.revision;
    replay_.scoreAfter=Clock::now()+(result.status==S::Waiting?3s:15s);
}

} // namespace locus::app::account
