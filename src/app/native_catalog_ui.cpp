#include "app/native_catalog_ui.h"
#include "app/rml_ui_text.h"
#include "core/chart_difficulty.h"
#include "core/utf8.h"
#include <algorithm>
#include <charconv>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>
#include <iomanip>
#include <sstream>

namespace locus::app {
namespace {
using Phase=account::MapFetchPhase;
bool Busy(Phase p){return p==Phase::Queued||p==Phase::Running;}
const char* Status(online::FetchStatus s) {
    using S=online::FetchStatus;
    switch(s) {
        case S::Success:return "Ready";
        case S::Cancelled:return "Cancelled";
        case S::Unauthorized:return "Authorization required";
        case S::Unavailable:return "No longer available";
        case S::RateLimited:return "Server busy — retry";
        case S::TransportFailed:return "Network request failed";
        case S::InvalidDescriptor:return "Invalid server response";
        case S::IntegrityFailed:return "Integrity check failed";
        case S::LocalFailure:return "Local installation failed";
    }
    return "Request failed";
}
using LP=account::LaunchPhase;
bool LaunchActive(LP phase){
    return phase==LP::QueuedPrepare||phase==LP::Preparing||phase==LP::QueuedIssue||
        phase==LP::Issuing||phase==LP::Ready||phase==LP::Retryable||phase==LP::Taken;
}
const char* AttemptStatus(online::AttemptStatus status) {
    using S=online::AttemptStatus;
    switch(status){
    case S::Success:return "Ready";
    case S::Cancelled:return "Cancelled";
    case S::Unauthorized:return "Authorization required";
    case S::Unavailable:return "Revision unavailable";
    case S::Conflict:return "Attempt conflict";
    case S::RateLimited:return "Server busy";
    case S::TransportFailed:return "Network request failed";
    case S::InvalidResponse:return "Invalid attempt receipt";
    case S::NotIssued:return "Attempt no longer usable";
    case S::InvalidRequest:return "Invalid attempt request";
    case S::LocalFailure:return "Attempt journal unavailable";
    }
    return "Attempt failed";
}
const char* QueueStatus(const account::ReplayQueueEntry& entry){
    using S=online::SubmissionStatus;using A=online::AttemptState;
    if(!entry.status)return "PENDING";
    switch(*entry.status){
    case S::Accepted:return "ACCEPTED";
    case S::Waiting:return "WAITING";
    case S::Cancelled:return "CANCELLED";
    case S::Unauthorized:return "AUTH REQUIRED";
    case S::Unavailable:return "UNAVAILABLE";
    case S::Conflict:return "CONFLICT";
    case S::RateLimited:return "SERVER BUSY";
    case S::TransportFailed:return "NETWORK ERROR";
    case S::InvalidResponse:return "INVALID RESPONSE";
    case S::Terminal:
        if(entry.state==A::Expired)return "EXPIRED";
        if(entry.state==A::Rejected)return "REJECTED";
        if(entry.state==A::Revoked)return "MAP WITHDRAWN";
        if(entry.state==A::Abandoned)return "ABANDONED";
        return "FAILED";
    case S::LocalFailure:return "LOCAL ERROR";
    }
    return "PENDING";
}
std::string Stars(double stars) {
    std::ostringstream out; out<<std::fixed<<std::setprecision(2)<<stars;
    return out.str();
}
}
void NativeCatalogUi::ResetSearch(){
    searchStatus_=online::CatalogStatus::All;searchSort_=online::CatalogSort::Identity;
    searchError_.clear();
    if(document_)for(const char* id:{"online-search-text","online-search-min","online-search-max"})
        if(auto* field=dynamic_cast<Rml::ElementFormControlInput*>(document_->GetElementById(id)))field->SetValue("");
}
void NativeCatalogUi::Search(){
    if(!document_||!searchEditable_||pending_.action!=CatalogAction::None)return;
    const auto value=[&](const char* id){
        auto* field=dynamic_cast<Rml::ElementFormControlInput*>(document_->GetElementById(id));
        return field?field->GetValue():std::string{};
    };
    online::CatalogQuery query;
    query.text=value("online-search-text");
    const auto begin=query.text.find_first_not_of(' ');
    if(begin==std::string::npos)query.text.clear();
    else query.text=query.text.substr(begin,query.text.find_last_not_of(' ')-begin+1);
    query.status=searchStatus_;query.sort=searchSort_;
    const auto parse=[&](const char* id,std::optional<double>& target){
        const auto text=value(id);
        if(text.empty())return true;
        double number=0;
        const auto parsed=std::from_chars(text.data(),text.data()+text.size(),number,std::chars_format::general);
        if(parsed.ec!=std::errc{}||parsed.ptr!=text.data()+text.size())return false;
        target=number;return true;
    };
    if(!parse("online-search-min",query.minStars)||!parse("online-search-max",query.maxStars)||
        !online::CatalogPath({},query)){
        searchError_="Invalid search or star range (0–100000; use decimal point).";Details();return;
    }
    searchError_.clear();
    pending_.action=CatalogAction::Search;pending_.query=std::move(query);
    Details();
}
void NativeCatalogUi::Attach(Rml::ElementDocument* document) {
    document_=document; page_.reset(); selected_.clear(); owner_.clear();
    catalog_={};fetch_={};launch_={};playbackError_.clear();signedIn_=false;modsEditable_=false;pending_={};
    if(!document_){mods_={};modsOwner_.clear();}
    searchEditable_=false;ResetSearch();
    queue_={};queueRows_.reset();queueSelected_.clear();confirmDiscard_.clear();
    queueOpen_=queueEditable_=historyOpen_=false;queueRevision_=~std::uint64_t(0);
    history_={};historyRows_.reset();historyRevision_=~std::uint64_t(0);
    leaderboard_={};leaderboardRows_.reset();leaderboardOpen_=false;leaderboardRevision_=~std::uint64_t(0);
    ranking_={};rankingRows_.reset();rankingOpen_=profileFromRanking_=false;rankingRevision_=~std::uint64_t(0);
    review_={};reviewRows_.reset();reviewOpen_=false;reviewRevision_=~std::uint64_t(0);reviewSelected_.clear();reviewError_.clear();reportDraft_.reset();
    profile_={};profileRows_.reset();profileTarget_.clear();profileOpen_=profileFromBoard_=false;profileRevision_=~std::uint64_t(0);
    sessionRevision_=catalogRevision_=fetchRevision_=launchRevision_=~std::uint64_t(0);
    if(document_) {
        if(auto* e=document_->GetElementById("online-rows")) e->SetInnerRML("");
        if(auto* e=document_->GetElementById("online-queue-rows")) e->SetInnerRML("");
        if(auto* e=document_->GetElementById("online-history-rows"))e->SetInnerRML("");
        if(auto* e=document_->GetElementById("online-leaderboard-rows"))e->SetInnerRML("");
        if(auto* e=document_->GetElementById("online-profile-rows"))e->SetInnerRML("");
        if(auto* e=document_->GetElementById("online-ranking-rows"))e->SetInnerRML("");
        // Generate controls from the shared core registry, not a second
        // table of modifier bits/conflict rules. Autoplay is offline only.
        if(auto* e=document_->GetElementById("online-mod-buttons")){
            std::string markup;
            unsigned count=0;
            for(const auto& mod:core::kPlayModDefinitions){
                if(core::Assisted(core::ModBit(mod.mod)))continue;
                if(count%4==0)markup+="<div class='online-mod-row'>";
                markup+="<button class='online-mod quiet' id='online-mod-"+std::string(mod.id)+
                    "' data-action='online-toggle-mod' data-mod='"+mod.id+
                    "' disabled='disabled'><span class='button-label'>"+mod.code+"</span></button>";
                if(++count%4==0)markup+="</div>";
            }
            if(count%4)markup+="</div>";
            e->SetInnerRML(markup);
        }
    }
}
bool NativeCatalogUi::Sync(const account::SessionView& session,const account::CatalogView& catalog,
                           const account::MapFetchView& fetch,const account::LaunchView& launch,std::string_view playbackError,
                           const account::ReplayQueueView& queue,const account::HistoryView& history,const account::LeaderboardView& leaderboard,const account::PublicProfileView& profile,const account::RankingView& ranking,const account::ReviewView& review) {
    if(!document_) return false;
    if(sessionRevision_==session.revision&&catalogRevision_==catalog.revision&&fetchRevision_==fetch.revision&&
        launchRevision_==launch.revision&&queueRevision_==queue.revision&&historyRevision_==history.revision&&leaderboardRevision_==leaderboard.revision&&profileRevision_==profile.revision&&rankingRevision_==ranking.revision&&reviewRevision_==review.revision&&playbackError_==playbackError) return false;
    sessionRevision_=session.revision;catalogRevision_=catalog.revision;fetchRevision_=fetch.revision;
    launchRevision_=launch.revision;playbackError_=std::string(playbackError);
    if(queueRevision_!=queue.revision)confirmDiscard_.clear();
    queueRevision_=queue.revision;
    const auto owner=session.player?session.player->id:std::string{};
    signedIn_=session.phase==account::SessionPhase::SignedIn&&!owner.empty();
    if(owner!=modsOwner_){mods_={};modsOwner_=owner;}
    const bool sameOwner=!owner.empty()&&owner==catalog.playerId;
    catalog_=sameOwner?catalog:account::CatalogView{};
    fetch_=(!owner.empty()&&owner==fetch.playerId)?fetch:account::MapFetchView{};
    launch_=(!owner.empty()&&owner==launch.playerId)?launch:account::LaunchView{};
    auto page=sameOwner?catalog.page:nullptr;
    if(owner!=owner_){selected_.clear();queueSelected_.clear();confirmDiscard_.clear();queueOpen_=historyOpen_=leaderboardOpen_=profileOpen_=profileFromBoard_=rankingOpen_=profileFromRanking_=false;profileTarget_.clear();owner_=owner;reviewOpen_=false;reviewSelected_.clear();reviewError_.clear();reportDraft_.reset();ResetSearch();
        if(auto* field=dynamic_cast<Rml::ElementFormControlInput*>(document_->GetElementById("online-review-reason")))field->SetValue("");}
    queue_=(!owner.empty()&&queue.playerId==owner)?queue:account::ReplayQueueView{};
    reviewRevision_=review.revision;
    review_=(!owner.empty()&&review.playerId==owner)?review:account::ReviewView{};
    rankingRevision_=ranking.revision;
    ranking_=(!owner.empty()&&ranking.playerId==owner)?ranking:account::RankingView{};
    profileRevision_=profile.revision;
    profile_=(!owner.empty()&&profile.playerId==owner)?profile:account::PublicProfileView{};
    leaderboardRevision_=leaderboard.revision;
    leaderboard_=(!owner.empty()&&leaderboard.playerId==owner)?leaderboard:account::LeaderboardView{};
    historyRevision_=history.revision;
    history_=(!owner.empty()&&history.playerId==owner)?history:account::HistoryView{};
    if(historyRows_!=history_.page&&!historyOpen_){
        historyRows_.reset();
        if(auto* rows=document_->GetElementById("online-history-rows"))rows->SetInnerRML("");
    }
    if(page!=page_) {
        page_=std::move(page);
        if(!page_||std::none_of(page_->items.begin(),page_->items.end(),
            [&](const auto& e){return e.revisionId==selected_;})) selected_.clear();
        if(page_&&catalog_.installedTarget&&selected_.empty())
            if(const auto* match=online::FindInstalledDifficulty(*page_,*catalog_.installedTarget,false))
                selected_=match->revisionId;
        std::string markup;
        if(page_) for(const auto& e:page_->items) {
            // Every externally provided string is escaped; UUID is an
            // identity, not a URL or a filesystem path.
            const auto caption=core::utf8::Truncate(e.title+" / "+e.artist+" / "+e.difficulty+
                (e.mapper.empty()?"":" / "+e.mapper),100);
            markup+="<button class='online-row' data-action='online-select' data-revision='"+
                EscapeRml(e.revisionId)+"'><span class='button-label'>"+EscapeRml(Stars(e.stars)+" ★  "+(e.cached?"[LOCAL] ":"")+caption)+
                "</span></button>";
        }
        if(auto* rows=document_->GetElementById("online-rows")) rows->SetInnerRML(markup);
        if(auto* scroll=document_->GetElementById("online-scroll")) scroll->SetScrollTop(0);
    }
    if(selected_.empty())leaderboardOpen_=false;
    Details();
    return true;
}
std::shared_ptr<const online::CatalogPage> NativeCatalogUi::ThumbnailPage() const noexcept {
    if(!signedIn_||!page_||page_->thumbnailRgb.size()!=online::ThumbnailBytes||
        queueOpen_||historyOpen_||leaderboardOpen_||profileOpen_||rankingOpen_||reviewOpen_)return {};
    return page_;
}
void NativeCatalogUi::Details() {
    if(!document_) return;
    const auto text=[&](const char* id,const std::string& value){UpdateRmlText(document_->GetElementById(id),value);};
    const auto disable=[&](const char* id,bool disabled){
        if(auto* e=document_->GetElementById(id)){
            if(disabled)e->SetAttribute("disabled",true);else e->RemoveAttribute("disabled");
        }
    };
    const online::CatalogEntry* row=nullptr;
    if(page_) for(const auto& e:page_->items)if(e.revisionId==selected_){row=&e;break;}
    const bool catalogBusy=Busy(catalog_.phase), mapBusy=Busy(fetch_.phase);
    const bool launchBusy=LaunchActive(launch_.phase);
    using Q=account::QueueCommandStatus;
    const bool manualBusy=queue_.commandStatus==Q::Queued||queue_.commandStatus==Q::Running;
    if(launchBusy)queueOpen_=historyOpen_=leaderboardOpen_=profileOpen_=rankingOpen_=reviewOpen_=false;
    const bool historyBusy=Busy(history_.phase)||Busy(leaderboard_.phase)||Busy(profile_.phase)||Busy(ranking_.phase)||Busy(review_.phase);
    const bool allowed=signedIn_&&!catalogBusy&&!mapBusy&&!launchBusy&&!manualBusy&&!queueOpen_&&!historyOpen_&&!profileOpen_&&!rankingOpen_&&!reviewOpen_&&!historyBusy;
    searchEditable_=signedIn_&&!mapBusy&&!launchBusy&&!manualBusy&&!historyBusy&&
        !queueOpen_&&!historyOpen_&&!leaderboardOpen_&&!profileOpen_&&!rankingOpen_&&!reviewOpen_;
    queueEditable_=signedIn_&&!catalogBusy&&!mapBusy&&!launchBusy&&!manualBusy&&!historyBusy&&!queue_.scanning&&!queue_.submitting;
    disable("online-show-maps",manualBusy||historyBusy);
    disable("online-show-queue",!signedIn_||catalogBusy||mapBusy||launchBusy||manualBusy||historyBusy);
    disable("online-show-history",!signedIn_||catalogBusy||mapBusy||launchBusy||manualBusy||historyBusy);
    HistoryDetails();
    LeaderboardDetails(allowed,row&&row->ranked);
    const bool profileAvailable=signedIn_&&!catalogBusy&&!mapBusy&&!launchBusy&&!manualBusy&&!historyBusy;
    ProfileDetails(profileAvailable);
    RankingDetails(profileAvailable);
    text("online-queue-tab-label","QUEUE ("+std::to_string(queue_.pending)+")");
    QueueDetails();
    ReviewDetails(profileAvailable);
    disable("online-show-competition",!allowed||!row);
    disable("online-show-hold",!allowed||!row);
    disable("online-report-map",!allowed||!row);
    disable("online-show-reviews",!profileAvailable);
    std::string catalogStatus;
    if(!signedIn_) catalogStatus="Account unavailable or refreshing";
    else if(catalogBusy) catalogStatus="Loading catalog...";
    else if(catalog_.phase==Phase::Failed||catalog_.phase==Phase::Cancelled) catalogStatus=Status(catalog_.status);
    else if(page_) catalogStatus=page_->items.empty()?"No matching difficulties":
        (page_->publicationId.empty()?"": "SONG SET / ")+std::to_string(page_->items.size())+
        " difficulties"+(page_->next.empty()?" / end":" / more available");
    else catalogStatus="Refresh to load catalog";
    if(page_&&catalog_.installedTarget&&catalog_.phase==Phase::Succeeded){
        const auto& target=*catalog_.installedTarget;
        const auto* match=online::FindInstalledDifficulty(*page_,target,false);
        if(!match)catalogStatus="DIFFICULTY REMOVED / CURRENT SERVER SET";
        else if(page_->publicationId!=target.publicationId)
            catalogStatus=match->cached?"NEW PUBLICATION / ALREADY CACHED":"UPDATE AVAILABLE / CURRENT SERVER SET";
        else catalogStatus="INSTALLED PUBLICATION / SERVER SET";
    }
    if(!searchError_.empty())catalogStatus=searchError_;
    text("online-catalog-status",catalogStatus);
    text("online-filter-status-label",searchStatus_==online::CatalogStatus::All?"ALL STATUS":
        searchStatus_==online::CatalogStatus::Ranked?"RANKED":"UNRANKED");
    text("online-sort-label",searchSort_==online::CatalogSort::Identity?"DEFAULT ORDER":
        searchSort_==online::CatalogSort::StarsAscending?"STARS ↑":"STARS ↓");
    for(const char* id:{"online-search-text","online-search-min","online-search-max","online-search",
        "online-filter-status","online-sort","online-search-reset"})disable(id,!searchEditable_);
    text("online-mapper",row?(row->mapper.empty()?"Mapper not specified":"Mapper: "+row->mapper)+
        " / Publisher: "+row->ownerName:"");
    std::string setMeta;
    if(page_&&!page_->publicationId.empty()){
        setMeta=std::to_string(page_->archiveBytes/1024)+" KiB";
        for(const auto& tag:page_->tags)setMeta+=" / "+tag;
        setMeta=core::utf8::Truncate(setMeta,320);
    }
    text("online-set-meta",setMeta);
    if(auto* slot=document_->GetElementById("online-thumbnail"))
        slot->SetProperty("display",ThumbnailPage()?"block":"none");
    disable("online-view-set",!allowed||!row||(page_&&!page_->publicationId.empty()));
    text("online-title",row?row->title:"Select a difficulty");
    text("online-artist",row?row->artist:"");
    text("online-difficulty",row?row->difficulty:"");
    text("online-meta",row?Stars(row->stars)+" ★ / "+std::to_string(row->keyPresses)+" keys / "+
        std::to_string(row->audioDurationMs/1000)+" s / V"+std::to_string(row->difficultyVersion):"");
    text("online-ranked",row?(row->ranked?"RANKED":"UNRANKED"):"");
    text("online-id",row?row->revisionId:"");
    const bool supported=row&&row->difficultyVersion==core::kChartDifficultyVersion;
    std::string status="PLAY prepares the verified revision";
    if(mapBusy){
        const auto& p=fetch_.progress;
        if(p.phase==online::TransferPhase::Verifying)status="Verifying and installing...";
        else if(p.phase==online::TransferPhase::Downloading&&p.total)
            status="Downloading "+std::to_string(p.received*100/p.total)+"% ("+
                std::to_string(p.received/1024)+" / "+std::to_string(p.total/1024)+" KiB)";
        else status="Resolving immutable revision...";
    }
    else if(fetch_.journalError)status="Download queue unavailable / reopen account";
    else if(fetch_.pending)status="Pending download "+fetch_.revisionId.substr(0,8)+" / "+Status(fetch_.status);
    else if(row&&row->revisionId==fetch_.revisionId&&fetch_.phase==Phase::Succeeded)status="Installed — verified archive";
    else if(row&&row->revisionId==fetch_.revisionId&&(fetch_.phase==Phase::Failed||fetch_.phase==Phase::Cancelled))status=Status(fetch_.status);
    else if(row&&!supported)status="Unsupported difficulty version";
    else if(row&&row->cached)status="Cached locally / integrity checked before play";
    if(!playbackError_.empty())status=playbackError_;
    switch(launch_.phase){
    case LP::QueuedPrepare:case LP::Preparing:status="Preparing verified revision...";break;
    case LP::QueuedIssue:case LP::Issuing:status="Requesting server attempt...";break;
    case LP::Ready:status="Starting game...";break;
    case LP::Retryable:status=std::string(AttemptStatus(launch_.attemptStatus))+" / retry same attempt";break;
    case LP::Failed:status=launch_.preparationStatus!=online::FetchStatus::Success?
        Status(launch_.preparationStatus):AttemptStatus(launch_.attemptStatus);break;
    default:break;
    }
    text("online-install-status",status);
    SyncMods(allowed&&supported,launchBusy);
    text("online-play-label",launch_.phase==LP::Retryable?"RETRY":"PLAY ONLINE");
    text("online-download-label",page_&&catalog_.installedTarget&&page_->publicationId!=catalog_.installedTarget->publicationId?"DOWNLOAD UPDATE":"DOWNLOAD");
    disable("online-play",!(allowed&&supported)&&!(signedIn_&&launch_.phase==LP::Retryable));
    disable("online-cancel-launch",!launchBusy||launch_.phase==LP::Taken);
    disable("online-first",!searchEditable_);
    disable("online-next",!allowed||!page_||page_->next.empty());
    disable("online-cancel-page",!catalogBusy);
    disable("online-download",!allowed||!supported||fetch_.pending||fetch_.journalError);
    disable("online-cancel-map",!mapBusy);
    disable("online-download-retry",!allowed||!fetch_.pending||fetch_.journalError);
    disable("online-download-discard",!allowed||!fetch_.pending||fetch_.journalError);
    if(auto* actions=document_->GetElementById("online-download-recovery"))
        actions->SetProperty("display",fetch_.pending&&!mapBusy?"flex":"none");
    if(auto* rows=document_->GetElementById("online-rows"))
        for(int i=0;i<rows->GetNumChildren();++i)if(auto* e=rows->GetChild(i)){
            e->SetClass("selected",e->GetAttribute<Rml::String>("data-revision","")==selected_);
            if(!allowed)e->SetAttribute("disabled",true);else e->RemoveAttribute("disabled");
        }
}
void NativeCatalogUi::QueueDetails(){
    if(!document_)return;
    const auto display=[&](const char* id,bool visible){
        if(auto* e=document_->GetElementById(id))e->SetProperty("display",visible?"flex":"none");
    };
    display("online-map-panel",!queueOpen_&&!historyOpen_&&!leaderboardOpen_&&!profileOpen_&&!rankingOpen_);display("online-queue-panel",queueOpen_&&!historyOpen_);
    if(!queueOpen_)return;
    const auto text=[&](const char* id,const std::string& v){UpdateRmlText(document_->GetElementById(id),v);};
    const auto disable=[&](const char* id,bool disabled){
        if(auto* e=document_->GetElementById(id)){
            if(disabled)e->SetAttribute("disabled",true);else e->RemoveAttribute("disabled");
        }
    };
    if(queueRows_!=queue_.entries){
        queueRows_=queue_.entries;
        std::string markup;
        if(queueRows_)for(const auto& row:*queueRows_){
            markup+="<button class='online-row' data-action='online-queue-select' data-request='"+
                EscapeRml(row.requestId)+"'><span class='button-label'>"+EscapeRml(
                std::string(QueueStatus(row))+" / "+row.requestId)+"</span></button>";
        }
        if(auto* rows=document_->GetElementById("online-queue-rows"))rows->SetInnerRML(markup);
    }
    const bool present=queueRows_&&std::any_of(queueRows_->begin(),queueRows_->end(),
        [&](const auto& row){return row.requestId==queueSelected_;});
    if(!present){queueSelected_.clear();confirmDiscard_.clear();}
    const bool selected=present&&queueEditable_&&queue_.available;
    if(auto* rows=document_->GetElementById("online-queue-rows"))
        for(int i=0;i<rows->GetNumChildren();++i)if(auto* e=rows->GetChild(i)){
            e->SetClass("selected",e->GetAttribute<Rml::String>("data-request","")==queueSelected_);
            if(queueEditable_)e->RemoveAttribute("disabled");else e->SetAttribute("disabled",true);
        }
    using Q=account::QueueCommandStatus;
    std::string status;
    if(queue_.scanning)status="Reading pending replays...";
    else if(queue_.submitting)status="Processing pending replay...";
    else if(!queue_.available)status="Queue unavailable / refresh";
    else status=std::to_string(queue_.pending)+" pending replays";
    using R=online::AttemptRecoveryStatus;
    switch(queue_.attemptRecovery){
    case R::Clean:break;
    case R::Reconciled:status+=" / ATTEMPT RECOVERED";break;
    case R::Cancelled:status+=" / RECOVERY CANCELLED";break;
    case R::Unauthorized:status+=" / RECOVERY AUTH REQUIRED";break;
    case R::RateLimited:status+=" / RECOVERY SERVER BUSY";break;
    case R::TransportFailed:status+=" / RECOVERY NETWORK ERROR";break;
    case R::InvalidResponse:status+=" / RECOVERY INVALID RESPONSE";break;
    case R::Conflict:status+=" / RECOVERY CONFLICT";break;
    case R::LocalFailure:status+=" / JOURNAL LOCAL ERROR";break;
    case R::Busy:status+=" / JOURNAL IN USE";break;
    }
    if(queue_.commandStatus==Q::Failed)status+=" / LAST ACTION FAILED";
    text("online-queue-status",status);
    text("online-queue-selection",present?queueSelected_:"Select a pending replay");
    const bool confirming=selected&&!confirmDiscard_.empty()&&confirmDiscard_==queueSelected_;
    display("online-queue-confirm",confirming);
    disable("online-queue-refresh",!queueEditable_);
    disable("online-queue-retry",!selected||confirming);
    disable("online-queue-discard",!selected||confirming);
    disable("online-queue-confirm-discard",!confirming);
}
void NativeCatalogUi::LeaderboardDetails(bool allowed,bool ranked){
    const auto disable=[&](const char* id,bool value){
        if(auto* e=document_->GetElementById(id)){
            if(value)e->SetAttribute("disabled",true);else e->RemoveAttribute("disabled");
        }
    };
    const bool busy=Busy(leaderboard_.phase);
    if(auto* e=document_->GetElementById("online-leaderboard-panel"))
        e->SetProperty("display",leaderboardOpen_?"flex":"none");
    disable("online-show-leaderboard",!allowed||selected_.empty()||leaderboardOpen_);
    disable("online-leaderboard-refresh",!allowed||!leaderboardOpen_);
    disable("online-leaderboard-cancel",!busy);
    disable("online-leaderboard-next",!allowed||!leaderboardOpen_||!leaderboard_.page||leaderboard_.page->next.empty());
    disable("online-leaderboard-filter",!allowed||!leaderboardOpen_||core::Assisted(mods_.flags));
    disable("online-leaderboard-all",!allowed||!leaderboardOpen_);
    auto page=leaderboardOpen_&&leaderboard_.revisionId==selected_?leaderboard_.page:nullptr;
    if(leaderboardRows_!=page){
        leaderboardRows_=std::move(page);
        std::string markup;
        std::uint64_t rank=leaderboardRows_&&leaderboardRows_->firstRank?leaderboardRows_->firstRank-1:0;
        if(leaderboardRows_)for(const auto& e:leaderboardRows_->items){
            const auto name="#"+std::to_string(++rank)+"  "+e.displayName+(e.playerId==owner_?" (YOU)":"");
            const auto stats=Stars(e.pp)+(leaderboardRows_->ranked&&e.rankApproved?" PP / ":" MAP POINTS / ")+Stars(e.accuracyPercent)+"% / "+
                std::to_string(e.maxCombo)+"x / "+core::FormatMods(e.ratePercent,e.modFlags);
            markup+="<div class='online-history-row'><button class='online-player-link quiet' data-action='online-player-profile' data-player='"+
                EscapeRml(e.playerId)+"'><span class='button-label'>"+EscapeRml(name)+
                "</span></button><div class='online-history-stats'>"+EscapeRml(stats)+"</div>"+
                "<button class='quiet' data-action='online-watch-board-replay' data-attempt='"+EscapeRml(e.attemptId)+"'><span class='button-label'>WATCH</span></button>"+
                "<button class='quiet' data-action='online-report-board-score' data-attempt='"+EscapeRml(e.attemptId)+"'><span class='button-label'>REPORT</span></button></div>";
        }
        if(auto* rows=document_->GetElementById("online-leaderboard-rows"))rows->SetInnerRML(markup);
        if(auto* scroll=document_->GetElementById("online-leaderboard-scroll"))scroll->SetScrollTop(0);
    }
    if(auto* rows=document_->GetElementById("online-leaderboard-rows"))
        for(int i=0;i<rows->GetNumChildren();++i){
            auto* row=rows->GetChild(i);
            for(int j:{0,2,3})if(auto* button=row->GetChild(j)){
                if(allowed)button->RemoveAttribute("disabled");else button->SetAttribute("disabled",true);
            }
        }
    std::string status="Refresh to load leaderboard";
    if(busy)status="Loading leaderboard...";
    else if(leaderboard_.revisionId==selected_){
        if(leaderboard_.phase==Phase::Failed||leaderboard_.phase==Phase::Cancelled)status=Status(leaderboard_.status);
        else if(leaderboardRows_)status=(leaderboardRows_->ranked?std::string("RANKED / "):std::string("UNRANKED / NO GLOBAL PP / "))+
            (leaderboardRows_->items.empty()?"No public scores yet":
            "#"+std::to_string(leaderboardRows_->firstRank)+"–"+std::to_string(leaderboardRows_->firstRank+leaderboardRows_->items.size()-1)+" / best per player");
        if(leaderboardRows_){
            if(leaderboardRows_->ownRank)status+=" / YOU #"+std::to_string(*leaderboardRows_->ownRank);
            if(leaderboard_.query.ratePercent&&leaderboard_.query.modFlags)
                status+=" / "+core::FormatMods(*leaderboard_.query.ratePercent,*leaderboard_.query.modFlags);
        }
    }else if(!ranked)status="UNRANKED / NO GLOBAL PP / Refresh to load";
    UpdateRmlText(document_->GetElementById("online-leaderboard-status"),status);
}
void NativeCatalogUi::RankingDetails(bool available){
    const auto disable=[&](const char* id,bool value){
        if(auto* e=document_->GetElementById(id)){
            if(value)e->SetAttribute("disabled",true);else e->RemoveAttribute("disabled");
        }
    };
    if(auto* e=document_->GetElementById("online-ranking-panel"))e->SetProperty("display",rankingOpen_?"flex":"none");
    const bool busy=Busy(ranking_.phase);
    disable("online-show-ranking",!available);
    disable("online-ranking-refresh",!available||!rankingOpen_);
    disable("online-ranking-cancel",!busy);
    auto page=rankingOpen_?ranking_.page:nullptr;
    if(rankingRows_!=page){
        rankingRows_=std::move(page);
        std::string markup;
        std::size_t rank=0;
        if(rankingRows_)for(const auto& e:rankingRows_->items){
            const auto name="#"+std::to_string(++rank)+"  "+e.displayName+(e.playerId==owner_?" (YOU)":"");
            const auto stats=Stars(e.totalPp)+" PP / "+std::to_string(e.rankedDifficulties)+" ranked difficulties";
            markup+="<div class='online-history-row'><button class='online-player-link quiet' data-action='online-ranking-profile' data-player='"+
                EscapeRml(e.playerId)+"'><span class='button-label'>"+EscapeRml(name)+
                "</span></button><div class='online-history-stats'>"+EscapeRml(stats)+"</div></div>";
        }
        if(auto* rows=document_->GetElementById("online-ranking-rows"))rows->SetInnerRML(markup);
        if(auto* scroll=document_->GetElementById("online-ranking-scroll"))scroll->SetScrollTop(0);
    }
    if(auto* rows=document_->GetElementById("online-ranking-rows"))
        for(int i=0;i<rows->GetNumChildren();++i){
            auto* button=rows->GetChild(i)->GetChild(0);
            if(button){if(available)button->RemoveAttribute("disabled");else button->SetAttribute("disabled",true);}
        }
    std::string status="Refresh to load global ranking";
    if(busy)status="Loading global ranking...";
    else if(ranking_.phase==Phase::Failed||ranking_.phase==Phase::Cancelled)status=Status(ranking_.status);
    else if(rankingRows_)status=(rankingRows_->items.empty()?std::string("No ranked players yet"):
        "Top "+std::to_string(rankingRows_->items.size())+" / weighted PP V4")+
        " / Snapshot "+rankingRows_->refreshedAt.substr(0,10)+" "+rankingRows_->refreshedAt.substr(11,8)+" UTC";
    UpdateRmlText(document_->GetElementById("online-ranking-status"),status);
}
void NativeCatalogUi::ReviewDetails(bool available){
    if(auto* panel=document_->GetElementById("online-review-panel"))panel->SetProperty("display",reviewOpen_?"flex":"none");
    if(!reviewOpen_)return;
    if(auto* panel=document_->GetElementById("online-details"))panel->SetProperty("display","none");
    if(auto* panel=document_->GetElementById("online-map-panel"))panel->SetProperty("display","none");
    const auto text=[&](const char* id,const std::string& value){UpdateRmlText(document_->GetElementById(id),value);};
    const auto disable=[&](const std::string& id,bool value){
        if(auto* e=document_->GetElementById(id)){if(value)e->SetAttribute("disabled",true);else e->RemoveAttribute("disabled");}
    };
    const bool busy=Busy(review_.phase);
    auto page=reportDraft_?nullptr:review_.page;
    if(reviewRows_!=page){
        reviewRows_=std::move(page);
        if(reviewRows_&&reviewRows_->moderation){
            const auto& rows=reviewRows_->moderation->items;
            if(std::none_of(rows.begin(),rows.end(),[&](const auto& x){return online::ModerationId(x)==reviewSelected_;}))
                reviewSelected_=rows.empty()?std::string{}:online::ModerationId(rows.front());
        }else if(!reviewRows_||std::none_of(reviewRows_->items.begin(),reviewRows_->items.end(),[&](const auto& x){return x.revisionId==reviewSelected_;}))
            reviewSelected_=reviewRows_&&!reviewRows_->items.empty()?reviewRows_->items.front().revisionId:std::string{};
        std::string markup;
        if(reviewRows_)for(const auto& entry:reviewRows_->items){
            markup+="<button class='online-row' data-action='online-review-select' data-revision='"+EscapeRml(entry.revisionId)+
                "'><span class='button-label'>"+EscapeRml(core::utf8::Truncate(entry.status+" / "+entry.title+" / "+entry.difficulty,130))+
                "</span></button>";
        }
        if(reviewRows_&&reviewRows_->moderation)for(const auto& entry:reviewRows_->moderation->items){
            markup+="<button class='online-row' data-action='online-review-select' data-revision='"+EscapeRml(online::ModerationId(entry))+
                "'><span class='button-label'>"+EscapeRml(core::utf8::Truncate(online::ModerationLabel(entry),130))+"</span></button>";
        }
        if(auto* e=document_->GetElementById("online-review-rows"))e->SetInnerRML(markup);
        if(auto* e=document_->GetElementById("online-review-scroll"))e->SetScrollTop(0);
    }
    const online::ReviewState* selected=nullptr;
    if(reviewRows_)for(const auto& entry:reviewRows_->items)if(entry.revisionId==reviewSelected_){selected=&entry;break;}
    if(auto* rows=document_->GetElementById("online-review-rows"))for(int i=0;i<rows->GetNumChildren();++i){
        auto* e=rows->GetChild(i);e->SetClass("selected",e->GetAttribute<Rml::String>("data-revision","")==reviewSelected_);
        if(busy)e->SetAttribute("disabled",true);else e->RemoveAttribute("disabled");
    }
    const online::ModerationEntry* mod=nullptr;
    if(reviewRows_&&reviewRows_->moderation)for(const auto& entry:reviewRows_->moderation->items)
        if(online::ModerationId(entry)==reviewSelected_){mod=&entry;break;}
    text("online-review-selection",mod?online::ModerationDetails(*mod):
        selected?selected->title+" / "+selected->difficulty+" / "+selected->status+" / V"+std::to_string(selected->version):"Select an entry");
    for(const char* action:{"hold","release","suspend","reinstate","resolve","dismiss","publish","approve","revoke","appeal"})
        disable("online-review-"+std::string(action),!available||!mod||!reviewRows_||
            !online::CanDecideModeration(reviewRows_->moderation->kind,*mod,owner_,reviewRows_->capabilities,action));
    for(const char* id:{"online-open-held","online-open-suspended","online-open-cases","online-open-score-review","online-open-own-reports"})
        disable(id,!available);
    for(const char* action:{"submit","withdraw","qualify","rank","love","reject","unrank"})
        disable("online-review-"+std::string(action),!available||!selected||!reviewRows_||
            !online::CanReview(*selected,owner_,reviewRows_->capabilities,action));
    disable("online-review-refresh",!available||reportDraft_||review_.playerId!=owner_);
    disable("online-report-send",!available||!reportDraft_);
    if(auto* send=document_->GetElementById("online-report-send"))send->SetProperty("display",reportDraft_?"block":"none");
    disable("online-review-next",!available||!reviewRows_||!reviewRows_->queue||reviewRows_->next.empty());
    disable("online-review-cancel",!busy);
    std::string status="Open a map competition or the review queue";
    if(busy)status="Checking current review state...";
    else if(review_.conflict)status="State changed / refresh before deciding";
    else if(review_.phase==Phase::Failed||review_.phase==Phase::Cancelled)
        status=std::string(Status(review_.status))+" / refresh; a sent decision may have committed";
    else if(reviewRows_)status=reviewRows_->moderation?
        (reviewRows_->moderation->items.empty()?"No matching moderation entries":"Current moderation state"):
        reviewRows_->queue?(reviewRows_->items.empty()?"No pending reviews":"Current review queue"):"Current competition";
    if(reportDraft_){
        status="Report "+std::string(online::ReportTargetName(reportDraft_->report.target))+" / enter reason and send";
        text("online-review-selection",reportDraft_->report.targetId);
    }
    if(!reviewError_.empty())status=reviewError_;
    text("online-review-status",status);
}
void NativeCatalogUi::ProfileDetails(bool available){
    const auto disable=[&](const char* id,bool value){
        if(auto* e=document_->GetElementById(id)){
            if(value)e->SetAttribute("disabled",true);else e->RemoveAttribute("disabled");
        }
    };
    const auto text=[&](const char* id,const std::string& v){UpdateRmlText(document_->GetElementById(id),v);};
    if(auto* e=document_->GetElementById("online-profile-panel"))e->SetProperty("display",profileOpen_?"flex":"none");
    const bool busy=Busy(profile_.phase);
    disable("online-show-profile",!available);
    disable("online-profile-moderate",!available||!profileOpen_||!profile_.profile||profile_.targetId==owner_);
    disable("online-report-player",!available||!profileOpen_||!profile_.profile||profile_.targetId==owner_);
    disable("online-profile-refresh",!available||!profileOpen_||profileTarget_.empty());
    disable("online-profile-cancel",!busy);
    disable("online-profile-best",!available||!profileOpen_);
    disable("online-profile-history",!available||!profileOpen_);
    disable("online-profile-next",!available||!profileOpen_||!profile_.profile||profile_.profile->next.empty());
    disable("online-profile-back",!available||(!profileFromRanking_&&(!profileFromBoard_||selected_.empty())));
    if(auto* back=document_->GetElementById("online-profile-back"))
        back->SetProperty("display",profileFromBoard_||profileFromRanking_?"block":"none");
    text("online-profile-back-label",profileFromRanking_?"RANKING":"LEADERBOARD");
    auto profile=profileOpen_&&profile_.targetId==profileTarget_?profile_.profile:nullptr;
    if(profileRows_!=profile){
        profileRows_=std::move(profile);
        std::string markup;
        if(profileRows_)for(const auto& e:profileRows_->items){
            const auto title=core::utf8::Truncate(e.artist+" / "+e.title+" / "+e.difficulty,160);
            const auto stats=Stars(e.pp)+(profileRows_->history?" MAP POINTS / ":" PP / ")+Stars(e.accuracyPercent)+"% / "+
                std::to_string(e.maxCombo)+"x / "+core::FormatMods(e.ratePercent,e.modFlags);
            markup+="<div class='online-history-row'><div class='online-history-title'>"+EscapeRml(title)+
                "</div><div class='online-history-stats'>"+EscapeRml(stats)+"</div>"+
                "<button class='quiet' data-action='online-watch-profile-replay' data-attempt='"+EscapeRml(e.attemptId)+"'><span class='button-label'>WATCH</span></button>"+
                "<button class='quiet' data-action='online-report-profile-score' data-attempt='"+EscapeRml(e.attemptId)+"'><span class='button-label'>REPORT</span></button></div>";
        }
        if(auto* e=document_->GetElementById("online-profile-rows"))e->SetInnerRML(markup);
        if(auto* e=document_->GetElementById("online-profile-scroll"))e->SetScrollTop(0);
    }
    if(auto* rows=document_->GetElementById("online-profile-rows"))
        for(int i=0;i<rows->GetNumChildren();++i)
            for(int j:{2,3})if(auto* button=rows->GetChild(i)->GetChild(j)){
                if(available)button->RemoveAttribute("disabled");else button->SetAttribute("disabled",true);
            }
    text("online-profile-name",profileRows_?profileRows_->displayName+(profileTarget_==owner_?" (YOU)":""):"Player profile");
    text("online-profile-meta",profileRows_?"Joined "+profileRows_->createdAt.substr(0,10)+" / "+
        std::to_string(profileRows_->rankedRevisions)+" ranked revisions / "+
        (profileRows_->rank?"#"+std::to_string(*profileRows_->rank):std::string("UNRANKED"))+
        " / "+Stars(profileRows_->totalPp)+" PP":"");
    std::string status="Refresh to load profile";
    if(busy)status="Loading player profile...";
    else if(profile_.targetId==profileTarget_){
        if(profile_.phase==Phase::Failed||profile_.phase==Phase::Cancelled)status=Status(profile_.status);
        else if(profileRows_)status=profileRows_->history?
            (profileRows_->items.empty()?"No public scores on this page":"Public score history / current formula"):
            (profileRows_->items.empty()?"No rank-approved scores yet":"Best ranked results / PP V4");
    }
    text("online-profile-status",status);
}
void NativeCatalogUi::HistoryDetails(){
    if(!document_)return;
    if(auto* e=document_->GetElementById("online-history-panel"))e->SetProperty("display",historyOpen_?"flex":"none");
    if(auto* e=document_->GetElementById("online-details"))e->SetProperty("display",historyOpen_||profileOpen_||rankingOpen_?"none":"flex");
    if(!historyOpen_)return;
    const bool busy=Busy(history_.phase);
    const auto disable=[&](const char* id,bool value){
        if(auto* e=document_->GetElementById(id)){
            if(value)e->SetAttribute("disabled",true);else e->RemoveAttribute("disabled");
        }
    };
    if(historyRows_!=history_.page){
        historyRows_=history_.page;
        std::string markup;
        if(historyRows_)for(const auto& r:historyRows_->items){
            const auto title=core::utf8::Truncate(r.title+" / "+r.difficulty,120);
            const auto stats=Stars(r.pp)+" PP  /  "+Stars(r.accuracyPercent)+"%  /  "+
                std::to_string(r.maxCombo)+"x / "+core::FormatMods(r.ratePercent,r.modFlags);
            markup+="<div class='online-history-row'><div class='online-history-title'>"+EscapeRml(title)+
                "</div><div class='online-history-stats'>"+EscapeRml(stats)+
                "</div><div class='meta'>"+EscapeRml(std::string(r.rankApproved?"RANK APPROVED":"VERIFIED / UNRANKED")+
                " / PP V"+std::to_string(r.performanceVersion)+" / "+r.verifiedAt.substr(0,10))+"</div></div>";
        }
        if(auto* e=document_->GetElementById("online-history-rows"))e->SetInnerRML(markup);
        if(auto* e=document_->GetElementById("online-history-scroll"))e->SetScrollTop(0);
    }
    std::string status;
    if(!signedIn_)status="Account unavailable or refreshing";
    else if(busy)status="Loading verified scores...";
    else if(history_.phase==Phase::Failed||history_.phase==Phase::Cancelled)status=Status(history_.status);
    else if(historyRows_)status=historyRows_->items.empty()?"No verified scores yet":
        std::to_string(historyRows_->items.size())+" verified scores / best first";
    else status="Refresh to load verified scores";
    UpdateRmlText(document_->GetElementById("online-history-status"),status);
    disable("online-history-first",!signedIn_||busy);
    disable("online-history-next",!signedIn_||busy||!historyRows_||historyRows_->next.empty());
    disable("online-history-cancel",!busy);
}
bool NativeCatalogUi::ClickQueue(Rml::Element* target,std::string_view action){
    if(action=="online-show-queue"||action=="online-show-maps"){
        historyOpen_=leaderboardOpen_=profileOpen_=profileFromBoard_=rankingOpen_=profileFromRanking_=false;queueOpen_=action=="online-show-queue";confirmDiscard_.clear();Details();return true;
    }
    if(action.substr(0,13)!="online-queue-")return false;
    if(!queueOpen_||!queueEditable_)return true;
    if(action=="online-queue-select"){
        const auto id=target->GetAttribute<Rml::String>("data-request","");
        if(queueRows_&&std::any_of(queueRows_->begin(),queueRows_->end(),[&](const auto& row){return row.requestId==id;})){
            queueSelected_=id;confirmDiscard_.clear();QueueDetails();
        }
        return true;
    }
    if(action=="online-queue-discard"){confirmDiscard_=queueSelected_;QueueDetails();return true;}
    if(action=="online-queue-cancel-discard"){confirmDiscard_.clear();QueueDetails();return true;}
    CatalogAction command=CatalogAction::None;
    if(action=="online-queue-refresh")command=CatalogAction::QueueRefresh;
    else if(action=="online-queue-retry"&&!queueSelected_.empty())command=CatalogAction::QueueRetry;
    else if(action=="online-queue-confirm-discard"&&!queueSelected_.empty()&&confirmDiscard_==queueSelected_)
        command=CatalogAction::QueueDiscard;
    if(command!=CatalogAction::None){
        pending_={};pending_.action=command;pending_.queueRevision=queue_.revision;
        if(command!=CatalogAction::QueueRefresh)pending_.revisionId=queueSelected_;
        confirmDiscard_.clear();QueueDetails();
    }
    return true;
}
void NativeCatalogUi::SyncMods(bool editable,bool frozen) {
    modsEditable_=editable;
    const int rate=frozen?launch_.ratePercent:mods_.RatePercent();
    const auto flags=frozen?launch_.flags:mods_.flags;
    const auto control=[&](const std::string& id,bool active,bool enabled){
        if(auto* element=document_->GetElementById(id)){
            element->SetClass("selected",active);
            if(enabled)element->RemoveAttribute("disabled");
            else element->SetAttribute("disabled",true);
        }
    };
    UpdateRmlText(document_->GetElementById("online-mod-summary"),core::FormatMods(rate,flags));
    UpdateRmlText(document_->GetElementById("online-rate-value"),std::to_string(rate)+"%");
    control("online-rate-ht",rate<100,editable);
    control("online-rate-nm",rate==100,editable);
    control("online-rate-dt",rate>100,editable);
    control("online-rate-less",false,editable&&rate>50);
    control("online-rate-more",false,editable&&rate<150);
    for(const auto& mod:core::kPlayModDefinitions)
        if(!core::Assisted(core::ModBit(mod.mod)))
            control("online-mod-"+std::string(mod.id),core::HasMod(flags,mod.mod),editable);
    control("online-mod-reset",false,editable&&(flags!=0||rate!=100));
}
bool NativeCatalogUi::ClickMod(Rml::Element* target,std::string_view action){
    const bool modifier=action=="online-toggle-mod";
    const bool rate=action=="online-rate-ht"||action=="online-rate-nm"||action=="online-rate-dt"||
        action=="online-rate-less"||action=="online-rate-more";
    const bool reset=action=="online-mod-reset";
    if(!modifier&&!rate&&!reset)return false;
    if(!modsEditable_)return true;
    if(modifier){
        const auto id=target->GetAttribute<Rml::String>("data-mod","");
        for(const auto& mod:core::kPlayModDefinitions)
            if(id==mod.id&&!core::Assisted(core::ModBit(mod.mod))){
                mods_.Toggle(mod.mod);break;
            }
    }else if(reset)mods_={};
    else if(action=="online-rate-ht")mods_.rateMod=core::RateMod::HalfTime;
    else if(action=="online-rate-nm")mods_.SetRatePercent(100);
    else if(action=="online-rate-dt")mods_.rateMod=core::RateMod::DoubleTime;
    else mods_.SetRatePercent(mods_.RatePercent()+(action=="online-rate-less"?-1:1));
    SyncMods(true,false);
    return true;
}
void NativeCatalogUi::Click(Rml::Element* target) {
    while(target&&!target->HasAttribute("data-action"))target=target->GetParentNode();
    if(!target||target->HasAttribute("disabled")||pending_.action!=CatalogAction::None)return;
    const auto action=target->GetAttribute<Rml::String>("data-action","");
    if(action=="online-report-map"||action=="online-report-player"||action=="online-report-board-score"||action=="online-report-profile-score"){
        CatalogCommand draft;draft.action=CatalogAction::Report;
        using T=online::ReportTarget;
        if(action=="online-report-map"){
            if(!page_||selected_.empty()||std::none_of(page_->items.begin(),page_->items.end(),[&](const auto& e){return e.revisionId==selected_;}))return;
            draft.report.target=T::Revision;draft.report.targetId=selected_;draft.pageRevision=catalog_.revision;
        }else if(action=="online-report-player"){
            if(!profileOpen_||!profileRows_||profileRows_->id!=profileTarget_)return;
            draft.report.target=T::Player;draft.report.targetId=profileTarget_;draft.pageRevision=profile_.revision;
        }else{
            const auto id=target->GetAttribute<Rml::String>("data-attempt","");
            const bool profile=action=="online-report-profile-score";
            if(profile){
                if(!profileOpen_||!profileRows_||std::none_of(profileRows_->items.begin(),profileRows_->items.end(),[&](const auto& e){return e.attemptId==id;}))return;
            }else if(!leaderboardOpen_||!leaderboardRows_||std::none_of(leaderboardRows_->items.begin(),leaderboardRows_->items.end(),[&](const auto& e){return e.attemptId==id;}))return;
            draft.report.target=T::Score;draft.report.targetId=id;draft.pageRevision=profile?profile_.revision:leaderboard_.revision;
            draft.replayFromProfile=profile;
        }
        reportDraft_=std::move(draft);reviewOpen_=true;queueOpen_=historyOpen_=leaderboardOpen_=profileOpen_=rankingOpen_=false;
        reviewSelected_.clear();reviewError_.clear();
        if(auto* field=dynamic_cast<Rml::ElementFormControlInput*>(document_->GetElementById("online-review-reason")))field->SetValue("");
        Details();return;
    }
    if(action=="online-report-send"){
        if(!reportDraft_)return;
        auto* field=dynamic_cast<Rml::ElementFormControlInput*>(document_->GetElementById("online-review-reason"));
        reportDraft_->report.reason=field?field->GetValue():Rml::String{};
        if(!online::ValidReportSubmission(reportDraft_->report)){reviewError_="Enter a valid reason";Details();return;}
        pending_=std::move(*reportDraft_);reportDraft_.reset();reviewError_.clear();
        if(field)field->SetValue("");return;
    }
    if(action=="online-show-hold"||action=="online-profile-moderate"||action=="online-open-held"||
        action=="online-open-suspended"||action=="online-open-cases"||action=="online-open-score-review"||action=="online-open-own-reports"){
        reportDraft_.reset();
        pending_.action=CatalogAction::Moderation;
        using K=online::ModerationKind;
        pending_.moderationKind=(action=="online-profile-moderate"||action=="online-open-suspended")?K::Account:
            action=="online-open-cases"?K::Report:action=="online-open-score-review"?K::Score:
            action=="online-open-own-reports"?K::OwnReport:K::Set;
        if(action=="online-show-hold"){
            if(!page_) {pending_={};return;}
            const auto row=std::find_if(page_->items.begin(),page_->items.end(),[&](const auto& e){return e.revisionId==selected_;});
            if(row==page_->items.end()){pending_={};return;}
            pending_.revisionId=row->setId;pending_.pageRevision=catalog_.revision;
        }else if(action=="online-profile-moderate"){
            if(!profile_.profile||profile_.targetId!=profileTarget_){pending_={};return;}
            pending_.revisionId=profileTarget_;pending_.pageRevision=profile_.revision;
        }
        reviewOpen_=true;queueOpen_=historyOpen_=leaderboardOpen_=profileOpen_=rankingOpen_=false;
        reviewSelected_.clear();reviewError_.clear();Details();return;
    }
    if(action=="online-show-competition"||action=="online-show-reviews"){
        reportDraft_.reset();
        if(action=="online-show-competition"&&selected_.empty())return;
        reviewOpen_=true;queueOpen_=historyOpen_=leaderboardOpen_=profileOpen_=rankingOpen_=false;
        reviewSelected_.clear();reviewError_.clear();Details();
        pending_.action=action=="online-show-competition"?CatalogAction::Competition:CatalogAction::ReviewQueue;
        pending_.revisionId=selected_;pending_.pageRevision=catalog_.revision;return;
    }
    if(action=="online-review-refresh"||action=="online-review-next"||action=="online-review-cancel"){
        if(!reviewOpen_)return;
        reviewError_.clear();pending_.pageRevision=review_.revision;
        pending_.action=action=="online-review-refresh"?CatalogAction::ReviewRefresh:
            action=="online-review-next"?CatalogAction::ReviewNext:CatalogAction::ReviewCancel;return;
    }
    if(action=="online-review-select"){
        const auto id=target->GetAttribute<Rml::String>("data-revision","");
        if(reviewOpen_&&reviewRows_&&(std::any_of(reviewRows_->items.begin(),reviewRows_->items.end(),
            [&](const auto& row){return row.revisionId==id;})||
            (reviewRows_->moderation&&std::any_of(reviewRows_->moderation->items.begin(),reviewRows_->moderation->items.end(),
                [&](const auto& row){return online::ModerationId(row)==id;})))){
            reviewSelected_=id;reviewError_.clear();Details();
        }
        return;
    }
    if(action.compare(0,14,"online-review-")==0){
        if(!reviewOpen_||!reviewRows_)return;
        const auto operation=action.substr(14);
        const auto found=std::find_if(reviewRows_->items.begin(),reviewRows_->items.end(),
            [&](const auto& row){return row.revisionId==reviewSelected_;});
        auto* field=dynamic_cast<Rml::ElementFormControlInput*>(document_->GetElementById("online-review-reason"));
        const auto reason=field?field->GetValue():Rml::String{};
        if(reviewRows_->moderation){
            const auto& rows=reviewRows_->moderation->items;
            const auto entry=std::find_if(rows.begin(),rows.end(),[&](const auto& row){return online::ModerationId(row)==reviewSelected_;});
            if(entry==rows.end()||!online::CanDecideModeration(reviewRows_->moderation->kind,*entry,owner_,reviewRows_->capabilities,operation))return;
        }else if(found==reviewRows_->items.end()||!online::CanReview(*found,owner_,reviewRows_->capabilities,operation))return;
        if(!online::ValidReviewReason(reason)){reviewError_="Enter a reason (1–256 characters, no surrounding whitespace)";Details();return;}
        reviewError_.clear();
        pending_.action=CatalogAction::ReviewDecision;pending_.pageRevision=review_.revision;
        pending_.revisionId=reviewSelected_;pending_.reviewOperation=operation;pending_.reviewReason=reason;
        if(field)field->SetValue("");return;
    }
    if(reviewOpen_&&(action=="online-show-maps"||action=="online-show-queue"||action=="online-show-history"||
        action=="online-show-ranking"||action=="online-show-profile")){reviewOpen_=false;reportDraft_.reset();}
    if(action=="online-watch-board-replay"||action=="online-watch-profile-replay"){
        const bool profile=action=="online-watch-profile-replay";
        const auto id=target->GetAttribute<Rml::String>("data-attempt","");
        if(!online::PublicScorePath(id))return;
        if(profile){
            if(!profileOpen_||!profileRows_||std::none_of(profileRows_->items.begin(),profileRows_->items.end(),
                [&](const auto& score){return score.attemptId==id;}))return;
        }else if(!leaderboardOpen_||!leaderboardRows_||std::none_of(leaderboardRows_->items.begin(),leaderboardRows_->items.end(),
            [&](const auto& score){return score.attemptId==id;}))return;
        pending_.action=CatalogAction::WatchPublicReplay;pending_.revisionId=id;
        pending_.pageRevision=profile?profile_.revision:leaderboard_.revision;
        pending_.replayFromProfile=profile;
        return;
    }
    if(action=="online-show-history"){
        historyOpen_=true;queueOpen_=leaderboardOpen_=profileOpen_=profileFromBoard_=rankingOpen_=profileFromRanking_=false;confirmDiscard_.clear();Details();
        pending_.action=CatalogAction::HistoryFirst;return;
    }
    if(action=="online-history-first"||action=="online-history-next"||action=="online-history-cancel"){
        if(historyOpen_)pending_.action=action=="online-history-first"?CatalogAction::HistoryFirst:
            action=="online-history-next"?CatalogAction::HistoryNext:CatalogAction::HistoryCancel;
        return;
    }
    if(action=="online-show-ranking"||action=="online-ranking-refresh"){
        if(action=="online-ranking-refresh"&&!rankingOpen_)return;
        rankingOpen_=true;queueOpen_=historyOpen_=leaderboardOpen_=profileOpen_=profileFromBoard_=profileFromRanking_=false;
        confirmDiscard_.clear();Details();pending_.action=CatalogAction::Ranking;return;
    }
    if(action=="online-ranking-cancel"){
        if(rankingOpen_)pending_.action=CatalogAction::RankingCancel;
        return;
    }
    if(action=="online-show-profile"||action=="online-player-profile"||action=="online-ranking-profile"||action=="online-profile-refresh"||action=="online-profile-best"||action=="online-profile-history"||action=="online-profile-next"){
        std::string id=profileTarget_;
        if(action=="online-show-profile"){id=owner_;profileFromBoard_=profileFromRanking_=false;}
        else if(action=="online-player-profile"){
            if(!leaderboardOpen_||!leaderboardRows_)return;
            id=target->GetAttribute<Rml::String>("data-player","");
            if(std::none_of(leaderboardRows_->items.begin(),leaderboardRows_->items.end(),
                [&](const auto& row){return row.playerId==id;}))return;
            profileFromBoard_=true;profileFromRanking_=false;
        }else if(action=="online-ranking-profile"){
            if(!rankingOpen_||!rankingRows_)return;
            id=target->GetAttribute<Rml::String>("data-player","");
            if(std::none_of(rankingRows_->items.begin(),rankingRows_->items.end(),
                [&](const auto& row){return row.playerId==id;}))return;
            profileFromRanking_=true;profileFromBoard_=false;
        }else if(!profileOpen_)return;
        if(!online::ProfilePath(id))return;
        profileTarget_=std::move(id);profileOpen_=true;
        queueOpen_=historyOpen_=leaderboardOpen_=rankingOpen_=false;confirmDiscard_.clear();Details();
        pending_.action=CatalogAction::Profile;pending_.revisionId=profileTarget_;
        pending_.profileHistory=action=="online-profile-history"||action=="online-profile-next"||
            (action=="online-profile-refresh"&&profile_.query.history);
        if(action=="online-profile-next")pending_.profileNextRevision=profile_.revision;
        return;
    }
    if(action=="online-profile-cancel"){
        if(profileOpen_)pending_.action=CatalogAction::ProfileCancel;
        return;
    }
    if(action=="online-profile-back"){
        if(profileOpen_&&profileFromRanking_){
            profileOpen_=profileFromRanking_=false;rankingOpen_=true;Details();
        }else if(profileOpen_&&profileFromBoard_&&!selected_.empty()){
            profileOpen_=profileFromBoard_=false;leaderboardOpen_=true;Details();
        }
        return;
    }
    if(action=="online-show-leaderboard"||action=="online-leaderboard-refresh"||
        action=="online-leaderboard-next"||action=="online-leaderboard-filter"||action=="online-leaderboard-all"){
        if(selected_.empty()||!page_)return;
        leaderboardOpen_=true;queueOpen_=historyOpen_=profileOpen_=profileFromBoard_=rankingOpen_=profileFromRanking_=false;Details();
        const auto row=std::find_if(page_->items.begin(),page_->items.end(),[&](const auto& e){return e.revisionId==selected_;});
        if(row!=page_->items.end()){
            pending_.action=CatalogAction::Leaderboard;pending_.revisionId=selected_;pending_.pageRevision=catalog_.revision;
            if(action=="online-leaderboard-next")pending_.leaderboardNextRevision=leaderboard_.revision;
            else if(action=="online-leaderboard-refresh"&&leaderboard_.revisionId==selected_){
                pending_.leaderboardQuery=leaderboard_.query;pending_.leaderboardQuery.after.clear();
            }else if(action=="online-leaderboard-filter"){
                pending_.leaderboardQuery.ratePercent=mods_.RatePercent();pending_.leaderboardQuery.modFlags=mods_.flags;
            }
        }
        return;
    }
    if(action=="online-leaderboard-cancel"){
        if(leaderboardOpen_)pending_.action=CatalogAction::LeaderboardCancel;
        return;
    }
    if(ClickQueue(target,action)||ClickMod(target,action))return;
    if(action=="online-search"||action=="online-first"){Search();return;}
    if(action=="online-search-reset"){if(searchEditable_){ResetSearch();Search();}return;}
    if(action=="online-filter-status"){
        if(searchEditable_){
            searchStatus_=searchStatus_==online::CatalogStatus::All?online::CatalogStatus::Ranked:
                searchStatus_==online::CatalogStatus::Ranked?online::CatalogStatus::Unranked:online::CatalogStatus::All;
            Search();
        }
        return;
    }
    if(action=="online-sort"){
        if(searchEditable_){
            searchSort_=searchSort_==online::CatalogSort::Identity?online::CatalogSort::StarsAscending:
                searchSort_==online::CatalogSort::StarsAscending?online::CatalogSort::StarsDescending:online::CatalogSort::Identity;
            Search();
        }
        return;
    }
    if(action=="online-download-retry"||action=="online-download-discard"){
        pending_.action=action=="online-download-retry"?CatalogAction::RetryDownload:CatalogAction::DiscardDownload;
        pending_.downloadRevision=fetch_.revision;
        return;
    }
    if(action=="online-view-set"){
        if(page_){
            const auto row=std::find_if(page_->items.begin(),page_->items.end(),[&](const auto& e){return e.revisionId==selected_;});
            if(row!=page_->items.end()){
                pending_.action=CatalogAction::SetDetail;pending_.pageRevision=catalog_.revision;
                pending_.query.detailSet=row->setId;searchError_.clear();
            }
        }
        return;
    }
    if(action=="online-select"){
        const auto id=target->GetAttribute<Rml::String>("data-revision","");
        if(page_&&std::any_of(page_->items.begin(),page_->items.end(),[&](const auto& e){return e.revisionId==id;})){
            selected_=id;Details();
        }
        return;
    }
    CatalogAction type=CatalogAction::None;
    if(action=="online-next")type=CatalogAction::Next;
    else if(action=="online-cancel-page")type=CatalogAction::CancelPage;
    else if(action=="online-download"&&!selected_.empty())type=CatalogAction::Download;
    else if(action=="online-cancel-map")type=CatalogAction::CancelMap;
    else if(action=="online-play")type=launch_.phase==LP::Retryable?CatalogAction::RetryLaunch:CatalogAction::Play;
    else if(action=="online-cancel-launch")type=CatalogAction::CancelLaunch;
    const bool retry=type==CatalogAction::RetryLaunch;
    pending_={type,selected_,catalog_.revision,launch_.revision,
        retry?launch_.ratePercent:mods_.RatePercent(),retry?launch_.flags:mods_.flags};
}
CatalogCommand NativeCatalogUi::TakeCommand(){
    auto result=std::move(pending_);pending_={};return result;
}
}
