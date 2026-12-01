#include "app/editor_publication.h"
#include "app/song_library.h"
#include "app/song_archive.h"
#include "app/publication_revision.h"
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
void RemoveOwned(const fs::path& folder) noexcept {
    if(folder.empty())return;
    std::error_code ec;
    fs::remove(folder/"map.locuspack",ec);
    fs::remove(folder,ec); // never recursively delete arbitrary contents
}
}
EditorPublication::~EditorPublication(){
    if(preparing_.valid())try{
        const auto result=preparing_.get();RemoveOwned(result.folder);
    }catch(...){}
    Clean();
}
void EditorPublication::Clean() noexcept {
    RemoveOwned(ownedFolder_);ownedFolder_.clear();request_.reset();submitted_=false;abandoned_=false;owner_.clear();
}
EditorPublication::Prepared EditorPublication::Prepare(fs::path staging,fs::path root,
    fs::path folder,std::string id,std::string requestId) {
    Prepared result;
    try {
        std::error_code ec;
        fs::create_directories(staging,ec);
        if(ec||fs::symlink_status(staging,ec).type()!=fs::file_type::directory||ec){
            result.error="Cannot open publication staging.";return result;
        }
        const auto candidate=staging/fs::u8path(requestId);
        if(!fs::create_directory(candidate,ec)||ec){
            result.error="Cannot allocate publication staging.";return result;
        }
        result.folder=candidate;
        const auto archive=candidate/"map.locuspack";
        ContentDigest digest;
        if(!ExportSavedSongSet(root,folder,id,archive,result.error)||
            !HashContentFile(archive,kMaxPackageBytes,digest,result.error)){
            RemoveOwned(result.folder);result.folder.clear();return result;
        }
        result.request={std::move(requestId),{digest.bytes,std::move(digest.sha256)}};
        if(!online::ValidPublicationRequest(result.request)){
            result.error="Invalid archive identity.";RemoveOwned(result.folder);result.folder.clear();
        }
    }catch(...){
        RemoveOwned(result.folder);result.folder.clear();result.error="Cannot prepare publication.";
    }
    return result;
}
void EditorPublication::Click(account::SessionManager* account,const fs::path& root,
    const fs::path& folder,const std::string& setId,const std::string& title) {
    if(!account)return;
    const auto session=account->Snapshot();
    if(!SignedIn(session)||preparing_.valid()||abandoned_)return;
    if(request_){
        const auto view=account->PublicationSnapshot();
        if(owner_==session.player->id&&submitted_&&view.request.requestId==request_->requestId&&
            (view.phase==Phase::Failed||view.phase==Phase::Cancelled)&&account->RefreshPublication(view.revision,true)){
            status_=title_+" / CHECKING STATUS";enabled_=false;button_="PUBLISH";
        }
        return;
    }
#ifdef _WIN32
    const auto id=net::GenerateRequestId();
    if(!id){status_="CANNOT CREATE PUBLICATION ID";return;}
    owner_=session.player->id;title_=title;
    try {
        preparing_=std::async(std::launch::async,&EditorPublication::Prepare,
            fs::absolute(staging_),root,folder,setId,*id);
        status_=title_+" / PREPARING SAVED MAP";enabled_=false;
    }catch(...){Clean();status_="CANNOT START PUBLICATION";}
#else
    (void)root;(void)folder;(void)setId;(void)title;
#endif
}
void EditorPublication::ObserveSet(account::SessionManager* account,std::string_view id) {
    if(!account||id.empty()){
        if(account&&!identityTarget_.empty())account->CancelOwnerSet();
        identityOwner_.clear();identityTarget_.clear();identityStatus_.clear();
        identityPending_=false;identityNext_={};return;
    }
    const auto session=account->Snapshot();
    const auto owner=session.player?session.player->id:std::string{};
    if(owner!=identityOwner_||id!=identityTarget_){
        account->CancelOwnerSet();
        identityOwner_=owner;identityTarget_=std::string(id);
        identityPending_=false;identityNext_={};identityStatus_.clear();
    }
    if(!SignedIn(session))return;
    if(identityPending_){
        const auto view=account->OwnerSetSnapshot();
        if(view.playerId!=owner||view.authoringId!=id){
            identityPending_=false;identityNext_={};return;
        }
        if(view.phase==Phase::Queued||view.phase==Phase::Running)return;
        identityPending_=false;
        if(view.phase==Phase::Succeeded){
            identityStatus_=view.entry?"ONLINE SET "+view.entry->setId.substr(0,8)+" / PUB "+view.entry->publicationId.substr(0,8):
                "NO CURRENT ONLINE PUBLICATION";
            identityNext_=Clock::now()+30s;
        }else{
            identityStatus_="ONLINE PUBLICATION IDENTITY UNAVAILABLE";
            identityNext_=Clock::now()+15s;
        }
    }
    if(!identityPending_&&Clock::now()>=identityNext_){
        identityNext_=Clock::now()+1s;
        if(account->BeginOwnerSet(id)){
            identityPending_=true;
            if(identityStatus_.empty())identityStatus_="CHECKING ONLINE PUBLICATION";
        }
    }
}
void EditorPublication::Tick(account::SessionManager* account) {
    if(!account){enabled_=false;status_="ONLINE DISABLED";return;}
    const auto session=account->Snapshot();
    const bool signedIn=SignedIn(session);
    if(!owner_.empty()&&(!session.player||session.player->id!=owner_))abandoned_=true;
    if(preparing_.valid()){
        if(preparing_.wait_for(0s)!=std::future_status::ready)return;
        auto result=preparing_.get();ownedFolder_=std::move(result.folder);
        if(abandoned_){Clean();status_="PUBLICATION SESSION ENDED";return;}
        if(!result.error.empty()||ownedFolder_.empty()){
            Clean();status_="PREPARATION FAILED: "+result.error;enabled_=signedIn;return;
        }
        request_=std::move(result.request);
        status_=title_+" / READY TO UPLOAD";next_={};
    }
    if(abandoned_){
        enabled_=false;
        // Signout clears the public view before the underlying request
        // drains. Wait for signout completion before removing its file.
        if(session.phase==account::SessionPhase::SigningOut)return;
        Clean();status_="PUBLICATION SESSION ENDED";button_="PUBLISH";return;
    }
    if(!request_){
        enabled_=signedIn;
        if(!signedIn)status_="SIGN IN FROM HOME TO PUBLISH";
        return;
    }
    if(!signedIn){enabled_=false;return;} // credential refresh
    if(!submitted_){
        if(Clock::now()>=next_){
            next_=Clock::now()+1s;
            submitted_=account->BeginPublication(*request_,ownedFolder_/"map.locuspack");
            if(submitted_)status_=title_+" / UPLOADING";
        }
        return;
    }
    const auto view=account->PublicationSnapshot();
    if(view.playerId!=owner_||view.request.requestId!=request_->requestId)return;
    enabled_=false;
    if(view.phase==Phase::Queued||view.phase==Phase::Running)return;
    if(view.phase==Phase::Failed||view.phase==Phase::Cancelled){
        status_=title_+" / "+ErrorText(view.status);
        button_="RETRY";enabled_=true;return;
    }
    if(!view.receipt)return;
    const auto state=view.receipt->state;
    switch(state){
    case State::Uploading:status_=title_+" / SERVER RECEIVING";break;
    case State::Queued:status_=title_+" / QUEUED FOR VERIFICATION";break;
    case State::Running:status_=title_+" / VERIFYING";break;
    case State::Succeeded:status_=title_+" / PUBLISHED - FIND IN ONLINE MAPS";break;
    case State::Rejected:status_=title_+" / REJECTED BY SERVER";break;
    case State::Failed:status_=title_+" / SERVER PUBLICATION FAILED";break;
    }
    button_="PUBLISH";
    if(online::PublicationTerminal(state)){
        if(state==State::Succeeded)identityNext_={};
        Clean();enabled_=true;return;
    }
    if(Clock::now()>=next_){
        next_=Clock::now()+3s;
        account->RefreshPublication(view.revision);
    }
}
}
