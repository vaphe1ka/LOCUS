#include "app/editor_publication.h"
#include "app/song_library.h"
#include <system_error>

namespace locus::app {
namespace fs=std::filesystem;
using namespace std::chrono_literals;
using Clock=std::chrono::steady_clock;
using Phase=account::MapFetchPhase;
using State=online::PublicationState;
using Status=online::PublicationStatus;
namespace {
bool SignedIn(const account::SessionView& session) {
    return session.phase==account::SessionPhase::SignedIn&&session.player.has_value();
}
const char* ErrorText(Status status) {
    switch(status){
    case Status::Unavailable:return "UPLOAD UNAVAILABLE - CHECK SERVER CONFIGURATION";
    case Status::Unauthorized:return "AUTHORIZATION FAILED";
    case Status::Conflict:return "REQUEST CONFLICT";
    case Status::RateLimited:return "SERVER QUOTA / TRY AGAIN";
    case Status::InvalidResponse:return "INVALID SERVER RESPONSE";
    case Status::LocalFailure:return "LOCAL ARCHIVE ERROR";
    case Status::InvalidRequest:return "INVALID REQUEST";
    case Status::Cancelled:return "REQUEST CANCELLED";
    default:return "NETWORK ERROR - STATUS UNKNOWN";
    }
}
}
void EditorPublication::Reset(std::string owner){
    owner_=std::move(owner);pending_.reset();loaded_=false;submitted_=false;
    enabled_=false;manualRetry_=false;next_={};button_="PUBLISH";
    status_=owner_.empty()?"SIGN IN FROM HOME TO PUBLISH":"CHECKING PUBLICATION QUEUE";
}
void EditorPublication::Load(){
    try{
        work_=std::async(std::launch::async,[data=data_,origin=origin_,owner=owner_]{
            Outcome out;out.owner=owner;
            try{out.ok=online::LoadPublication(data,origin,owner,out.pending,out.error);}
            catch(...){out.error="Cannot read publication queue.";}
            return out;
        });
        enabled_=false;status_="CHECKING PUBLICATION QUEUE";
    }catch(...){status_="CANNOT START QUEUE RECOVERY";enabled_=true;button_="RETRY";}
}
void EditorPublication::ChangePause(bool paused){
    if(!pending_||work_.valid())return;
    try{
        work_=std::async(std::launch::async,[data=data_,origin=origin_,p=*pending_,paused]() mutable{
            Outcome out;out.owner=p.draft.playerId;out.kind=paused?Work::Pause:Work::Resume;
            try{out.ok=online::SetPublicationPaused(data,origin,p,paused,out.error);}
            catch(...){out.error="Cannot change publication queue state.";}
            if(out.ok){p.paused=paused;out.pending=std::move(p);}
            return out;
        });
        enabled_=false;status_=paused?"PAUSING PUBLICATION":"RESUMING PUBLICATION";
    }catch(...){status_="CANNOT CHANGE PUBLICATION STATE";}
}
void EditorPublication::Retire(const online::PublicationReceipt& receipt){
    try{
        work_=std::async(std::launch::async,[data=data_,origin=origin_,p=*pending_,receipt]{
            Outcome out;out.owner=p.draft.playerId;out.kind=Work::Retire;
            try{out.ok=online::RetirePublication(data,origin,p,receipt,out.error);}
            catch(...){out.error="Cannot retire publication.";}
            return out;
        });
        enabled_=false;
    }catch(...){status_="CANNOT FINALIZE PUBLICATION";manualRetry_=true;enabled_=true;button_="RETRY";}
}
void EditorPublication::Click(account::SessionManager* account,const fs::path& root,
    const fs::path& folder,const std::string& setId,const std::string& title) {
    if(!account||!enabled_||work_.valid())return;
    const auto session=account->Snapshot();
    if(!SignedIn(session)||owner_!=session.player->id)return;
    if(!loaded_){Load();return;}
    if(pending_){
        if(pending_->paused){ChangePause(false);return;}
        if(!manualRetry_){ChangePause(true);return;}
        manualRetry_=false;next_={};enabled_=false;
        const auto view=account->PublicationSnapshot();
        if(submitted_&&view.playerId==owner_&&view.request.requestId==pending_->request.requestId&&
            !(view.receipt&&online::PublicationTerminal(view.receipt->state))){
            if(!account->RefreshPublication(view.revision,true)){
                manualRetry_=true;enabled_=true;
            }
        }
        return;
    }
#ifdef _WIN32
    if(!online::OwnerSetPath(setId)||folder.empty())return;
    const auto current=account->OwnerSetSnapshot();
    if(current.phase!=Phase::Succeeded||current.playerId!=owner_||current.authoringId!=setId){
        status_="WAIT FOR CURRENT PUBLICATION CHECK";identityNext_={};return;
    }
    const auto id=net::GenerateRequestId();
    if(!id){status_="CANNOT CREATE PUBLICATION ID";return;}
    online::PublicationDraft draft{owner_,setId,title,{},{}};
    if(current.entry){
        if(current.entry->visibility!="published"){status_="RESTORE ONLINE SET BEFORE UPDATING";return;}
        draft.setId=current.entry->setId;draft.basePublicationId=current.entry->publicationId;
    }
    try{
        work_=std::async(std::launch::async,[data=data_,origin=origin_,root,folder,draft,id=*id]{
            Outcome out;out.owner=draft.playerId;out.kind=Work::Stage;
            online::PendingPublication p;
            try{
                out.ok=online::StagePublication(data,origin,draft,id,[&](const auto& archive,std::string& error){
                    return ExportSavedSongSet(root,folder,draft.authoringId,archive,error,true);
                },p,out.error);
            }catch(...){out.error="Cannot prepare publication.";}
            if(out.ok)out.pending=std::move(p);
            return out;
        });
        enabled_=false;status_=title+" / PREPARING SAVED MAP";
    }catch(...){status_="CANNOT START PUBLICATION";}
#else
    (void)root;(void)folder;(void)setId;(void)title;
#endif
}
bool EditorPublication::ChangeVisibility(account::SessionManager* account,std::uint64_t revision,bool withdraw){
    if(!account||pending_||work_.valid()||!loaded_||!visibilityEnabled_||revision!=visibilityRevision_)return false;
    if(!account->BeginSetVisibility(revision,withdraw))return false;
    identityPending_=true;visibilityChanging_=true;visibilityEnabled_=false;enabled_=false;
    identityStatus_=withdraw?"WITHDRAWING ONLINE SET":"RESTORING ONLINE SET";
    return true;
}
void EditorPublication::ObserveSet(account::SessionManager* account,std::string_view id) {
    visibilityEnabled_=false;visibilityRevision_=0;
    if(!account||id.empty()){
        if(account&&!identityTarget_.empty())account->CancelOwnerSet();
        identityOwner_.clear();identityTarget_.clear();identityStatus_.clear();
        identityPending_=false;visibilityChanging_=false;identityNext_={};return;
    }
    const auto session=account->Snapshot();
    const auto owner=session.player?session.player->id:std::string{};
    if(owner!=identityOwner_||id!=identityTarget_){
        account->CancelOwnerSet();identityOwner_=owner;identityTarget_=std::string(id);
        identityPending_=false;visibilityChanging_=false;identityNext_={};identityStatus_.clear();
    }
    if(!SignedIn(session))return;
    if(identityPending_){
        const auto view=account->OwnerSetSnapshot();
        if(view.playerId!=owner||view.authoringId!=id){
            identityPending_=false;visibilityChanging_=false;identityNext_={};return;
        }
        if(view.phase==Phase::Queued||view.phase==Phase::Running)return;
        identityPending_=false;
        if(view.phase==Phase::Succeeded){
            identityStatus_=view.entry?(view.entry->visibility=="published"?"ONLINE SET ":
                view.entry->visibility=="withdrawn"?"WITHDRAWN SET ":"HELD SET ")+view.entry->setId.substr(0,8)+" / PUB "+view.entry->publicationId.substr(0,8):
                "NO CURRENT ONLINE PUBLICATION";
            identityNext_=Clock::now()+30s;
        }else{
            identityStatus_=visibilityChanging_?"VISIBILITY CHANGE UNCONFIRMED - CHECKING SERVER":
                "ONLINE PUBLICATION IDENTITY UNAVAILABLE";
            identityNext_=Clock::now()+(visibilityChanging_?1s:15s);
        }
        visibilityChanging_=false;
    }
    if(!identityPending_&&Clock::now()>=identityNext_){
        identityNext_=Clock::now()+1s;
        if(account->BeginOwnerSet(id)){
            identityPending_=true;
            if(identityStatus_.empty())identityStatus_="CHECKING ONLINE PUBLICATION";
        }
    }
    const auto view=account->OwnerSetSnapshot();
    if(!identityPending_&&view.phase==Phase::Succeeded&&view.playerId==owner&&view.authoringId==id&&view.entry){
        visibilityButton_=view.entry->visibility=="withdrawn"?"RESTORE ONLINE":"WITHDRAW ONLINE";
        visibilityRevision_=view.revision;
        visibilityEnabled_=loaded_&&!pending_&&!work_.valid()&&
            (view.entry->visibility=="published"||view.entry->visibility=="withdrawn");
    }
}
void EditorPublication::Tick(account::SessionManager* account) {
    if(!account){enabled_=false;status_="ONLINE DISABLED";return;}
    const auto session=account->Snapshot();
    const auto owner=session.player?session.player->id:std::string{};
    const bool signedIn=SignedIn(session);
    if(owner!=owner_)Reset(owner);
    if(work_.valid()){
        if(work_.wait_for(0s)!=std::future_status::ready)return;
        auto out=work_.get();
        if(out.owner!=owner_||owner_.empty())return;
        if(!out.ok){
            status_="PUBLICATION QUEUE: "+out.error;
            if(out.kind==Work::Load||out.kind==Work::Stage){loaded_=false;enabled_=signedIn;button_="RETRY";}
            else{manualRetry_=true;enabled_=signedIn;button_="RETRY";}
            return;
        }
        if(out.kind==Work::Retire){
            pending_.reset();submitted_=false;manualRetry_=false;button_="PUBLISH";identityNext_={};
        }else{
            pending_=std::move(out.pending);loaded_=true;manualRetry_=false;next_={};
            if(out.kind==Work::Load||out.kind==Work::Stage){submitted_=false;status_=pending_?"RECOVERED PUBLICATION":"READY TO PUBLISH";}
            if(out.kind==Work::Pause&&submitted_){
                const auto view=account->PublicationSnapshot();
                if(view.playerId==owner_&&pending_&&view.request.requestId==pending_->request.requestId)
                    account->CancelPublication(view.revision);
            }
            if(out.kind==Work::Resume&&submitted_){
                const auto view=account->PublicationSnapshot();
                if(view.playerId==owner_&&pending_&&view.request.requestId==pending_->request.requestId&&
                    !(view.receipt&&online::PublicationTerminal(view.receipt->state)))
                    account->RefreshPublication(view.revision,true);
            }
        }
    }
    if(!signedIn){enabled_=false;return;}
    if(!loaded_){
        if(button_!="RETRY")Load();
        return;
    }
    if(!pending_){
        const auto identity=account->OwnerSetSnapshot();
        enabled_=!identityTarget_.empty()&&identity.phase==Phase::Succeeded&&
            identity.authoringId==identityTarget_&&identity.playerId==owner_&&
            (!identity.entry||identity.entry->visibility=="published");
        button_=identity.entry&&identity.entry->visibility=="published"?"UPDATE ONLINE":"PUBLISH";return;
    }
    const auto title=pending_->draft.title+" / ";
    const auto view=account->PublicationSnapshot();
    const bool same=submitted_&&view.playerId==owner_&&view.request.requestId==pending_->request.requestId;
    if(same&&view.receipt&&online::PublicationTerminal(view.receipt->state)){
        if(manualRetry_){enabled_=true;button_="RETRY";return;}
        switch(view.receipt->state){
        case State::Succeeded:status_=title+"PUBLISHED - FIND IN ONLINE MAPS";break;
        case State::Rejected:status_=title+(view.receipt->failureCode?
            "PUBLICATION CHANGED - CHECK CURRENT VERSION":"REJECTED BY SERVER");break;
        default:status_=title+"SERVER PUBLICATION FAILED";break;
        }
        Retire(*view.receipt);return;
    }
    if(pending_->paused){
        status_=title+"PAUSED LOCALLY - SERVER MAY STILL FINISH";
        enabled_=true;button_="RESUME";return;
    }
    if(manualRetry_){enabled_=true;button_="RETRY";return;}
    enabled_=true;button_="PAUSE";
    if(!submitted_){
        if(Clock::now()>=next_){
            next_=Clock::now()+1s;
            submitted_=account->BeginPublication(pending_->request,pending_->archive,owner_);
            status_=title+(submitted_?"CHECKING / UPLOADING":"WAITING FOR ACCOUNT WORKER");
        }
        return;
    }
    if(!same){submitted_=false;next_={};return;}
    if(view.phase==Phase::Queued||view.phase==Phase::Running)return;
    if(view.phase==Phase::Failed||view.phase==Phase::Cancelled){
        status_=title+ErrorText(view.status);manualRetry_=true;button_="RETRY";return;
    }
    if(!view.receipt)return;
    switch(view.receipt->state){
    case State::Uploading:status_=title+"SERVER RECEIVING";break;
    case State::Retryable:status_=title+"UPLOAD INTERRUPTED - RETRYING SAME REQUEST";break;
    case State::Queued:status_=title+"QUEUED FOR VERIFICATION";break;
    case State::Running:status_=title+"VERIFYING";break;
    default:break;
    }
    if(Clock::now()>=next_){
        next_=Clock::now()+3s;account->RefreshPublication(view.revision,view.receipt->state==State::Retryable);
    }
}
}
