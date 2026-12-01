#include "app/replay_outbox.h"
#include "app/replay_submission.h"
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
class RecoverySource final : public AttemptRecoverySource {
public:
    net::HttpResult abandoned,description;
    std::string path,body;
    unsigned abandons=0,reads=0;
    net::HttpResult Describe(std::string_view p,const std::atomic_bool&) override{
        ++reads;Check(path==std::string(p)+"/abandon","recovery status path");return description;
    }
    net::HttpResult Abandon(std::string_view p,std::string_view data,const std::atomic_bool&) override{
        ++abandons;path=std::string(p);body=std::string(data);return abandoned;
    }
};
class Source final : public ReplaySource {
public:
    net::HttpResult description,upload;
    std::string path,bytes;
    net::DownloadIdentity identity;
    unsigned reads=0,writes=0;
    std::atomic_bool* cancelAfterUpload=nullptr;
    net::HttpResult Describe(std::string_view p,const std::atomic_bool&) override {
        ++reads;path=std::string(p);return description;
    }
    net::HttpResult Upload(std::string_view p,const net::DownloadIdentity& id,std::string_view data,
                           const std::atomic_bool&) override {
        ++writes;Check(p==path+"/replay","upload endpoint");identity=id;bytes=std::string(data);
        if(cancelAfterUpload)cancelAfterUpload->store(true);
        return upload;
    }
};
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
    auto lease=AttemptIntentLease::Acquire(*root,owner,error);
    Check(lease&&lease->Matches(*root,owner)&&!lease->Matches(*other,owner)&&
        !AttemptIntentLease::Acquire(*root,owner,error),"exclusive owner journal lease");
    Check(static_cast<bool>(AttemptIntentLease::Acquire(*root,second,error)),"independent owner journal lease");
    lease.reset();
    Check(static_cast<bool>(AttemptIntentLease::Acquire(*root,owner,error)),"released lease can recover");
    std::optional<AttemptRequest> intent;
    Check(LoadAttemptIntent(*root,owner,intent,error)&&!intent,"empty journal");
    Check(SaveAttemptIntent(*root,owner,a.request,error)&&SaveAttemptIntent(*root,owner,a.request,error),
        "persist exact intent before issuance");
    Check(LoadAttemptIntent(*root,owner,intent,error)&&intent&&
        intent->requestId==a.request.requestId&&EncodeAttemptRequest(*intent)==EncodeAttemptRequest(a.request),
        "reopen exact intent");
    auto different=a.request;different.ratePercent=100;
    Check(!SaveAttemptIntent(*root,owner,different,error)&&!ClearAttemptIntent(*root,owner,different,error),
        "journal cannot be replaced or cleared by different settings");
    Check(LoadAttemptIntent(*root,second,intent,error)&&!intent&&
        LoadAttemptIntent(*other,owner,intent,error)&&!intent,"journal scope isolation");
    const auto journal=*root/"outbox"/owner/"attempt.json";
    {std::ofstream corrupt(journal,std::ios::binary|std::ios::trunc);corrupt<<"{}";}
    Check(!LoadAttemptIntent(*root,owner,intent,error)&&!SaveAttemptIntent(*root,owner,a.request,error)&&
        !ClearAttemptIntent(*root,owner,a.request,error),"corrupt journal preserved");
    fs::remove(journal);
    Check(SaveAttemptIntent(*root,owner,a.request,error)&&ClearAttemptIntent(*root,owner,a.request,error)&&
        LoadAttemptIntent(*root,owner,intent,error)&&!intent,"retire exact journal");
    using R=AttemptRecoveryStatus;
    RecoverySource recovery;
    std::atomic_bool recovering{false};
    Check(RecoverAttemptIntent(recovery,*root,owner,recovering)==R::Clean&&recovery.abandons==0,
        "empty recovery is offline");
    Check(SaveAttemptIntent(*root,owner,a.request,error),"ambiguous issuance journal");
    recovery.abandoned={net::HttpError::TimedOut,0,{},{}};
    Check(RecoverAttemptIntent(recovery,*root,owner,recovering)==R::TransportFailed&&
        recovery.body==*EncodeAttemptRequest(a.request)&&fs::exists(journal),"ambiguous cancellation preserves identity");
    recovery.abandoned={net::HttpError::None,204,{},{}};
    Check(RecoverAttemptIntent(recovery,*root,owner,recovering)==R::Reconciled&&!fs::exists(journal),
        "preemptive cancellation acknowledged");
    Check(SaveAttemptIntent(*root,owner,a.request,error),"issued journal");
    recovery.abandoned=Response(Receipt(a,"abandoned"));
    Check(RecoverAttemptIntent(recovery,*root,owner,recovering)==R::Reconciled&&!fs::exists(journal),
        "exact abandoned receipt");
    Check(SaveAttemptIntent(*root,owner,a.request,error),"journal before durable replay");
    Check(SavePendingReplay(*root,owner,a,trace.offsetSeconds,trace,error)==OutboxStatus::Saved,"save");
    const auto calls=recovery.abandons;
    Check(RecoverAttemptIntent(recovery,*root,owner,recovering)==R::Reconciled&&
        recovery.abandons==calls&&!fs::exists(journal),"durable replay wins over abandonment");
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
    for(auto state:{"uploading","retryable","failed","rejected"}){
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
    Check(SaveAttemptIntent(*root,owner,a.request,error),"corrupt replay still has intent");
    Check(RecoverAttemptIntent(recovery,*root,owner,recovering)==R::LocalFailure&&
        recovery.abandons==calls&&fs::exists(journal),"corruption must not abandon replay");
    fs::remove(path);
    recovery.abandoned={net::HttpError::None,409,{},{}};
    recovery.description=Response(Receipt(a,"verified",&pending.identity));
    Check(RecoverAttemptIntent(recovery,*root,owner,recovering)==R::Reconciled&&
        recovery.reads==1&&!fs::exists(journal),"consumed score reconciles without cancellation");
    Check(SavePendingReplay(*root,owner,a,trace.offsetSeconds,trace,error)==OutboxStatus::Saved&&
        RemoveAcceptedReplay(*root,pending,Response(good),error)&&
        ListPendingReplays(*root,owner,index,error)&&index.requestIds.empty(),"accepted removal");
    // Reconcile before sending. A lost response never destroys the outbox
    // or allocates another attempt, and recovery after restart uses GET.
    using S=SubmissionStatus;
    std::atomic_bool cancel{false};
    Check(SavePendingReplay(*root,owner,a,trace.offsetSeconds,trace,error)==OutboxStatus::Saved,"submission fixture");
    Source source;
    source.description=Response(Receipt(a,"issued"));
    source.upload={net::HttpError::TimedOut,0,{},{}};
    Check(SubmitPendingReplay(source,*root,owner,a.request.requestId,cancel).status==S::TransportFailed&&
        source.reads==1&&source.writes==1&&source.path==*AttemptPath(a.request.requestId)&&
        source.bytes==original&&source.identity.sha256==HashContentBytes(original)&&fs::exists(path),
        "ambiguous upload retains exact bytes");
    source.description=Response(Receipt(a,"uploading",&pending.identity));
    Check(SubmitPendingReplay(source,*root,owner,a.request.requestId,cancel).status==S::Waiting&&
        source.writes==1&&fs::exists(path),"reservation not uploaded again");
    source.description=Response(Receipt(a,"queued",&pending.identity));
    Check(SubmitPendingReplay(source,*root,owner,a.request.requestId,cancel).status==S::Accepted&&
        source.writes==1&&!fs::exists(path),"recover accepted upload without resending");
    Check(SavePendingReplay(*root,owner,a,trace.offsetSeconds,trace,error)==OutboxStatus::Saved,"second submission");
    source.description=Response(Receipt(a,"issued"));
    source.upload=Response(Receipt(a,"queued",&pending.identity));source.upload.status=202;
    source.cancelAfterUpload=&cancel;
    Check(SubmitPendingReplay(source,*root,owner,a.request.requestId,cancel).status==S::Cancelled&&
        fs::exists(path),"cancel after accepted response conservatively retains");
    cancel=false;source.cancelAfterUpload=nullptr;
    source.description=Response(Receipt(a,"failed",&pending.identity));
    Check(SubmitPendingReplay(source,*root,owner,a.request.requestId,cancel).status==S::Terminal&&fs::exists(path),
        "failed reservation retained");
    auto otherDigest=pending.identity;otherDigest.sha256=std::string(64,'b');
    source.description=Response(Receipt(a,"queued",&otherDigest));
    Check(SubmitPendingReplay(source,*root,owner,a.request.requestId,cancel).status==S::Conflict&&fs::exists(path),
        "conflicting remote digest");
    auto otherAttempt=Receipt(a,"issued");otherAttempt["id"]="80000000-0000-0000-0000-000000000001";
    source.description=Response(otherAttempt);
    const auto writes=source.writes;
    Check(SubmitPendingReplay(source,*root,owner,a.request.requestId,cancel).status==S::InvalidResponse&&
        source.writes==writes&&fs::exists(path),"changed receipt cannot upload");
    source.description={net::HttpError::None,401,{},{}};
    Check(SubmitPendingReplay(source,*root,owner,a.request.requestId,cancel).status==S::Unauthorized&&
        source.writes==writes,"auth failure");
    source.description=Response(Receipt(a,"retryable",&otherDigest));
    Check(SubmitPendingReplay(source,*root,owner,a.request.requestId,cancel).status==S::Conflict&&
        source.writes==writes&&fs::exists(path),"retryable conflict cannot upload");
    source.description=Response(Receipt(a,"expired",&pending.identity));
    Check(SubmitPendingReplay(source,*root,owner,a.request.requestId,cancel).status==S::Terminal&&
        source.writes==writes&&fs::exists(path),"expired frozen reference cannot upload");
    source.description=Response(Receipt(a,"retryable",&pending.identity));
    Check(SubmitPendingReplay(source,*root,owner,a.request.requestId,cancel).status==S::Accepted&&
        source.writes==writes+1&&!fs::exists(path),"matching retryable upload");
    // Explicit discard is owner-bound even if the payload is corrupt.
    {std::ofstream broken(path,std::ios::binary);broken<<"bad";}
    Check(ListPendingReplays(*root,owner,index,error)&&index.requestIds.size()==1&&
        index.requestIds.front()==a.request.requestId,"corrupt regular record visible");
    Check(!DiscardPendingReplay(*root,second,a.request.requestId,error)&&
        !DiscardPendingReplay(*other,owner,a.request.requestId,error)&&
        !DiscardPendingReplay(*root,owner,"../bad",error)&&fs::exists(path),"discard scope");
    Check(DiscardPendingReplay(*root,owner,a.request.requestId,error)&&!fs::exists(path),
        "explicit corrupt replay discard");
    // Pending records are not overwritten and a full queue fails closed.
    for(unsigned i=1;i<=OutboxMaxRecords;++i){
        a.request.requestId="60000000-0000-4000-8000-"+std::string(12-std::to_string(i).size(),'0')+std::to_string(i);
        Check(SavePendingReplay(*root,owner,a,trace.offsetSeconds,trace,error)==OutboxStatus::Saved,"fill queue");
    }
    a.request.requestId="70000000-0000-4000-8000-000000000001";
    Check(SavePendingReplay(*root,owner,a,trace.offsetSeconds,trace,error)==OutboxStatus::Capacity,"queue capacity");
    return 0;
}
