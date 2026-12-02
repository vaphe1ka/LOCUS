#include "app/online_publication.h"
#include <cstdlib>
#include <iostream>
#include <nlohmann/json.hpp>
using namespace locus::app;
using namespace locus::app::online;
using Json=nlohmann::json;
void Check(bool condition,const char* message){if(!condition){std::cerr<<message<<'\n';std::exit(1);}}
int main(){
    const std::string id="10000000-0000-0000-0000-000000000001";
    const std::string job="20000000-0000-0000-0000-000000000001";
    const std::string publication="30000000-0000-0000-0000-000000000001";
    const std::string local="set & name";
    Check(OwnerSetPath(local)=="/api/v1/me/sets?limit=1&authoringId=set+%26+name","encoded authoring identity");
    Check(!OwnerSetPath("")&&!OwnerSetPath(std::string(129,'x')),"bounded authoring identity");
    Json entry={{"setId",id},{"publicationId",publication},{"authoringId",local},{"title","Title"},{"artist","Artist"},{"visibility","published"},{"visibilityVersion",0}};
    Json page={{"items",Json::array({entry})},{"next",nullptr}};
    auto own=[&](const Json& value,unsigned status=200){
        return ReadOwnerSet({net::HttpError::None,status,value.dump(),"application/json"},local);
    };
    auto found=own(page);
    Check(found.status==FetchStatus::Success&&found.entry&&found.entry->publicationId==publication,"current publication identity");
    Check(found.entry&&SetVisibilityBody(*found.entry,true)&&!SetVisibilityBody(*found.entry,false),"visibility direction");
    Json receipt={{"setId",id},{"publicationId",publication},{"visibility","withdrawn"},{"visibilityVersion",1}};
    auto changed=ReadSetVisibility({net::HttpError::None,200,receipt.dump(),"application/json"},*found.entry,true);
    Check(changed.entry&&changed.entry->visibility=="withdrawn"&&changed.entry->visibilityVersion==1,"withdraw receipt");
    receipt["visibilityVersion"]=2;
    Check(!ReadSetVisibility({net::HttpError::None,200,receipt.dump(),"application/json"},*found.entry,true).entry,"stale receipt rejected");
    auto empty=page;empty["items"]=Json::array();
    Check(own(empty).status==FetchStatus::Success&&!own(empty).entry,"no current publication");
    auto foreign=page;foreign["items"][0]["authoringId"]="other";
    Check(own(foreign).status==FetchStatus::InvalidDescriptor,"wrong authoring identity");
    foreign=page;foreign["items"].push_back(entry);
    Check(own(foreign).status==FetchStatus::InvalidDescriptor,"unexpected multiple sets");
    foreign=page;foreign["next"]=id;
    Check(own(foreign).status==FetchStatus::InvalidDescriptor,"unexpected cursor");
    Check(own(empty,404).status!=FetchStatus::Success&&own(empty,403).status==FetchStatus::Unauthorized,"errors are not absence");
    const PublicationRequest req{id,{320ULL*1024*1024,std::string(64,'a')}};
    Check(ValidPublicationRequest(req)&&PublicationPath(id)=="/api/v1/map-publications/"+id,"request");
    Check(PublicationUploadPath(req)=="/api/v1/map-publications/"+id+"?base=none&rights=1","explicit create");
    auto update=req;update.expectedSetId=job;update.expectedBasePublicationId=publication;
    Check(PublicationUploadPath(update)=="/api/v1/map-publications/"+id+"?base="+publication+"&set="+job+"&rights=1","explicit update");
    auto partial=update;partial.expectedSetId.reset();
    Check(!ValidPublicationRequest(partial),"partial target rejected");
    Check(!PublicationPath("../evil")&&!ValidPublicationRequest({id,{req.archive.bytes+1,req.archive.sha256}}),"invalid request");
    Json j={{"id",job},{"requestId",id},{"archiveSha256",req.archive.sha256},{"archiveBytes",req.archive.bytes},
        {"state","queued"},{"runs",0},{"publicationId",nullptr},{"uploadRuns",1},
        {"hasPrecondition",true},{"expectedSetId",nullptr},{"expectedBasePublicationId",nullptr},{"failureCode",nullptr},{"rightsVersion",1}};
    auto read=[&](const Json& value,unsigned code=200){
        return ReadPublication({net::HttpError::None,code,value.dump(),"application/json"},req);
    };
    auto result=read(j,202);
    Check(result.status==PublicationStatus::Success&&result.receipt&&result.receipt->state==PublicationState::Queued,"queued receipt");
    Check(read(j).status==PublicationStatus::Success,"GET queued");
    auto bad=j;bad["requestId"]=job;Check(read(bad).status==PublicationStatus::InvalidResponse,"foreign request");
    bad=j;bad["hasPrecondition"]=false;Check(read(bad).status==PublicationStatus::InvalidResponse,"legacy receipt");
    bad=j;bad["rightsVersion"]=0;Check(read(bad).status==PublicationStatus::InvalidResponse,"no rights declaration");
    bad=j;bad["rightsVersion"]=2;Check(read(bad).status==PublicationStatus::InvalidResponse,"unexpected rights version");
    bad=j;bad["expectedSetId"]=job;bad["expectedBasePublicationId"]=publication;
    Check(read(bad).status==PublicationStatus::InvalidResponse,"wrong base");
    Check(ReadPublication({net::HttpError::None,200,bad.dump(),"application/json"},update).receipt.has_value(),"matching base");
    bad=j;bad["archiveBytes"]=1;Check(read(bad).status==PublicationStatus::InvalidResponse,"size mismatch");
    bad=j;bad["archiveSha256"]=std::string(64,'b');Check(read(bad).status==PublicationStatus::InvalidResponse,"digest mismatch");
    bad=j;bad["ownerId"]=id;Check(read(bad).status==PublicationStatus::InvalidResponse,"extra member");
    bad=j;bad["state"]="running";Check(read(bad).status==PublicationStatus::InvalidResponse,"zero running runs");
    bad=j;bad["runs"]=3;Check(read(bad).status==PublicationStatus::InvalidResponse,"exhausted queued");
    bad=j;bad["publicationId"]=publication;Check(read(bad).status==PublicationStatus::InvalidResponse,"premature publication");
    bad=j;bad["state"]="succeeded";bad["runs"]=1;
    Check(read(bad).status==PublicationStatus::InvalidResponse,"missing publication");
    bad["publicationId"]=publication;
    result=read(bad);Check(result.receipt&&PublicationTerminal(result.receipt->state)&&result.receipt->publicationId==publication,"published");
    Check(read(bad,202).status==PublicationStatus::InvalidResponse,"terminal accepted response");
    bad=j;bad["state"]="failed";Check(read(bad).status==PublicationStatus::Success,"failed ingress");
    bad=j;bad["state"]="uploading";Check(read(bad,202).status==PublicationStatus::Success,"uploading");
    bad=j;bad["state"]="retryable";bad["uploadRuns"]=2;
    Check(read(bad).receipt&&read(bad).receipt->state==PublicationState::Retryable,"retryable");
    bad["uploadRuns"]=3;Check(read(bad).status==PublicationStatus::InvalidResponse,"exhausted upload");
    bad=j;bad["state"]="rejected";bad["runs"]=1;Check(read(bad).status==PublicationStatus::Success,"rejected");
    auto duplicate=j.dump();duplicate.insert(1,"\"state\":\"queued\",");
    Check(ReadPublication({net::HttpError::None,200,duplicate,"application/json"},req).status==PublicationStatus::InvalidResponse,"duplicate key");
    Check(read(j,401).status==PublicationStatus::Unauthorized&&read(j,404).status==PublicationStatus::Unavailable&&
        read(j,409).status==PublicationStatus::Conflict&&read(j,429).status==PublicationStatus::RateLimited,"HTTP statuses");
    Check(ReadPublication({net::HttpError::Cancelled,0,{},{}},req).status==PublicationStatus::Cancelled,"cancelled");
}
