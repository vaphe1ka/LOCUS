#include "app/replay_outbox.h"
#include "core/performance.h"
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>

using namespace locus;
using namespace locus::app;
using namespace locus::app::online;
namespace fs=std::filesystem;
using Json=nlohmann::json;
namespace {
void Check(bool ok,const char* message){if(!ok){std::cerr<<message<<'\n';std::exit(1);}}
struct Temp {
    fs::path root=fs::temp_directory_path()/("locus-outbox-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    Temp(){Check(fs::create_directory(root),"fixture root");}
    ~Temp(){std::error_code ec;fs::remove_all(root,ec);}
};
Json Receipt(const AttemptReceipt& a,const char* state,const net::DownloadIdentity* replay=nullptr){
    const auto& r=a.request;
    return {{"id",a.id},{"requestId",r.requestId},{"revisionId",r.revisionId},{"gameplaySha256",r.gameplaySha256},
        {"audioDurationMs",r.audioDurationMs},{"ratePercent",r.ratePercent},{"modFlags",r.modFlags},{"modSeed",a.modSeed},
        {"judgementVersion",a.judgementVersion},{"difficultyVersion",a.difficultyVersion},{"performanceVersion",a.performanceVersion},
        {"issuedAt",a.issuedAt},{"expiresAt",a.expiresAt},{"state",state},
        {"replaySha256",replay?Json(replay->sha256):Json(nullptr)},{"replayBytes",replay?Json(replay->bytes):Json(nullptr)}};
}
net::HttpResult Response(const Json& j){return {net::HttpError::None,200,j.dump(),"application/json"};}
}
int main(){
    Temp temp;
    auto root=StoreForOrigin(temp.root,"https://api.example");
    auto other=StoreForOrigin(temp.root,"https://other.example");
    Check(root&&other&&*root!=*other,"origin scopes");
    const std::string owner="10000000-0000-0000-0000-000000000001", second="10000000-0000-0000-0000-000000000002";
    AttemptReceipt a;
    a.request={"20000000-0000-4000-8000-000000000001","30000000-0000-0000-0000-000000000001",
        std::string(64,'a'),3000,125,32};
    a.id="40000000-0000-0000-0000-000000000001";a.modSeed=12345;
    a.judgementVersion=core::kJudgementRulesVersion;a.difficultyVersion=core::kChartDifficultyVersion;
    a.performanceVersion=core::kPerformanceVersion;a.issuedAt="2024-02-28T12:00:00Z";
    a.expiresAt="2024-03-02T12:00:00Z";
    core::ReplayTrace trace;
    trace.judgementVersion=a.judgementVersion;trace.offsetSeconds=0.125;
    trace.ratePercent=125;trace.modFlags=32;trace.modSeed=a.modSeed;
    trace.events={{core::ReplayAction::Up,1.0},{core::ReplayAction::Advance,2.0}};
    std::string error,original;
    Check(core::EncodeReplay(trace,original),"fixture replay");
    OutboxIndex index;
    Check(ListPendingReplays(*root,owner,index,error)&&index.requestIds.empty(),"empty queue");
    Check(SavePendingReplay(*root,owner,a,trace.offsetSeconds,trace,error)==OutboxStatus::Saved,"save");
    Check(SavePendingReplay(*root,owner,a,trace.offsetSeconds,trace,error)==OutboxStatus::AlreadySaved,"exact retry");
    auto changed=trace;changed.events[0].songSeconds+=0.1;
    Check(SavePendingReplay(*root,owner,a,trace.offsetSeconds,changed,error)==OutboxStatus::Conflict,"no overwrite");
    changed=trace;changed.modSeed++;
    Check(SavePendingReplay(*root,owner,a,trace.offsetSeconds,changed,error)==OutboxStatus::Invalid&&
        SavePendingReplay(*root,owner,a,0,trace,error)==OutboxStatus::Invalid&&
        SavePendingReplay(*root,"../bad",a,trace.offsetSeconds,trace,error)==OutboxStatus::Invalid,"binding");
    PendingReplay pending;
    Check(ListPendingReplays(*root,owner,index,error)&&index.requestIds==std::vector<std::string>{a.request.requestId},
        "reopen index");
    Check(LoadPendingReplay(*root,owner,a.request.requestId,pending,error)&&pending.bytes==original&&
        pending.identity.sha256==HashContentBytes(original)&&pending.playerId==owner&&
        pending.attempt.modSeed==a.modSeed,"byte exact reopen");
    PendingReplay ignored;
    Check(!LoadPendingReplay(*root,second,a.request.requestId,ignored,error)&&
        !LoadPendingReplay(*other,owner,a.request.requestId,ignored,error),"scope isolation");
    Check(ListPendingReplays(*root,second,index,error)&&index.requestIds.empty(),"other owner empty");
    for(auto state:{"uploading","failed","rejected"}){
        auto response=Response(Receipt(a,state,&pending.identity));
        Check(!AcceptedReplay(pending,response)&&!RemoveAcceptedReplay(*root,pending,response,error),"retain ambiguous/failed");
    }
    auto response=Response(Receipt(a,"expired"));
    Check(!AcceptedReplay(pending,response),"expired");
    auto good=Receipt(a,"queued",&pending.identity);
    auto bad=good;bad["replaySha256"]=std::string(64,'f');
    Check(!AcceptedReplay(pending,Response(bad)),"wrong replay digest");
    bad=good;bad["id"]="50000000-0000-0000-0000-000000000001";
    Check(!AcceptedReplay(pending,Response(bad)),"wrong attempt");
    bad=good;bad["modSeed"]=42;
    Check(!AcceptedReplay(pending,Response(bad)),"wrong seed");
    Check(AcceptedReplay(pending,Response(good))&&
        AcceptedReplay(pending,Response(Receipt(a,"verified",&pending.identity))),"durable server receipt");
    const auto path=*root/"outbox"/owner/(a.request.requestId+".pending");
    {std::fstream file(path,std::ios::in|std::ios::out|std::ios::binary);
        file.seekg(-1,std::ios::end);char c=0;file.get(c);file.seekp(-1,std::ios::end);file.put(c^1);}
    Check(!LoadPendingReplay(*root,owner,a.request.requestId,ignored,error)&&
        !RemoveAcceptedReplay(*root,pending,Response(good),error)&&fs::exists(path),"corruption retained");
    fs::remove(path);
    Check(SavePendingReplay(*root,owner,a,trace.offsetSeconds,trace,error)==OutboxStatus::Saved&&
        RemoveAcceptedReplay(*root,pending,Response(good),error)&&
        ListPendingReplays(*root,owner,index,error)&&index.requestIds.empty(),"accepted removal");
    // Pending records are not overwritten and a full queue fails closed.
    for(unsigned i=1;i<=OutboxMaxRecords;++i){
        a.request.requestId="60000000-0000-4000-8000-"+std::string(12-std::to_string(i).size(),'0')+std::to_string(i);
        Check(SavePendingReplay(*root,owner,a,trace.offsetSeconds,trace,error)==OutboxStatus::Saved,"fill queue");
    }
    a.request.requestId="70000000-0000-4000-8000-000000000001";
    Check(SavePendingReplay(*root,owner,a,trace.offsetSeconds,trace,error)==OutboxStatus::Capacity,"queue capacity");
    return 0;
}
