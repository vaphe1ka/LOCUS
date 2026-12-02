#include "app/account_session.h"
#include <algorithm>
#include <utility>

namespace locus::app::account {
OnlineBrowserView SessionManager::BrowserSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return {view_,content_.catalog,content_.mapFetch,launch_.view,replay_.queueView,
        content_.history,content_.leaderboard,content_.profile,content_.ranking,content_.review};
}
bool SessionManager::Busy(MapFetchPhase phase) noexcept {
    return phase==MapFetchPhase::Queued || phase==MapFetchPhase::Running;
}
bool SessionManager::ContentBusyLocked() const noexcept {
    return Busy(content_.mapFetch.phase) ||
        Busy(content_.catalog.phase) ||
        Busy(content_.history.phase) ||
        Busy(content_.leaderboard.phase) ||
        Busy(content_.profile.phase) ||
        Busy(content_.ranking.phase) || Busy(content_.review.phase) ||
        Busy(content_.ownerSet.phase) ||
        Busy(content_.publication.phase) || Busy(content_.privacy.phase);
}
bool SessionManager::ContentQueuedLocked() const noexcept {
    return content_.mapFetch.phase==MapFetchPhase::Queued ||
        content_.catalog.phase==MapFetchPhase::Queued ||
        content_.history.phase==MapFetchPhase::Queued ||
        content_.leaderboard.phase==MapFetchPhase::Queued ||
        content_.profile.phase==MapFetchPhase::Queued ||
        content_.ranking.phase==MapFetchPhase::Queued || content_.review.phase==MapFetchPhase::Queued ||
        content_.ownerSet.phase==MapFetchPhase::Queued ||
        content_.publication.phase==MapFetchPhase::Queued || content_.privacy.phase==MapFetchPhase::Queued;
}
bool SessionManager::CanBeginUserOperationLocked() const {
    return !shutdown_ && desired_ && view_.phase==SessionPhase::SignedIn &&
        view_.player && !ContentBusyLocked() && !LaunchBusyLocked() && !replay_.queueAction;
}
void SessionManager::CancelContentLocked() noexcept {
    content_.mapCancel.store(true);
    content_.catalogCancel.store(true);
    content_.historyCancel.store(true);
    content_.leaderboardCancel.store(true);
    content_.profileCancel.store(true);
    content_.rankingCancel.store(true);
    content_.reviewCancel.store(true);
    content_.ownerSetCancel.store(true);
    content_.publicationCancel.store(true);
    content_.privacyCancel.store(true);
}

void SessionManager::ClearContentLocked() {
    CancelContentLocked();
    content_.mapFetch={MapFetchPhase::Idle,{},{},online::FetchStatus::Success,content_.mapFetch.revision+1};
    content_.mapDiscard=false;
    content_.catalog={MapFetchPhase::Idle,{},{},online::FetchStatus::Success,{},content_.catalog.revision+1};
    content_.history={MapFetchPhase::Idle,{},{},online::FetchStatus::Success,{},content_.history.revision+1};
    content_.leaderboard={MapFetchPhase::Idle,{},{},online::FetchStatus::Success,{},content_.leaderboard.revision+1};
    content_.profile={MapFetchPhase::Idle,{},{},online::FetchStatus::Success,{},content_.profile.revision+1};
    content_.ranking={MapFetchPhase::Idle,{},online::FetchStatus::Success,{},content_.ranking.revision+1};
    const auto reviewRevision=content_.review.revision+1;
    content_.review={};content_.review.revision=reviewRevision;
    const auto ownerSetRevision=content_.ownerSet.revision+1;
    content_.ownerSet={};content_.ownerSet.revision=ownerSetRevision;content_.visibilityBase.reset();
    const auto publicationRevision=content_.publication.revision+1;
    content_.publication={};content_.publication.revision=publicationRevision;content_.publicationArchive.clear();
    content_.publicationRetry=false;
    const auto privacyRevision=content_.privacy.revision+1;
    content_.privacy={};content_.privacy.revision=privacyRevision;
    content_.privacyAction=PrivacyAction::None;content_.privacyExpected=0;
}
PrivacyView SessionManager::PrivacySnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return content_.privacy;
}
bool SessionManager::BeginPrivacy(PrivacyAction action,std::string_view owner,std::uint64_t revision) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto& view=content_.privacy;
    if(!PrivacyPath(action)||!CanBeginUserOperationLocked()||view_.player->id!=owner||view.revision!=revision)return false;
    int expected=0;
    if(action!=PrivacyAction::Refresh){
        if(view.phase!=MapFetchPhase::Succeeded||view.playerId!=owner||!view.page)return false;
        const auto& receipt=action==PrivacyAction::Export?view.page->exportRequest:view.page->deletionRequest;
        if(receipt&&receipt->state==PrivacyState::Pending)return false;
        expected=receipt?receipt->version:0;
        if(!PrivacyBody(action,expected))return false;
    }
    content_.privacyCancel.store(false);
    content_.privacyAction=action;content_.privacyExpected=expected;
    view.phase=MapFetchPhase::Queued;view.playerId=std::string(owner);++view.revision;
    wake_.notify_one();
    return true;
}
bool SessionManager::BeginMapFetch(std::string_view id) {
    std::lock_guard<std::mutex> lock(mutex_);
    return QueueMapLocked(id);
}
bool SessionManager::QueueMapLocked(std::string_view id) {
    if (!online::PackagePath(id) || !CanBeginUserOperationLocked()) return false;
    auto& map=content_.mapFetch;
    if(map.journalError||(map.pending&&map.revisionId!=id))return false;
    const bool pending=map.pending;
    content_.mapDiscard=false;
    content_.mapCancel.store(false);
    map={MapFetchPhase::Queued,std::string(id),view_.player->id,
        online::FetchStatus::Success,map.revision+1,{},pending,false};
    wake_.notify_one();
    return true;
}
bool SessionManager::RetryMapFetch(std::uint64_t revision) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto& map=content_.mapFetch;
    if(map.revision!=revision||!map.pending||!view_.player||map.playerId!=view_.player->id)return false;
    return QueueMapLocked(map.revisionId);
}
bool SessionManager::DiscardMapFetch(std::uint64_t revision) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto& map=content_.mapFetch;
    if(!CanBeginUserOperationLocked()||!map.pending||map.revision!=revision||
        map.playerId!=view_.player->id)return false;
    content_.mapDiscard=true;
    content_.mapCancel.store(false);
    map.phase=MapFetchPhase::Queued;++map.revision;
    wake_.notify_one();
    return true;
}
void SessionManager::CancelMapFetch() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (content_.mapFetch.phase!=MapFetchPhase::Queued && content_.mapFetch.phase!=MapFetchPhase::Running) return;
    if(content_.mapDiscard)return; // a confirmed discard is a local atomic operation
    content_.mapCancel.store(true);
    if (content_.mapFetch.phase==MapFetchPhase::Queued) {
        content_.mapFetch.phase=MapFetchPhase::Cancelled;
        content_.mapFetch.status=online::FetchStatus::Cancelled;
        ++content_.mapFetch.revision;
    }
    wake_.notify_one();
}
MapFetchView SessionManager::MapFetchSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return content_.mapFetch;
}

bool SessionManager::BeginCatalog(bool nextPage) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!CanBeginUserOperationLocked()) return false;
    if (nextPage && (!content_.catalog.page || content_.catalog.page->next.empty() ||
        content_.catalog.playerId!=view_.player->id)) return false;
    auto after=nextPage?content_.catalog.page->next:std::string{};
    auto query=nextPage?content_.catalog.query:online::CatalogQuery{};
    content_.catalog={MapFetchPhase::Queued,view_.player->id,std::move(after),online::FetchStatus::Success,
        nextPage?content_.catalog.page:nullptr,content_.catalog.revision+1,std::move(query)};
    wake_.notify_one();
    return true;
}
bool SessionManager::BeginCatalogSearch(const online::CatalogQuery& query,
    std::optional<std::uint64_t> expectedRevision) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(!online::CatalogPath({},query))return false;
    // Search is the only content operation allowed to supersede its own
    // running request. All other worker lanes retain their exclusion.
    const bool replacing=Busy(content_.catalog.phase)&&!shutdown_&&desired_&&
        view_.phase==SessionPhase::SignedIn&&view_.player&&
        content_.catalog.playerId==view_.player->id&&!LaunchBusyLocked()&&!replay_.queueAction&&
        !Busy(content_.mapFetch.phase)&&!Busy(content_.history.phase)&&
        !Busy(content_.leaderboard.phase)&&!Busy(content_.profile.phase)&&
        !Busy(content_.ranking.phase)&&!Busy(content_.review.phase)&&!Busy(content_.ownerSet.phase)&&!Busy(content_.publication.phase);
    if(!CanBeginUserOperationLocked()&&!replacing)return false;
    if(!query.detailSet.empty()){
        if(!expectedRevision||*expectedRevision!=content_.catalog.revision||
            !content_.catalog.page||content_.catalog.playerId!=view_.player->id||
            std::none_of(content_.catalog.page->items.begin(),content_.catalog.page->items.end(),
                [&](const auto& row){return row.setId==query.detailSet;}))return false;
    }
    // Never reset the shared stop flag while an old transport may be
    // reading it. Only the worker resets it when it dequeues the new job.
    content_.catalogCancel.store(true);
    content_.catalog={MapFetchPhase::Queued,view_.player->id,{},online::FetchStatus::Success,
        {},content_.catalog.revision+1,query};
    wake_.notify_one();
    return true;
}
bool SessionManager::BeginInstalledCatalog(const online::InstalledTarget& target,
    std::optional<std::pair<int,core::ModFlags>> play) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(!CanBeginUserOperationLocked()||!online::ValidInstalledTarget(target)||
        target.originKey!=originKey_||
        (play&&(!core::ValidModRate(play->first)||!core::ValidModFlags(play->second)||
            core::Assisted(play->second)||replay_.saveJob)))return false;
    online::CatalogQuery query;
    query.detailSet=target.setId;
    ResetLaunchLocked(LaunchPhase::Idle);
    content_.catalogCancel.store(true);
    content_.catalog={MapFetchPhase::Queued,view_.player->id,{},online::FetchStatus::Success,
        {},content_.catalog.revision+1,std::move(query),target,play};
    wake_.notify_one();
    return true;
}
void SessionManager::CancelCatalog() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!Busy(content_.catalog.phase)) return;
    content_.catalogCancel.store(true);
    if (content_.catalog.phase==MapFetchPhase::Queued) {
        content_.catalog.phase=MapFetchPhase::Cancelled;
        content_.catalog.status=online::FetchStatus::Cancelled;
        content_.catalog.autoLaunch.reset();
        ++content_.catalog.revision;
    }
    wake_.notify_one();
}
CatalogView SessionManager::CatalogSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return content_.catalog;
}
bool SessionManager::BeginOwnerSet(std::string_view id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(!CanBeginUserOperationLocked()||!online::OwnerSetPath(id))return false;
    content_.ownerSetCancel.store(false);content_.visibilityBase.reset();
    content_.ownerSet={MapFetchPhase::Queued,view_.player->id,std::string(id),
        online::FetchStatus::Success,{},content_.ownerSet.revision+1};
    wake_.notify_one();return true;
}
bool SessionManager::BeginSetVisibility(std::uint64_t revision,bool withdraw){
    std::lock_guard<std::mutex> lock(mutex_);
    auto& view=content_.ownerSet;
    if(!CanBeginUserOperationLocked()||view.phase!=MapFetchPhase::Succeeded||view.revision!=revision||
        view.playerId!=view_.player->id||!view.entry||!online::SetVisibilityBody(*view.entry,withdraw))return false;
    content_.visibilityBase=view.entry;content_.visibilityWithdraw=withdraw;
    content_.ownerSetCancel.store(false);view.phase=MapFetchPhase::Queued;++view.revision;
    wake_.notify_one();return true;
}
void SessionManager::CancelOwnerSet() {
    std::lock_guard<std::mutex> lock(mutex_);
    if(!Busy(content_.ownerSet.phase))return;
    content_.ownerSetCancel.store(true);
    if(content_.ownerSet.phase==MapFetchPhase::Queued){
        content_.ownerSet.phase=MapFetchPhase::Cancelled;
        content_.ownerSet.status=online::FetchStatus::Cancelled;
        ++content_.ownerSet.revision;
    }
    wake_.notify_one();
}
OwnerSetView SessionManager::OwnerSetSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);return content_.ownerSet;
}
bool SessionManager::BeginPublication(const online::PublicationRequest& request,const std::filesystem::path& archive,
    std::string_view expectedOwner) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(!CanBeginUserOperationLocked()||!online::ValidPublicationRequest(request)||!archive.is_absolute()||
        (!expectedOwner.empty()&&view_.player->id!=expectedOwner))
        return false;
    // A nonterminal or ambiguous job must be reconciled, not silently replaced.
    if(content_.publication.phase!=MapFetchPhase::Idle&&
        (!content_.publication.receipt||!online::PublicationTerminal(content_.publication.receipt->state)))return false;
    if(content_.publication.request.requestId==request.requestId)return false;
    content_.publicationArchive=archive;
    content_.publicationRetry=true;
    content_.publicationCancel.store(false);
    content_.publication={MapFetchPhase::Queued,view_.player->id,request,online::PublicationStatus::Success,{},content_.publication.revision+1};
    wake_.notify_one();return true;
}
bool SessionManager::CancelPublication(std::uint64_t revision) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(content_.publication.revision!=revision||!Busy(content_.publication.phase))return false;
    content_.publicationCancel.store(true);
    if(content_.publication.phase==MapFetchPhase::Queued){
        content_.publication.phase=MapFetchPhase::Cancelled;
        content_.publication.status=online::PublicationStatus::Cancelled;
        ++content_.publication.revision;
    }
    wake_.notify_one();return true;
}
bool SessionManager::RefreshPublication(std::uint64_t revision,bool retryUpload) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(!CanBeginUserOperationLocked()||content_.publication.revision!=revision||
        content_.publication.playerId!=view_.player->id||!online::ValidPublicationRequest(content_.publication.request)||
        (content_.publication.receipt&&online::PublicationTerminal(content_.publication.receipt->state)))return false;
    content_.publicationRetry=retryUpload&&(!content_.publication.receipt||
        content_.publication.receipt->state==online::PublicationState::Retryable);
    content_.publicationCancel.store(false);content_.publication.phase=MapFetchPhase::Queued;++content_.publication.revision;
    wake_.notify_one();return true;
}
PublicationView SessionManager::PublicationSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);return content_.publication;
}
bool SessionManager::QueueReviewLocked(online::ReviewRequest request){
    const bool draft=request.moderation&&request.moderation->submission&&request.moderation->targetId.empty()&&
        online::ValidReportSubmission(*request.moderation->submission);
    if(!CanBeginUserOperationLocked()||(!draft&&!online::ReviewPath(request)))return false;
    content_.reviewCancel.store(false);
    content_.review={MapFetchPhase::Queued,view_.player->id,online::FetchStatus::Success,{},
        content_.review.revision+1,std::move(request),false};
    wake_.notify_one();return true;
}
bool SessionManager::BeginCompetition(std::string_view id,std::uint64_t revision){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!CanBeginUserOperationLocked()||!content_.catalog.page||content_.catalog.revision!=revision||
        content_.catalog.playerId!=view_.player->id||
        std::none_of(content_.catalog.page->items.begin(),content_.catalog.page->items.end(),
            [id](const auto& row){return row.revisionId==id;}))return false;
    online::ReviewRequest request;request.revisionId=std::string(id);
    return QueueReviewLocked(std::move(request));
}
bool SessionManager::BeginModeration(online::ModerationKind kind,std::string_view target,std::uint64_t sourceRevision){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!CanBeginUserOperationLocked())return false;
    if(!target.empty()){
        // Direct selections must belong to the exact rendered catalog/profile.
        // Queues and their decisions carry their own immutable page identity.
        if(kind==online::ModerationKind::Set){
            if(!content_.catalog.page||content_.catalog.revision!=sourceRevision||
                content_.catalog.playerId!=view_.player->id||
                std::none_of(content_.catalog.page->items.begin(),content_.catalog.page->items.end(),
                    [target](const auto& row){return row.setId==target;}))return false;
        }else if(kind==online::ModerationKind::Account){
            if(!content_.profile.profile||content_.profile.revision!=sourceRevision||
                content_.profile.playerId!=view_.player->id||content_.profile.profile->id!=target)return false;
        }else return false;
    }
    online::ReviewRequest request;
    request.moderation=online::ModerationRequest{kind,target.empty(),std::string(target),{},{}};
    return QueueReviewLocked(std::move(request));
}
bool SessionManager::BeginReport(const online::ReportSubmission& report,std::uint64_t sourceRevision,bool fromProfile){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!CanBeginUserOperationLocked()||!online::ValidReportSubmission(report))return false;
    using T=online::ReportTarget;
    const auto owner=view_.player->id;
    const auto& id=report.targetId;
    bool valid=false;
    if(report.target==T::Revision){
        const auto& source=content_.catalog;
        valid=source.playerId==owner&&source.revision==sourceRevision&&source.page&&
            std::any_of(source.page->items.begin(),source.page->items.end(),[&](const auto& row){return row.revisionId==id;});
    }else if(report.target==T::Player){
        const auto& source=content_.profile;
        valid=source.playerId==owner&&source.revision==sourceRevision&&source.profile&&source.profile->id==id;
    }else if(report.target==T::Score){
        if(fromProfile){
            const auto& source=content_.profile;
            valid=source.playerId==owner&&source.revision==sourceRevision&&source.profile&&
                std::any_of(source.profile->items.begin(),source.profile->items.end(),[&](const auto& row){return row.attemptId==id;});
        }else{
            const auto& source=content_.leaderboard;
            valid=source.playerId==owner&&source.revision==sourceRevision&&source.page&&
                std::any_of(source.page->items.begin(),source.page->items.end(),[&](const auto& row){return row.attemptId==id;});
        }
    }
    if(!valid)return false;
    online::ReviewRequest request;
    request.moderation=online::ModerationRequest{online::ModerationKind::OwnReport,false,{},{},{},report};
    return QueueReviewLocked(std::move(request));
}
bool SessionManager::BeginReviewQueue(std::optional<std::uint64_t> nextRevision){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!CanBeginUserOperationLocked())return false;
    online::ReviewRequest request;request.queue=true;
    const auto& prior=content_.review;
    if(nextRevision){
        if(prior.revision!=*nextRevision||prior.playerId!=view_.player->id||!prior.page||
            !prior.page->queue||prior.page->next.empty())return false;
        if(prior.request.moderation){
            request={};request.moderation=prior.request.moderation;
            request.moderation->decision.reset();request.moderation->submission.reset();request.moderation->after=prior.page->next;
        }else request.after=prior.page->next;
    }
    return QueueReviewLocked(std::move(request));
}
bool SessionManager::RefreshReview(std::uint64_t revision){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!CanBeginUserOperationLocked()||content_.review.revision!=revision||
        content_.review.playerId!=view_.player->id)return false;
    auto request=content_.review.request;
    request.decision.reset();if(request.moderation){
        request.moderation->decision.reset();request.moderation->submission.reset();
        if(request.moderation->targetId.empty()&&!request.moderation->queue)request.moderation->queue=true;
    }
    return QueueReviewLocked(std::move(request));
}
bool SessionManager::BeginReviewDecision(std::uint64_t revision,std::string_view target,
    std::string_view operation,std::string_view reason){
    std::lock_guard<std::mutex> lock(mutex_);
    const auto& prior=content_.review;
    if(!CanBeginUserOperationLocked()||prior.revision!=revision||prior.playerId!=view_.player->id||
        prior.phase!=MapFetchPhase::Succeeded||!prior.page)return false;
    if(prior.page->moderation){
        const auto& page=*prior.page->moderation;
        const auto found=std::find_if(page.items.begin(),page.items.end(),
            [target](const auto& row){return online::ModerationId(row)==target;});
        if(found==page.items.end()||!online::CanDecideModeration(page.kind,*found,view_.player->id,prior.page->capabilities,operation))return false;
        online::ReviewRequest request;
        request.moderation=online::ModerationRequest{page.kind,false,online::ModerationKey(page.kind,*found),{},
            online::ModerationDecision{*found,std::string(operation),std::string(reason)}};
        if(!online::ReviewBody(request))return false;
        return QueueReviewLocked(std::move(request));
    }
    const auto found=std::find_if(prior.page->items.begin(),prior.page->items.end(),
        [target](const auto& row){return row.revisionId==target;});
    if(found==prior.page->items.end()||
        !online::CanReview(*found,view_.player->id,prior.page->capabilities,operation))return false;
    online::ReviewRequest request;request.revisionId=found->revisionId;
    request.decision=online::ReviewDecision{*found,std::string(operation),std::string(reason)};
    if(!online::ReviewBody(request))return false;
    return QueueReviewLocked(std::move(request));
}
void SessionManager::CancelReview(){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!Busy(content_.review.phase))return;
    content_.reviewCancel.store(true);
    if(content_.review.phase==MapFetchPhase::Queued){
        content_.review.phase=MapFetchPhase::Cancelled;content_.review.status=online::FetchStatus::Cancelled;
        ++content_.review.revision;
    }
    wake_.notify_one();
}
ReviewView SessionManager::ReviewSnapshot() const{
    std::lock_guard<std::mutex> lock(mutex_);return content_.review;
}
bool SessionManager::BeginRanking(){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!CanBeginUserOperationLocked())return false;
    content_.rankingCancel.store(false);
    content_.ranking={MapFetchPhase::Queued,view_.player->id,online::FetchStatus::Success,{},content_.ranking.revision+1};
    wake_.notify_one();return true;
}
void SessionManager::CancelRanking(){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!Busy(content_.ranking.phase))return;
    content_.rankingCancel.store(true);
    if(content_.ranking.phase==MapFetchPhase::Queued){
        content_.ranking.phase=MapFetchPhase::Cancelled;content_.ranking.status=online::FetchStatus::Cancelled;++content_.ranking.revision;
    }
    wake_.notify_one();
}
RankingView SessionManager::RankingSnapshot() const{
    std::lock_guard<std::mutex> lock(mutex_);return content_.ranking;
}
bool SessionManager::BeginProfile(std::string_view id,bool history,std::optional<std::uint64_t> nextRevision){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!CanBeginUserOperationLocked()||
        !online::ProfilePath(id))return false;
    const auto& prior=content_.profile;
    online::ProfileQuery query{history,{}};
    if(nextRevision){
        if(!history||prior.revision!=*nextRevision||prior.playerId!=view_.player->id||
            prior.targetId!=id||!prior.profile||!prior.profile->history||prior.profile->next.empty())return false;
        query.after=prior.profile->next;
    }
    if(!online::ProfilePath(id,query))return false;
    content_.profileCancel.store(false);
    content_.profile={MapFetchPhase::Queued,view_.player->id,std::string(id),online::FetchStatus::Success,{},prior.revision+1,std::move(query)};
    wake_.notify_one();return true;
}
void SessionManager::CancelProfile(){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!Busy(content_.profile.phase))return;
    content_.profileCancel.store(true);
    if(content_.profile.phase==MapFetchPhase::Queued){
        content_.profile.phase=MapFetchPhase::Cancelled;content_.profile.status=online::FetchStatus::Cancelled;++content_.profile.revision;
    }
    wake_.notify_one();
}
PublicProfileView SessionManager::ProfileSnapshot() const{
    std::lock_guard<std::mutex> lock(mutex_);return content_.profile;
}
bool SessionManager::BeginLeaderboard(std::string_view id,std::uint64_t catalogRevision,
    online::LeaderboardQuery query,std::optional<std::uint64_t> nextRevision){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!CanBeginUserOperationLocked()||
        content_.catalog.revision!=catalogRevision||!content_.catalog.page||content_.catalog.playerId!=view_.player->id||
        !online::LeaderboardPath(id))return false;
    const auto& rows=content_.catalog.page->items;
    if(std::none_of(rows.begin(),rows.end(),[id](const auto& row){return row.revisionId==id;}))return false;
    const auto& prior=content_.leaderboard;
    if(nextRevision){
        if(prior.revision!=*nextRevision||prior.revisionId!=id||prior.playerId!=view_.player->id||
            !prior.page||prior.page->next.empty())return false;
        query=prior.query;query.after=prior.page->next;
    }else if(!query.after.empty())return false;
    query.playerId.clear();
    if(!online::LeaderboardPath(id,query))return false;
    // The rank lookup only exposes a player's public best position, not
    // private score history. Bind it to the current session identity.
    if(online::PackagePath(view_.player->id))query.playerId=view_.player->id;
    content_.leaderboardCancel.store(false);
    content_.leaderboard={MapFetchPhase::Queued,view_.player->id,std::string(id),online::FetchStatus::Success,{},prior.revision+1,std::move(query)};
    wake_.notify_one();return true;
}
void SessionManager::CancelLeaderboard(){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!Busy(content_.leaderboard.phase))return;
    content_.leaderboardCancel.store(true);
    if(content_.leaderboard.phase==MapFetchPhase::Queued){
        content_.leaderboard.phase=MapFetchPhase::Cancelled;
        content_.leaderboard.status=online::FetchStatus::Cancelled;++content_.leaderboard.revision;
    }
    wake_.notify_one();
}
LeaderboardView SessionManager::LeaderboardSnapshot() const{
    std::lock_guard<std::mutex> lock(mutex_);return content_.leaderboard;
}
bool SessionManager::BeginHistory(bool nextPage) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(!CanBeginUserOperationLocked())return false;
    if(nextPage&&(!content_.history.page||content_.history.page->next.empty()||content_.history.playerId!=view_.player->id))return false;
    auto after=nextPage?content_.history.page->next:std::string{};
    content_.historyCancel.store(false);
    content_.history={MapFetchPhase::Queued,view_.player->id,std::move(after),online::FetchStatus::Success,
        content_.history.page,content_.history.revision+1};
    wake_.notify_one();
    return true;
}
void SessionManager::CancelHistory(){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!Busy(content_.history.phase))return;
    content_.historyCancel.store(true);
    if(content_.history.phase==MapFetchPhase::Queued){
        content_.history.phase=MapFetchPhase::Cancelled;
        content_.history.status=online::FetchStatus::Cancelled;
        ++content_.history.revision;
    }
    wake_.notify_one();
}
HistoryView SessionManager::HistorySnapshot() const{
    std::lock_guard<std::mutex> lock(mutex_);
    return content_.history;
}
bool SessionManager::BeginCatalogMapFetch(std::string_view id,std::uint64_t revision) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (content_.catalog.revision!=revision || !content_.catalog.page || !view_.player ||
        content_.catalog.playerId!=view_.player->id || Busy(content_.catalog.phase)) return false;
    const auto& rows=content_.catalog.page->items;
    if (std::none_of(rows.begin(),rows.end(),[id](const auto& row){return row.revisionId==id;})) return false;
    return QueueMapLocked(id);
}

// Run exactly one user operation, with refresh priority checked by Run.
// Returns with the same account mutex held, even for discarded responses.
void SessionManager::ServiceContentLocked(std::unique_lock<std::mutex>& lock,const Session& session) {
    if (std::chrono::steady_clock::now() >= RefreshAt(session)) return;
    if(content_.privacy.phase==MapFetchPhase::Queued){
        auto& current=content_.privacy;
        const auto owner=current.playerId;
        const auto action=content_.privacyAction;
        const auto expected=content_.privacyExpected;
        current.phase=MapFetchPhase::Running;++current.revision;
        const auto generation=current.revision;
        lock.unlock();
        PrivacyResult result;
        try{result=backend_->Privacy(session,action,expected,content_.privacyCancel);}catch(...){}
        lock.lock();
        if(shutdown_||!desired_||current.phase!=MapFetchPhase::Running||
            current.revision!=generation||current.playerId!=owner)return;
        if(content_.privacyCancel.load())result.status=online::FetchStatus::Cancelled;
        if(result.status==online::FetchStatus::Success){
            bool valid=result.page.has_value();
            if(valid&&action!=PrivacyAction::Refresh){
                const auto& receipt=action==PrivacyAction::Export?result.page->exportRequest:result.page->deletionRequest;
                valid=receipt&&receipt->version==expected+1&&receipt->state==PrivacyState::Pending;
            }
            if(!valid)result.status=online::FetchStatus::InvalidDescriptor;
        }
        current.status=result.status;
        // Never repeat an ambiguous write. Only a fresh GET can re-enable
        // new confirmations after a failure or server-side conflict.
        if(result.status==online::FetchStatus::Success)current.page=std::move(result.page);
        else current.page.reset();
        current.phase=result.status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
            result.status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
        content_.privacyAction=PrivacyAction::None;++current.revision;
        return;
    }
    if (content_.publication.phase==MapFetchPhase::Queued){
        const auto request=content_.publication.request;
        const auto owner=content_.publication.playerId;
        const auto archive=content_.publicationArchive;
        const bool retry=content_.publicationRetry;
        content_.publication.phase=MapFetchPhase::Running;++content_.publication.revision;
        lock.unlock();
        online::PublicationResult result;
        try{result=backend_->PublishMap(session,request,archive,retry,content_.publicationCancel);}catch(...){}
        lock.lock();
        if(shutdown_||!desired_||content_.publication.phase!=MapFetchPhase::Running||
            content_.publication.playerId!=owner||content_.publication.request.requestId!=request.requestId)return;
        if(result.status==online::PublicationStatus::Success&&
            (!result.receipt||!online::ValidPublicationReceipt(*result.receipt,request)||
            (content_.publication.receipt&&(content_.publication.receipt->id!=result.receipt->id||
             content_.publication.receipt->runs>result.receipt->runs||
             content_.publication.receipt->uploadRuns>result.receipt->uploadRuns))))
            result.status=online::PublicationStatus::InvalidResponse;
        if(content_.publicationCancel.load())result.status=online::PublicationStatus::Cancelled;
        content_.publication.status=result.status;
        if(result.status==online::PublicationStatus::Success)content_.publication.receipt=std::move(result.receipt);
        content_.publication.phase=result.status==online::PublicationStatus::Success?MapFetchPhase::Succeeded:
            result.status==online::PublicationStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
        ++content_.publication.revision;
        return;
    }
    if (content_.ownerSet.phase==MapFetchPhase::Queued){
        const auto owner=content_.ownerSet.playerId,id=content_.ownerSet.authoringId;
        const auto visibility=content_.visibilityBase;
        const auto withdraw=content_.visibilityWithdraw;
        content_.visibilityBase.reset();
        content_.ownerSet.phase=MapFetchPhase::Running;++content_.ownerSet.revision;
        const auto generation=content_.ownerSet.revision;
        lock.unlock();
        online::OwnerSetResult result;
        try{
            result=visibility?backend_->ChangeOwnerSet(session,*visibility,withdraw,content_.ownerSetCancel):
                backend_->FetchOwnerSet(session,id,content_.ownerSetCancel);
        }catch(...){}
        lock.lock();
        if(shutdown_||!desired_||content_.ownerSet.phase!=MapFetchPhase::Running||
            content_.ownerSet.revision!=generation||content_.ownerSet.playerId!=owner||
            content_.ownerSet.authoringId!=id)return;
        if(content_.ownerSetCancel.load())result.status=online::FetchStatus::Cancelled;
        if(result.entry&&(result.entry->authoringId!=id||!online::PackagePath(result.entry->setId)||
            !online::PackagePath(result.entry->publicationId)))result.status=online::FetchStatus::InvalidDescriptor;
        if(visibility&&result.status==online::FetchStatus::Success&&
            (!result.entry||result.entry->setId!=visibility->setId||
             result.entry->publicationId!=visibility->publicationId||
             result.entry->visibilityVersion!=visibility->visibilityVersion+1||
             result.entry->visibility!=(withdraw?"withdrawn":"published")))
            result.status=online::FetchStatus::InvalidDescriptor;
        content_.ownerSet.status=result.status;
        if(result.status==online::FetchStatus::Success)content_.ownerSet.entry=std::move(result.entry);
        else content_.ownerSet.entry.reset();
        content_.ownerSet.phase=result.status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
            result.status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
        ++content_.ownerSet.revision;
        return;
    }
    if(content_.review.phase==MapFetchPhase::Queued){
        auto request=content_.review.request;
        const auto owner=content_.review.playerId;
        content_.review.phase=MapFetchPhase::Running;++content_.review.revision;
        const auto generation=content_.review.revision;
        lock.unlock();
        online::ReviewResult result;
        std::shared_ptr<const online::ReviewPage> page;
        try{
            if(request.moderation&&request.moderation->submission&&request.moderation->targetId.empty()){
                const auto id=backend_->NewAttemptRequestId();
                if(id&&online::PackagePath(*id))request.moderation->targetId=*id;
            }
            if(online::ReviewPath(request))result=backend_->FetchReview(session,request,content_.reviewCancel);
            else result.status=online::FetchStatus::LocalFailure;
            if(result.page&&result.page->moderation&&result.page->moderation->kind==online::ModerationKind::OwnReport){
                for(const auto& item:result.page->moderation->items){
                    const auto* report=std::get_if<online::ReportModerationState>(&item);
                    if(!report||report->reporterId!=owner){result.page.reset();result.status=online::FetchStatus::InvalidDescriptor;break;}
                }
            }
            if(result.status==online::FetchStatus::Success&&result.page&&
                online::MatchesReviewPage(*result.page,request))
                page=std::make_shared<const online::ReviewPage>(std::move(*result.page));
            else if(result.status==online::FetchStatus::Success)result.status=online::FetchStatus::InvalidDescriptor;
        }catch(...){result.status=online::FetchStatus::TransportFailed;}
        lock.lock();
        auto& current=content_.review;
        if(shutdown_||!desired_||current.phase!=MapFetchPhase::Running||current.playerId!=owner||
            current.revision!=generation)return;
        if(content_.reviewCancel.load())result.status=online::FetchStatus::Cancelled;
        current.status=result.status;current.conflict=result.conflict;
        if(result.status==online::FetchStatus::Success)current.page=std::move(page);
        // Never replay an ambiguous write. Refresh is a new GET.
        current.request=std::move(request);
        current.request.decision.reset();
        if(current.request.moderation){
            current.request.moderation->decision.reset();current.request.moderation->submission.reset();
            if(current.request.moderation->targetId.empty()&&!current.request.moderation->queue)current.request.moderation->queue=true;
        }
        current.phase=result.status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
            result.status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
        ++current.revision;return;
    }
    if (content_.ranking.phase==MapFetchPhase::Queued){
        const auto owner=content_.ranking.playerId;
        content_.ranking.phase=MapFetchPhase::Running;++content_.ranking.revision;
        lock.unlock();
        online::RankingResult result;
        std::shared_ptr<const online::RankingPage> page;
        try{
            result=backend_->FetchRanking(session,content_.rankingCancel);
            if(result.status==online::FetchStatus::Success&&result.page)
                page=std::make_shared<const online::RankingPage>(std::move(*result.page));
            else if(result.status==online::FetchStatus::Success)result.status=online::FetchStatus::InvalidDescriptor;
        }catch(...){result.status=online::FetchStatus::TransportFailed;}
        lock.lock();
        if(shutdown_||!desired_||content_.ranking.phase!=MapFetchPhase::Running||content_.ranking.playerId!=owner)return;
        if(content_.rankingCancel.load())result.status=online::FetchStatus::Cancelled;
        content_.ranking.status=result.status;
        if(result.status==online::FetchStatus::Success)content_.ranking.page=std::move(page);
        content_.ranking.phase=result.status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
            result.status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
        ++content_.ranking.revision;return;
    }
    if (content_.profile.phase==MapFetchPhase::Queued){
        const auto id=content_.profile.targetId,owner=content_.profile.playerId;
        const auto query=content_.profile.query;
        content_.profile.phase=MapFetchPhase::Running;++content_.profile.revision;
        lock.unlock();
        online::ProfileResult result;
        std::shared_ptr<const online::PublicProfile> profile;
        try{
            result=backend_->FetchProfile(session,id,query,content_.profileCancel);
            if(result.status==online::FetchStatus::Success&&result.profile&&result.profile->id==id&&result.profile->history==query.history)
                profile=std::make_shared<const online::PublicProfile>(std::move(*result.profile));
            else if(result.status==online::FetchStatus::Success)result.status=online::FetchStatus::InvalidDescriptor;
        }catch(...){result.status=online::FetchStatus::TransportFailed;}
        lock.lock();
        if(shutdown_||!desired_||content_.profile.phase!=MapFetchPhase::Running||
            content_.profile.playerId!=owner||content_.profile.targetId!=id)return;
        if(content_.profileCancel.load())result.status=online::FetchStatus::Cancelled;
        content_.profile.status=result.status;
        if(result.status==online::FetchStatus::Success)content_.profile.profile=std::move(profile);
        content_.profile.phase=result.status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
            result.status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
        ++content_.profile.revision;return;
    }
    if (content_.leaderboard.phase==MapFetchPhase::Queued){
        const auto id=content_.leaderboard.revisionId,owner=content_.leaderboard.playerId;
        const auto query=content_.leaderboard.query;
        content_.leaderboard.phase=MapFetchPhase::Running;++content_.leaderboard.revision;
        lock.unlock();
        online::LeaderboardResult result;
        std::shared_ptr<const online::LeaderboardPage> page;
        try{
            result=backend_->FetchLeaderboard(session,id,query,content_.leaderboardCancel);
            if(result.status==online::FetchStatus::Success&&result.page&&result.page->revisionId==id)
                page=std::make_shared<const online::LeaderboardPage>(std::move(*result.page));
            else if(result.status==online::FetchStatus::Success)result.status=online::FetchStatus::InvalidDescriptor;
        }catch(...){result.status=online::FetchStatus::TransportFailed;}
        lock.lock();
        if(shutdown_||!desired_||content_.leaderboard.phase!=MapFetchPhase::Running||
            content_.leaderboard.playerId!=owner||content_.leaderboard.revisionId!=id)return;
        if(content_.leaderboardCancel.load())result.status=online::FetchStatus::Cancelled;
        content_.leaderboard.status=result.status;
        if(result.status==online::FetchStatus::Success)content_.leaderboard.page=std::move(page);
        content_.leaderboard.phase=result.status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
            result.status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
        ++content_.leaderboard.revision;return;
    }
    if (content_.history.phase==MapFetchPhase::Queued){
        const auto after=content_.history.after,owner=content_.history.playerId;
        content_.history.phase=MapFetchPhase::Running;
        ++content_.history.revision;
        lock.unlock();
        online::HistoryResult result;
        std::shared_ptr<const online::HistoryPage> page;
        try{
            result=backend_->FetchHistory(session,after,content_.historyCancel);
            if(result.status==online::FetchStatus::Success&&result.page)
                page=std::make_shared<const online::HistoryPage>(std::move(*result.page));
            else if(result.status==online::FetchStatus::Success)
                result.status=online::FetchStatus::InvalidDescriptor;
        }catch(...){result.status=online::FetchStatus::TransportFailed;}
        lock.lock();
        if(shutdown_||!desired_||content_.history.phase!=MapFetchPhase::Running||
            content_.history.playerId!=owner||content_.history.after!=after)return;
        if(content_.historyCancel.load())result.status=online::FetchStatus::Cancelled;
        content_.history.status=result.status;
        if(result.status==online::FetchStatus::Success)content_.history.page=std::move(page);
        content_.history.phase=result.status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
            result.status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
        ++content_.history.revision;
        return;
    }
    if (content_.catalog.phase==MapFetchPhase::Queued) {
        const auto after=content_.catalog.after, owner=content_.catalog.playerId;
        const auto query=content_.catalog.query;
        content_.catalogCancel.store(false);
        content_.catalog.phase=MapFetchPhase::Running;
        const auto generation=++content_.catalog.revision;
        lock.unlock();
        online::CatalogResult result;
        std::shared_ptr<const online::CatalogPage> page;
        try {
            result=backend_->FetchCatalog(session,after,query,content_.catalogCancel);
            if(result.status==online::FetchStatus::Success && result.page)
                page=std::make_shared<const online::CatalogPage>(std::move(*result.page));
            else if(result.status==online::FetchStatus::Success)
                result.status=online::FetchStatus::InvalidDescriptor;
        } catch (...) { result.status=online::FetchStatus::TransportFailed; }
        lock.lock();
        if (shutdown_ || !desired_ || content_.catalog.phase!=MapFetchPhase::Running ||
            content_.catalog.playerId!=owner || content_.catalog.after!=after ||
            content_.catalog.revision!=generation) return;
        if(content_.catalogCancel.load()) result.status=online::FetchStatus::Cancelled;
        content_.catalog.status=result.status;
        if(result.status==online::FetchStatus::Success) content_.catalog.page=std::move(page);
        content_.catalog.phase=result.status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
            result.status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
        ++content_.catalog.revision;
        const auto play=content_.catalog.autoLaunch;
        content_.catalog.autoLaunch.reset();
        if(play&&content_.catalog.installedTarget&&result.status==online::FetchStatus::Success&&
            content_.catalog.page&&CanBeginUserOperationLocked()&&!replay_.saveJob){
            const auto& target=*content_.catalog.installedTarget;
            const auto* row=online::FindInstalledDifficulty(*content_.catalog.page,target);
            if(row&&row->difficultyVersion==core::kChartDifficultyVersion){
                launch_.installedTarget=target;
                launch_.cancel.store(false);
                launch_.view={LaunchPhase::QueuedPrepare,owner,row->revisionId,play->first,play->second,
                    online::FetchStatus::Success,online::AttemptStatus::Success,launch_.view.revision+1};
            }
        }
        return;
    }
    if (content_.mapFetch.phase==MapFetchPhase::Queued) {
        const auto id=content_.mapFetch.revisionId;
        const auto owner=content_.mapFetch.playerId;
        const bool discard=content_.mapDiscard;
        content_.mapFetch.phase=MapFetchPhase::Running;
        ++content_.mapFetch.revision;
        lock.unlock();
        auto status=online::FetchStatus::TransportFailed;
        const auto progress=[&](const online::MapTransferProgress& value){
            std::lock_guard<std::mutex> guard(mutex_);
            auto& view=content_.mapFetch;
            if(shutdown_||!desired_||content_.mapCancel.load()||view.phase!=MapFetchPhase::Running||
                view.playerId!=owner||view.revisionId!=id)return;
            if(view.progress.phase==value.phase&&view.progress.received==value.received&&
                view.progress.total==value.total)return;
            view.progress=value;
            ++view.revision;
        };
        try {
            if(discard)status=backend_->DiscardMapDownload(session,id)?online::FetchStatus::Success:online::FetchStatus::LocalFailure;
            else status=backend_->FetchMap(session,id,content_.mapCancel,progress);
        } catch (...) {}
        online::DownloadQueueSnapshot downloads;
        try {downloads=backend_->LoadMapDownload(session);}
        catch(...){downloads.readable=false;}
        lock.lock();
        if (shutdown_ || !desired_ || content_.mapFetch.phase!=MapFetchPhase::Running ||
            content_.mapFetch.playerId!=owner || content_.mapFetch.revisionId!=id) return;
        content_.mapDiscard=false;
        if (content_.mapCancel.load()&&!discard) status=online::FetchStatus::Cancelled;
        auto& map=content_.mapFetch;
        map.pending=downloads.pending.has_value();
        map.journalError=!downloads.readable;
        if(downloads.pending)map.revisionId=downloads.pending->revision.revisionId;
        if(discard&&status==online::FetchStatus::Success&&!map.pending&&!map.journalError){
            map={MapFetchPhase::Idle,{},owner,online::FetchStatus::Success,map.revision+1};
            return;
        }
        if(!discard&&status==online::FetchStatus::Success&&content_.catalog.page&&
            content_.catalog.playerId==owner){
            auto updated=std::make_shared<online::CatalogPage>(*content_.catalog.page);
            if(online::MarkCatalogDownloaded(*updated,id)){
                content_.catalog.page=std::move(updated);
                ++content_.catalog.revision;
            }
        }
        content_.mapFetch.status=status;
        content_.mapFetch.phase=status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
            status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
        ++content_.mapFetch.revision;
        return;
    }
}

} // namespace locus::app::account
