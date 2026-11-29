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
    const PublicationRequest req{id,{320ULL*1024*1024,std::string(64,'a')}};
    Check(ValidPublicationRequest(req)&&PublicationPath(id)=="/api/v1/map-publications/"+id,"request");
    Check(!PublicationPath("../evil")&&!ValidPublicationRequest({id,{req.archive.bytes+1,req.archive.sha256}}),"invalid request");
    Json j={{"id",job},{"requestId",id},{"archiveSha256",req.archive.sha256},{"archiveBytes",req.archive.bytes},
        {"state","queued"},{"runs",0},{"publicationId",nullptr}};
    auto read=[&](const Json& value,unsigned code=200){
        return ReadPublication({net::HttpError::None,code,value.dump(),"application/json"},req);
    };
    auto result=read(j,202);
    Check(result.status==PublicationStatus::Success&&result.receipt&&result.receipt->state==PublicationState::Queued,"queued receipt");
    Check(read(j).status==PublicationStatus::Success,"GET queued");
    auto bad=j;bad["requestId"]=job;Check(read(bad).status==PublicationStatus::InvalidResponse,"foreign request");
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
    bad=j;bad["state"]="rejected";bad["runs"]=1;Check(read(bad).status==PublicationStatus::Success,"rejected");
    auto duplicate=j.dump();duplicate.insert(1,"\"state\":\"queued\",");
    Check(ReadPublication({net::HttpError::None,200,duplicate,"application/json"},req).status==PublicationStatus::InvalidResponse,"duplicate key");
    Check(read(j,401).status==PublicationStatus::Unauthorized&&read(j,404).status==PublicationStatus::Unavailable&&
        read(j,409).status==PublicationStatus::Conflict&&read(j,429).status==PublicationStatus::RateLimited,"HTTP statuses");
    Check(ReadPublication({net::HttpError::Cancelled,0,{},{}},req).status==PublicationStatus::Cancelled,"cancelled");
}
