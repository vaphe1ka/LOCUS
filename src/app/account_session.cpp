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
Clock::time_point RefreshAt(const Session& session) {
    return session.expiresAt - std::min(30s, std::chrono::seconds(session.tokens.expiresIn / 2));
}
}

SessionManager::SessionManager(std::unique_ptr<SessionBackend> backend)
    : backend_(std::move(backend)) {
    if (!backend_) throw std::invalid_argument("Account session backend required");
    outboxSupported_=backend_->SupportsReplayOutbox();
    worker_ = std::thread([this] { Run(); });
}
SessionManager::~SessionManager() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        shutdown_ = true;
        desired_ = false;
        cancel_.store(true, std::memory_order_relaxed);
        stop_.store(true, std::memory_order_relaxed);
        mapCancel_.store(true);
        catalogCancel_.store(true);
        historyCancel_.store(true);
        leaderboardCancel_.store(true);
        profileCancel_.store(true);
        rankingCancel_.store(true);
        publicationCancel_.store(true);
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
    ClearContentLocked();
    // Clear the public identity now, even if a blocking transport call has
    // not yet returned. No new login until the old operation is drained.
    Publish(SessionPhase::SigningOut);
    wake_.notify_one();
}
SessionView SessionManager::Snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return view_;
}

namespace {
bool Busy(MapFetchPhase phase) {
    return phase==MapFetchPhase::Queued || phase==MapFetchPhase::Running;
}
}
void SessionManager::ClearContentLocked() {
    mapCancel_.store(true);
    catalogCancel_.store(true);
    mapFetch_={MapFetchPhase::Idle,{},{},online::FetchStatus::Success,mapFetch_.revision+1};
    catalog_={MapFetchPhase::Idle,{},{},online::FetchStatus::Success,{},catalog_.revision+1};
    historyCancel_.store(true);
    history_={MapFetchPhase::Idle,{},{},online::FetchStatus::Success,{},history_.revision+1};
    leaderboardCancel_.store(true);
    leaderboard_={MapFetchPhase::Idle,{},{},online::FetchStatus::Success,{},leaderboard_.revision+1};
    profileCancel_.store(true);
    profile_={MapFetchPhase::Idle,{},{},online::FetchStatus::Success,{},profile_.revision+1};
    rankingCancel_.store(true);
    ranking_={MapFetchPhase::Idle,{},online::FetchStatus::Success,{},ranking_.revision+1};
    publicationCancel_.store(true);
    const auto publicationRevision=publication_.revision+1;
    publication_={};publication_.revision=publicationRevision;publicationArchive_.clear();
    publicationRetry_=false;
    ResetLaunchLocked(LaunchPhase::Idle);
    const auto queueRevision=queueView_.revision+1;
    queueView_={};queueView_.revision=queueRevision;queueAction_.reset();queueCursor_.clear();queueAfter_={};
    ClearScoreLocked();
}
bool SessionManager::BeginMapFetch(std::string_view id) {
    std::lock_guard<std::mutex> lock(mutex_);
    return QueueMapLocked(id);
}
bool SessionManager::QueueMapLocked(std::string_view id) {
    if (!online::PackagePath(id) || shutdown_ || !desired_ || view_.phase!=SessionPhase::SignedIn || !view_.player ||
        Busy(mapFetch_.phase) || Busy(catalog_.phase) || Busy(history_.phase) || Busy(leaderboard_.phase) || Busy(profile_.phase) || Busy(ranking_.phase) || Busy(publication_.phase) || LaunchBusyLocked() || queueAction_) return false;
    mapCancel_.store(false);
    mapFetch_={MapFetchPhase::Queued,std::string(id),view_.player->id,
        online::FetchStatus::Success,mapFetch_.revision+1};
    wake_.notify_one();
    return true;
}
void SessionManager::CancelMapFetch() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (mapFetch_.phase!=MapFetchPhase::Queued && mapFetch_.phase!=MapFetchPhase::Running) return;
    mapCancel_.store(true);
    if (mapFetch_.phase==MapFetchPhase::Queued) {
        mapFetch_.phase=MapFetchPhase::Cancelled;
        mapFetch_.status=online::FetchStatus::Cancelled;
        ++mapFetch_.revision;
    }
    wake_.notify_one();
}
MapFetchView SessionManager::MapFetchSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return mapFetch_;
}

bool SessionManager::BeginCatalog(bool nextPage) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (shutdown_ || !desired_ || view_.phase!=SessionPhase::SignedIn || !view_.player ||
        Busy(mapFetch_.phase) || Busy(catalog_.phase) || Busy(history_.phase) || Busy(leaderboard_.phase) || Busy(profile_.phase) || Busy(ranking_.phase) || Busy(publication_.phase) || LaunchBusyLocked() || queueAction_) return false;
    if (nextPage && (!catalog_.page || catalog_.page->next.empty() ||
        catalog_.playerId!=view_.player->id)) return false;
    auto after=nextPage?catalog_.page->next:std::string{};
    catalogCancel_.store(false);
    catalog_={MapFetchPhase::Queued,view_.player->id,std::move(after),online::FetchStatus::Success,
        catalog_.page,catalog_.revision+1};
    wake_.notify_one();
    return true;
}
void SessionManager::CancelCatalog() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!Busy(catalog_.phase)) return;
    catalogCancel_.store(true);
    if (catalog_.phase==MapFetchPhase::Queued) {
        catalog_.phase=MapFetchPhase::Cancelled;
        catalog_.status=online::FetchStatus::Cancelled;
        ++catalog_.revision;
    }
    wake_.notify_one();
}
CatalogView SessionManager::CatalogSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return catalog_;
}
bool SessionManager::BeginPublication(const online::PublicationRequest& request,const std::filesystem::path& archive) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(shutdown_||!desired_||view_.phase!=SessionPhase::SignedIn||!view_.player||
        Busy(mapFetch_.phase)||Busy(catalog_.phase)||Busy(history_.phase)||Busy(leaderboard_.phase)||Busy(profile_.phase)||Busy(ranking_.phase)||Busy(publication_.phase)||
        LaunchBusyLocked()||queueAction_||!online::ValidPublicationRequest(request)||!archive.is_absolute())
        return false;
    // A nonterminal or ambiguous job must be reconciled, not silently replaced.
    if(publication_.phase!=MapFetchPhase::Idle&&
        (!publication_.receipt||!online::PublicationTerminal(publication_.receipt->state)))return false;
    if(publication_.request.requestId==request.requestId)return false;
    publicationArchive_=archive;
    publicationRetry_=true;
    publicationCancel_.store(false);
    publication_={MapFetchPhase::Queued,view_.player->id,request,online::PublicationStatus::Success,{},publication_.revision+1};
    wake_.notify_one();return true;
}
bool SessionManager::RefreshPublication(std::uint64_t revision,bool retryUpload) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(shutdown_||!desired_||view_.phase!=SessionPhase::SignedIn||!view_.player||
        Busy(mapFetch_.phase)||Busy(catalog_.phase)||Busy(history_.phase)||Busy(leaderboard_.phase)||Busy(profile_.phase)||Busy(ranking_.phase)||Busy(publication_.phase)||
        LaunchBusyLocked()||queueAction_||publication_.revision!=revision||
        publication_.playerId!=view_.player->id||!online::ValidPublicationRequest(publication_.request)||
        (publication_.receipt&&online::PublicationTerminal(publication_.receipt->state)))return false;
    publicationRetry_=retryUpload&&!publication_.receipt;
    publicationCancel_.store(false);publication_.phase=MapFetchPhase::Queued;++publication_.revision;
    wake_.notify_one();return true;
}
PublicationView SessionManager::PublicationSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);return publication_;
}
bool SessionManager::BeginRanking(){
    std::lock_guard<std::mutex> lock(mutex_);
    if(shutdown_||!desired_||view_.phase!=SessionPhase::SignedIn||!view_.player||
        Busy(mapFetch_.phase)||Busy(catalog_.phase)||Busy(history_.phase)||Busy(leaderboard_.phase)||
        Busy(profile_.phase)||Busy(ranking_.phase)||Busy(publication_.phase)||LaunchBusyLocked()||queueAction_)return false;
    rankingCancel_.store(false);
    ranking_={MapFetchPhase::Queued,view_.player->id,online::FetchStatus::Success,{},ranking_.revision+1};
    wake_.notify_one();return true;
}
void SessionManager::CancelRanking(){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!Busy(ranking_.phase))return;
    rankingCancel_.store(true);
    if(ranking_.phase==MapFetchPhase::Queued){
        ranking_.phase=MapFetchPhase::Cancelled;ranking_.status=online::FetchStatus::Cancelled;++ranking_.revision;
    }
    wake_.notify_one();
}
RankingView SessionManager::RankingSnapshot() const{
    std::lock_guard<std::mutex> lock(mutex_);return ranking_;
}
bool SessionManager::BeginProfile(std::string_view id){
    std::lock_guard<std::mutex> lock(mutex_);
    if(shutdown_||!desired_||view_.phase!=SessionPhase::SignedIn||!view_.player||
        Busy(mapFetch_.phase)||Busy(catalog_.phase)||Busy(history_.phase)||Busy(leaderboard_.phase)||
        Busy(profile_.phase)||Busy(ranking_.phase)||Busy(publication_.phase)||LaunchBusyLocked()||queueAction_||
        !online::ProfilePath(id))return false;
    profileCancel_.store(false);
    profile_={MapFetchPhase::Queued,view_.player->id,std::string(id),online::FetchStatus::Success,{},profile_.revision+1};
    wake_.notify_one();return true;
}
void SessionManager::CancelProfile(){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!Busy(profile_.phase))return;
    profileCancel_.store(true);
    if(profile_.phase==MapFetchPhase::Queued){
        profile_.phase=MapFetchPhase::Cancelled;profile_.status=online::FetchStatus::Cancelled;++profile_.revision;
    }
    wake_.notify_one();
}
PublicProfileView SessionManager::ProfileSnapshot() const{
    std::lock_guard<std::mutex> lock(mutex_);return profile_;
}
bool SessionManager::BeginLeaderboard(std::string_view id,std::uint64_t catalogRevision){
    std::lock_guard<std::mutex> lock(mutex_);
    if(shutdown_||!desired_||view_.phase!=SessionPhase::SignedIn||!view_.player||
        Busy(mapFetch_.phase)||Busy(catalog_.phase)||Busy(history_.phase)||Busy(leaderboard_.phase)||Busy(profile_.phase)||Busy(ranking_.phase)||
        Busy(publication_.phase)||LaunchBusyLocked()||queueAction_||
        catalog_.revision!=catalogRevision||!catalog_.page||catalog_.playerId!=view_.player->id||
        !online::LeaderboardPath(id))return false;
    const auto& rows=catalog_.page->items;
    if(std::none_of(rows.begin(),rows.end(),[id](const auto& row){return row.revisionId==id&&row.ranked;}))return false;
    leaderboardCancel_.store(false);
    leaderboard_={MapFetchPhase::Queued,view_.player->id,std::string(id),online::FetchStatus::Success,{},leaderboard_.revision+1};
    wake_.notify_one();return true;
}
void SessionManager::CancelLeaderboard(){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!Busy(leaderboard_.phase))return;
    leaderboardCancel_.store(true);
    if(leaderboard_.phase==MapFetchPhase::Queued){
        leaderboard_.phase=MapFetchPhase::Cancelled;
        leaderboard_.status=online::FetchStatus::Cancelled;++leaderboard_.revision;
    }
    wake_.notify_one();
}
LeaderboardView SessionManager::LeaderboardSnapshot() const{
    std::lock_guard<std::mutex> lock(mutex_);return leaderboard_;
}
bool SessionManager::BeginHistory(bool nextPage) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(shutdown_||!desired_||view_.phase!=SessionPhase::SignedIn||!view_.player||
        Busy(mapFetch_.phase)||Busy(catalog_.phase)||Busy(history_.phase)||Busy(leaderboard_.phase)||Busy(profile_.phase)||Busy(ranking_.phase)||Busy(publication_.phase)||LaunchBusyLocked()||queueAction_)return false;
    if(nextPage&&(!history_.page||history_.page->next.empty()||history_.playerId!=view_.player->id))return false;
    auto after=nextPage?history_.page->next:std::string{};
    historyCancel_.store(false);
    history_={MapFetchPhase::Queued,view_.player->id,std::move(after),online::FetchStatus::Success,
        history_.page,history_.revision+1};
    wake_.notify_one();
    return true;
}
void SessionManager::CancelHistory(){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!Busy(history_.phase))return;
    historyCancel_.store(true);
    if(history_.phase==MapFetchPhase::Queued){
        history_.phase=MapFetchPhase::Cancelled;
        history_.status=online::FetchStatus::Cancelled;
        ++history_.revision;
    }
    wake_.notify_one();
}
HistoryView SessionManager::HistorySnapshot() const{
    std::lock_guard<std::mutex> lock(mutex_);
    return history_;
}
bool SessionManager::BeginCatalogMapFetch(std::string_view id,std::uint64_t revision) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (catalog_.revision!=revision || !catalog_.page || !view_.player ||
        catalog_.playerId!=view_.player->id || Busy(catalog_.phase)) return false;
    const auto& rows=catalog_.page->items;
    if (std::none_of(rows.begin(),rows.end(),[id](const auto& row){return row.revisionId==id;})) return false;
    return QueueMapLocked(id);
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
    if(shutdown_||!desired_||view_.phase!=SessionPhase::SignedIn||!view_.player||
        Busy(mapFetch_.phase)||Busy(catalog_.phase)||Busy(history_.phase)||Busy(leaderboard_.phase)||Busy(profile_.phase)||Busy(ranking_.phase)||Busy(publication_.phase)||LaunchBusyLocked()||saveJob_||queueAction_||
        !online::PackagePath(id)||!core::ValidModRate(rate)||!core::ValidModFlags(flags)||core::Assisted(flags)||
        !catalog_.page||catalog_.revision!=pageRevision||catalog_.playerId!=view_.player->id) return false;
    const auto& rows=catalog_.page->items;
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
    saveView_={ReplaySavePhase::Idle,{},{},online::OutboxStatus::Saved,saveView_.revision+1};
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

bool SessionManager::CaptureOnlineReplay(OnlineLaunch& launch,core::ReplayTrace&& trace,std::size_t expectedKeys) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto& a=launch.Attempt();
    const double offset=launch.Map().Chart().offsetSeconds;
    if(shutdown_||!outboxSupported_||outstanding_!=&launch||launch.completionCaptured_||saveJob_||
        trace.events.empty()||trace.events.size()>core::kMaxReplayEvents||
        trace.judgementVersion!=a.judgementVersion||trace.ratePercent!=a.request.ratePercent||
        trace.modFlags!=a.request.modFlags||trace.modSeed!=a.modSeed||trace.offsetSeconds!=offset)return false;
    // Copy only small identity fields, then move the potentially large trace.
    saveJob_.emplace(SaveJob{launch.PlayerId(),a,offset,std::move(trace)});
    launch.completionCaptured_=true;
    if(expectedKeys>0&&expectedKeys<=2000000&&view_.player&&view_.player->id==launch.PlayerId()){
        scoreAttempt_=a;scoreKeys_=expectedKeys;
        scoreView_={launch.PlayerId(),a.request.requestId,false,false,online::ScoreStatus::Waiting,{},scoreView_.revision+1};
    }
    saveView_={ReplaySavePhase::Queued,launch.PlayerId(),a.request.requestId,
        online::OutboxStatus::Saved,saveView_.revision+1};
    saveAfter_=Clock::now();
    wake_.notify_one();
    return true;
}
ReplaySaveView SessionManager::ReplaySaveSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);return saveView_;
}
ReplayQueueView SessionManager::ReplayQueueSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);return queueView_;
}
bool SessionManager::SaveDueLocked() const {
    return saveJob_&&Clock::now()>=saveAfter_;
}
void SessionManager::SaveReplayLocked(std::unique_lock<std::mutex>& lock) {
    // Only this worker can remove the job; the main thread cannot replace it
    // while the mutex is released. Shutdown drains local persistence too.
    const auto& job=*saveJob_;
    saveView_.phase=ReplaySavePhase::Saving;++saveView_.revision;
    lock.unlock();
    std::string error;
    auto status=online::OutboxStatus::LocalFailure;
    try {status=backend_->SaveReplay(job.owner,job.attempt,job.offset,job.trace,error);}catch(...){}
    lock.lock();
    saveView_.status=status;
    ++saveView_.revision;
    if(status==online::OutboxStatus::Saved||status==online::OutboxStatus::AlreadySaved){
        if(view_.player&&view_.player->id==job.owner)queueAfter_=Clock::now();
        saveView_.phase=ReplaySavePhase::Saved;
        // Deallocate the trace without holding the UI mutex.
        auto done=std::move(saveJob_);saveJob_.reset();
        lock.unlock();done.reset();lock.lock();
    }else{
        saveView_.phase=ReplaySavePhase::Failed;
        // Retain the only copy in memory. New launches are blocked until
        // persistence succeeds. Retry transient disk failures slowly.
        saveAfter_=Clock::now()+5s;
        if(shutdown_)std::cerr<<"ONLINE_REPLAY_NOT_SAVED "<<error<<'\n';
    }
}
bool SessionManager::BeginQueueAction(ReplayQueueAction action,std::string_view id,std::uint64_t revision){
    std::lock_guard<std::mutex> lock(mutex_);
    if(shutdown_||!desired_||view_.phase!=SessionPhase::SignedIn||!view_.player||
        !QueueEligibleLocked()||outstanding_||queueAction_||queueView_.scanning||queueView_.submitting||
        queueView_.playerId!=view_.player->id||queueView_.revision!=revision)return false;
    if(action!=ReplayQueueAction::Refresh){
        if(!queueView_.available||!online::AttemptPath(id)||!queueView_.entries||
            std::none_of(queueView_.entries->begin(),queueView_.entries->end(),
                [id](const auto& row){return row.requestId==id;}))return false;
    }else if(!id.empty())return false;
    queueAction_=action;queueView_.commandId=std::string(id);
    queueView_.commandStatus=QueueCommandStatus::Queued;
    ++queueView_.revision;queueAfter_=Clock::now();wake_.notify_one();
    return true;
}
bool SessionManager::QueueEligibleLocked() const {
    // Do not compete with preparing or actively playing a map. A taken
    // lease may submit after its completion is durably saved.
    return outboxSupported_&&(!outstanding_||saveView_.phase==ReplaySavePhase::Saved||saveView_.phase==ReplaySavePhase::Failed)&&
        !Busy(mapFetch_.phase)&&!Busy(catalog_.phase)&&!Busy(history_.phase)&&!Busy(leaderboard_.phase)&&!Busy(profile_.phase)&&!Busy(ranking_.phase)&&!Busy(publication_.phase)&&
        (launch_.phase==LaunchPhase::Idle||launch_.phase==LaunchPhase::Failed||
         launch_.phase==LaunchPhase::Cancelled||launch_.phase==LaunchPhase::Taken);
}
void SessionManager::ServiceQueueLocked(std::unique_lock<std::mutex>& lock,const Session& session) {
    const auto owner=session.player.id;
    if(queueView_.playerId!=owner){
        const auto revision=queueView_.revision+1;
        queueView_={};queueView_.revision=revision;queueView_.playerId=owner;queueCursor_.clear();
    }
    const auto manual=queueAction_;
    const auto manualId=queueView_.commandId;
    if(manual)queueView_.commandStatus=QueueCommandStatus::Running;
    queueView_.scanning=true;++queueView_.revision;
    lock.unlock();
    online::OutboxIndex index;
    std::string error;
    bool listed=false;
    try{listed=backend_->PendingReplays(session,index,error);}catch(...){}
    lock.lock();
    if(shutdown_||!desired_||!view_.player||view_.player->id!=owner)return;
    queueView_.scanning=false;queueView_.available=listed;++queueView_.revision;
    queueView_.pending=listed?index.requestIds.size():0;
    auto rows=std::make_shared<std::vector<ReplayQueueEntry>>();
    if(listed){
        for(const auto& id:index.requestIds){
            ReplayQueueEntry row{id,{},{}};
            if(queueView_.entries)for(const auto& previous:*queueView_.entries)
                if(previous.requestId==id){row=previous;break;}
            rows->push_back(std::move(row));
        }
    }
    queueView_.entries=rows;
    const auto completeManual=[&](bool ok){
        if(manual){queueAction_.reset();queueView_.commandStatus=ok?QueueCommandStatus::Done:QueueCommandStatus::Failed;++queueView_.revision;}
    };
    if(!listed){completeManual(false);queueView_.status=online::SubmissionStatus::LocalFailure;queueAfter_=Clock::now()+30s;return;}
    if(manual&&*manual==ReplayQueueAction::Refresh){completeManual(true);queueAfter_=Clock::now()+1s;return;}
    if(index.requestIds.empty()){
        completeManual(false);queueAfter_=Clock::now()+30s;return;
    }
    // User content commands may have arrived during enumeration.
    if(!QueueEligibleLocked()||Clock::now()>=RefreshAt(session))return;
    // Round robin over bounded disk index. Terminal/corrupt records cannot
    // starve later valid records; no unbounded in-memory retry queue.
    std::string id;
    if(manual){
        if(!std::binary_search(index.requestIds.begin(),index.requestIds.end(),manualId)){
            completeManual(false);queueAfter_=Clock::now()+1s;return;
        }
        id=manualId;
    }else{
        auto it=std::upper_bound(index.requestIds.begin(),index.requestIds.end(),queueCursor_);
        const auto start=static_cast<std::size_t>(it-index.requestIds.begin());
        for(std::size_t n=0;n<rows->size();++n){
            const auto& row=(*rows)[(start+n)%rows->size()];
            // Do not hammer terminal or conflicting attempts. Explicit
            // retry can reconcile again; a new login starts a fresh scan.
            if(row.status==online::SubmissionStatus::Terminal||row.status==online::SubmissionStatus::Conflict)continue;
            id=row.requestId;break;
        }
        if(id.empty()){queueAfter_=Clock::now()+30s;return;}
    }
    queueCursor_=id;
    if(manual&&*manual==ReplayQueueAction::Discard){
        queueView_.submitting=true;++queueView_.revision;
        lock.unlock();
        bool removed=false;
        try{removed=backend_->DiscardReplay(session,id,error);}catch(...){}
        lock.lock();
        if(shutdown_||!desired_||!view_.player||view_.player->id!=owner)return;
        queueView_.submitting=false;
        if(removed){
            auto updated=std::make_shared<std::vector<ReplayQueueEntry>>(*queueView_.entries);
            updated->erase(std::remove_if(updated->begin(),updated->end(),
                [&](const auto& row){return row.requestId==id;}),updated->end());
            queueView_.entries=std::move(updated);queueView_.pending=queueView_.entries->size();
            if(saveJob_&&saveJob_->owner==owner)saveAfter_=Clock::now();
        }
        completeManual(removed);queueAfter_=Clock::now()+1s;return;
    }
    queueView_.requestId=id;queueView_.submitting=true;++queueView_.revision;
    lock.unlock();
    online::SubmissionResult result;
    try{result=backend_->SubmitReplay(session,id,cancel_);}catch(...){}
    lock.lock();
    if(shutdown_||!desired_||!view_.player||view_.player->id!=owner)return;
    queueView_.submitting=false;queueView_.status=result.status;++queueView_.revision;
    auto updated=std::make_shared<std::vector<ReplayQueueEntry>>(*queueView_.entries);
    if(result.status==online::SubmissionStatus::Accepted){
        updated->erase(std::remove_if(updated->begin(),updated->end(),
            [&](const auto& row){return row.requestId==id;}),updated->end());
    }else for(auto& row:*updated)if(row.requestId==id){row.status=result.status;row.state=result.state;break;}
    queueView_.entries=std::move(updated);queueView_.pending=queueView_.entries->size();
    completeManual(result.status==online::SubmissionStatus::Accepted||result.status==online::SubmissionStatus::Waiting);
    queueAfter_=Clock::now()+(result.status==online::SubmissionStatus::Accepted?1s:15s);
    if(scoreAttempt_&&scoreView_.playerId==owner&&scoreView_.requestId==id){
        if(result.status==online::SubmissionStatus::Accepted&&result.acceptedReplay){
            scoreAttempt_->replay=std::move(result.acceptedReplay);
            scoreView_.accepted=true;scoreView_.status=online::ScoreStatus::Waiting;
            scoreAfter_=Clock::now();++scoreView_.revision;
        }else if(result.status==online::SubmissionStatus::Terminal&&result.state){
            using A=online::AttemptState;using S=online::ScoreStatus;
            scoreView_.status=*result.state==A::Expired?S::Expired:*result.state==A::Rejected?S::Rejected:S::Failed;
            ++scoreView_.revision;
        }
    }
}

OnlineScoreView SessionManager::ScoreSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);return scoreView_;
}
void SessionManager::ClearScoreLocked(){
    scoreAttempt_.reset();scoreKeys_=0;
    const auto revision=scoreView_.revision+1;
    scoreView_={};scoreView_.revision=revision;
}
bool SessionManager::ScoreEligibleLocked() const{
    using S=online::ScoreStatus;
    return outstanding_&&scoreAttempt_&&scoreAttempt_->replay&&scoreView_.accepted&&
        view_.player&&view_.player->id==scoreView_.playerId&&QueueEligibleLocked()&&
        scoreView_.status!=S::Verified&&scoreView_.status!=S::Rejected&&
        scoreView_.status!=S::Failed&&scoreView_.status!=S::Expired;
}
void SessionManager::PollScoreLocked(std::unique_lock<std::mutex>& lock,const Session& session){
    const auto attempt=*scoreAttempt_;
    const auto keys=scoreKeys_;
    const auto owner=scoreView_.playerId;
    scoreView_.polling=true;++scoreView_.revision;
    lock.unlock();
    online::ScoreResult result{online::ScoreStatus::TransportFailed,{}};
    try{result=backend_->PollScore(session,attempt,keys,cancel_);}catch(...){}
    lock.lock();
    // Returning a launch or logging out invalidates a late response.
    if(shutdown_||!desired_||!scoreAttempt_||scoreView_.playerId!=owner||
        scoreView_.requestId!=attempt.request.requestId)return;
    using S=online::ScoreStatus;
    scoreView_.polling=false;
    if(result.status==S::Verified&&(!result.score||result.score->attemptId!=attempt.id||
        result.score->grades.Resolved()!=static_cast<int>(keys)))result.status=S::InvalidResponse;
    scoreView_.status=result.status;
    if(result.status==S::Verified)
        scoreView_.score=std::make_shared<const online::VerifiedScore>(std::move(*result.score));
    ++scoreView_.revision;
    scoreAfter_=Clock::now()+(result.status==S::Waiting?3s:15s);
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
    while (!shutdown_||saveJob_) {
        if(saveJob_&&(shutdown_||SaveDueLocked())){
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
            if(saveJob_)wake_.wait_until(lock,saveAfter_,predicate);
            else wake_.wait(lock,predicate);
            continue;
        }

        const bool refreshing = session.has_value();
        const bool restoring = !refreshing && restoring_;
        restoring_ = false;
        if (refreshing) {
            auto wakeAt=launch_.phase==LaunchPhase::Ready?std::min(RefreshAt(*session),readyUntil_):RefreshAt(*session);
            if(saveJob_)wakeAt=std::min(wakeAt,saveAfter_);
            if(QueueEligibleLocked())wakeAt=std::min(wakeAt,queueAfter_);
            if(ScoreEligibleLocked())wakeAt=std::min(wakeAt,scoreAfter_);
            const auto runnable=[this] {
                return shutdown_ || !desired_ || LaunchCleanupNeededLocked() || SaveDueLocked() ||
                    (QueueEligibleLocked()&&Clock::now()>=queueAfter_) ||
                    (ScoreEligibleLocked()&&Clock::now()>=scoreAfter_) ||
                    launch_.phase==LaunchPhase::QueuedPrepare||launch_.phase==LaunchPhase::QueuedIssue||
                    mapFetch_.phase==MapFetchPhase::Queued || catalog_.phase==MapFetchPhase::Queued ||
                    history_.phase==MapFetchPhase::Queued||leaderboard_.phase==MapFetchPhase::Queued||profile_.phase==MapFetchPhase::Queued||ranking_.phase==MapFetchPhase::Queued||publication_.phase==MapFetchPhase::Queued;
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
            if(Clock::now()<RefreshAt(*session)&&ScoreEligibleLocked()&&Clock::now()>=scoreAfter_){
                PollScoreLocked(lock,*session);continue;
            }
            if(Clock::now()<RefreshAt(*session)&&QueueEligibleLocked()&&Clock::now()>=queueAfter_){
                ServiceQueueLocked(lock,*session);continue;
            }
            // A wake for cleanup/ready expiry is not a refresh deadline.
            if(Clock::now()<RefreshAt(*session)&&mapFetch_.phase!=MapFetchPhase::Queued&&
                catalog_.phase!=MapFetchPhase::Queued&&history_.phase!=MapFetchPhase::Queued&&leaderboard_.phase!=MapFetchPhase::Queued&&profile_.phase!=MapFetchPhase::Queued&&ranking_.phase!=MapFetchPhase::Queued&&publication_.phase!=MapFetchPhase::Queued)continue;
            // Refresh first when due, even with queued content work.
            if(Clock::now()<RefreshAt(*session)&&publication_.phase==MapFetchPhase::Queued){
                const auto request=publication_.request;
                const auto owner=publication_.playerId;
                const auto archive=publicationArchive_;
                const bool retry=publicationRetry_;
                publication_.phase=MapFetchPhase::Running;++publication_.revision;
                lock.unlock();
                online::PublicationResult result;
                try{result=backend_->PublishMap(*session,request,archive,retry,publicationCancel_);}catch(...){}
                lock.lock();
                if(shutdown_||!desired_||publication_.phase!=MapFetchPhase::Running||
                    publication_.playerId!=owner||publication_.request.requestId!=request.requestId)continue;
                if(result.status==online::PublicationStatus::Success&&
                    (!result.receipt||!online::ValidPublicationReceipt(*result.receipt,request)||
                    (publication_.receipt&&(publication_.receipt->id!=result.receipt->id||
                     publication_.receipt->runs>result.receipt->runs))))
                    result.status=online::PublicationStatus::InvalidResponse;
                if(publicationCancel_.load())result.status=online::PublicationStatus::Cancelled;
                publication_.status=result.status;
                if(result.status==online::PublicationStatus::Success)publication_.receipt=std::move(result.receipt);
                publication_.phase=result.status==online::PublicationStatus::Success?MapFetchPhase::Succeeded:
                    result.status==online::PublicationStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
                ++publication_.revision;
                continue;
            }
            if(Clock::now()<RefreshAt(*session)&&ranking_.phase==MapFetchPhase::Queued){
                const auto owner=ranking_.playerId;
                ranking_.phase=MapFetchPhase::Running;++ranking_.revision;
                lock.unlock();
                online::RankingResult result;
                std::shared_ptr<const online::RankingPage> page;
                try{
                    result=backend_->FetchRanking(*session,rankingCancel_);
                    if(result.status==online::FetchStatus::Success&&result.page)
                        page=std::make_shared<const online::RankingPage>(std::move(*result.page));
                    else if(result.status==online::FetchStatus::Success)result.status=online::FetchStatus::InvalidDescriptor;
                }catch(...){result.status=online::FetchStatus::TransportFailed;}
                lock.lock();
                if(shutdown_||!desired_||ranking_.phase!=MapFetchPhase::Running||ranking_.playerId!=owner)continue;
                if(rankingCancel_.load())result.status=online::FetchStatus::Cancelled;
                ranking_.status=result.status;
                if(result.status==online::FetchStatus::Success)ranking_.page=std::move(page);
                ranking_.phase=result.status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
                    result.status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
                ++ranking_.revision;continue;
            }
            if(Clock::now()<RefreshAt(*session)&&profile_.phase==MapFetchPhase::Queued){
                const auto id=profile_.targetId,owner=profile_.playerId;
                profile_.phase=MapFetchPhase::Running;++profile_.revision;
                lock.unlock();
                online::ProfileResult result;
                std::shared_ptr<const online::PublicProfile> profile;
                try{
                    result=backend_->FetchProfile(*session,id,profileCancel_);
                    if(result.status==online::FetchStatus::Success&&result.profile&&result.profile->id==id)
                        profile=std::make_shared<const online::PublicProfile>(std::move(*result.profile));
                    else if(result.status==online::FetchStatus::Success)result.status=online::FetchStatus::InvalidDescriptor;
                }catch(...){result.status=online::FetchStatus::TransportFailed;}
                lock.lock();
                if(shutdown_||!desired_||profile_.phase!=MapFetchPhase::Running||
                    profile_.playerId!=owner||profile_.targetId!=id)continue;
                if(profileCancel_.load())result.status=online::FetchStatus::Cancelled;
                profile_.status=result.status;
                if(result.status==online::FetchStatus::Success)profile_.profile=std::move(profile);
                profile_.phase=result.status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
                    result.status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
                ++profile_.revision;continue;
            }
            if(Clock::now()<RefreshAt(*session)&&leaderboard_.phase==MapFetchPhase::Queued){
                const auto id=leaderboard_.revisionId,owner=leaderboard_.playerId;
                leaderboard_.phase=MapFetchPhase::Running;++leaderboard_.revision;
                lock.unlock();
                online::LeaderboardResult result;
                std::shared_ptr<const online::LeaderboardPage> page;
                try{
                    result=backend_->FetchLeaderboard(*session,id,leaderboardCancel_);
                    if(result.status==online::FetchStatus::Success&&result.page&&result.page->revisionId==id)
                        page=std::make_shared<const online::LeaderboardPage>(std::move(*result.page));
                    else if(result.status==online::FetchStatus::Success)result.status=online::FetchStatus::InvalidDescriptor;
                }catch(...){result.status=online::FetchStatus::TransportFailed;}
                lock.lock();
                if(shutdown_||!desired_||leaderboard_.phase!=MapFetchPhase::Running||
                    leaderboard_.playerId!=owner||leaderboard_.revisionId!=id)continue;
                if(leaderboardCancel_.load())result.status=online::FetchStatus::Cancelled;
                leaderboard_.status=result.status;
                if(result.status==online::FetchStatus::Success)leaderboard_.page=std::move(page);
                leaderboard_.phase=result.status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
                    result.status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
                ++leaderboard_.revision;continue;
            }
            if(Clock::now()<RefreshAt(*session)&&history_.phase==MapFetchPhase::Queued){
                const auto after=history_.after,owner=history_.playerId;
                history_.phase=MapFetchPhase::Running;
                ++history_.revision;
                lock.unlock();
                online::HistoryResult result;
                std::shared_ptr<const online::HistoryPage> page;
                try{
                    result=backend_->FetchHistory(*session,after,historyCancel_);
                    if(result.status==online::FetchStatus::Success&&result.page)
                        page=std::make_shared<const online::HistoryPage>(std::move(*result.page));
                    else if(result.status==online::FetchStatus::Success)
                        result.status=online::FetchStatus::InvalidDescriptor;
                }catch(...){result.status=online::FetchStatus::TransportFailed;}
                lock.lock();
                if(shutdown_||!desired_||history_.phase!=MapFetchPhase::Running||
                    history_.playerId!=owner||history_.after!=after)continue;
                if(historyCancel_.load())result.status=online::FetchStatus::Cancelled;
                history_.status=result.status;
                if(result.status==online::FetchStatus::Success)history_.page=std::move(page);
                history_.phase=result.status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
                    result.status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
                ++history_.revision;
                continue;
            }
            if (Clock::now()<RefreshAt(*session) && catalog_.phase==MapFetchPhase::Queued) {
                const auto after=catalog_.after, owner=catalog_.playerId;
                catalog_.phase=MapFetchPhase::Running;
                ++catalog_.revision;
                lock.unlock();
                online::CatalogResult result;
                std::shared_ptr<const online::CatalogPage> page;
                try {
                    result=backend_->FetchCatalog(*session,after,catalogCancel_);
                    if(result.status==online::FetchStatus::Success && result.page)
                        page=std::make_shared<const online::CatalogPage>(std::move(*result.page));
                    else if(result.status==online::FetchStatus::Success)
                        result.status=online::FetchStatus::InvalidDescriptor;
                } catch (...) { result.status=online::FetchStatus::TransportFailed; }
                lock.lock();
                if (shutdown_ || !desired_ || catalog_.phase!=MapFetchPhase::Running ||
                    catalog_.playerId!=owner || catalog_.after!=after) continue;
                if(catalogCancel_.load()) result.status=online::FetchStatus::Cancelled;
                catalog_.status=result.status;
                if(result.status==online::FetchStatus::Success) catalog_.page=std::move(page);
                catalog_.phase=result.status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
                    result.status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
                ++catalog_.revision;
                continue;
            }
            if (Clock::now()<RefreshAt(*session) && mapFetch_.phase==MapFetchPhase::Queued) {
                const auto id=mapFetch_.revisionId;
                const auto owner=mapFetch_.playerId;
                mapFetch_.phase=MapFetchPhase::Running;
                ++mapFetch_.revision;
                lock.unlock();
                auto status=online::FetchStatus::TransportFailed;
                try { status=backend_->FetchMap(*session,id,mapCancel_); } catch (...) {}
                lock.lock();
                if (shutdown_ || !desired_ || mapFetch_.phase!=MapFetchPhase::Running ||
                    mapFetch_.playerId!=owner || mapFetch_.revisionId!=id) continue;
                if (mapCancel_.load()) status=online::FetchStatus::Cancelled;
                mapFetch_.status=status;
                mapFetch_.phase=status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
                    status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
                ++mapFetch_.revision;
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
                if(!refreshing){queueAfter_=Clock::now();queueCursor_.clear();}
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
        ClearContentLocked();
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
    if(saveJob_&&!finalSaveAttempted)SaveReplayLocked(lock);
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
