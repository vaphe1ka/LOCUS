#include "app/online_attempt.h"
#include "core/performance.h"
#include <nlohmann/json.hpp>
#include <cstdlib>
#include <iostream>

using namespace locus;
using namespace locus::app;
using namespace locus::app::online;
using Json=nlohmann::json;
namespace {
void Check(bool ok,const char* message){
    if(!ok){std::cerr<<message<<'\n';std::exit(1);}
}
net::HttpResult Response(const Json& j,unsigned status=201){
    return {net::HttpError::None,status,j.dump(),"application/json; charset=utf-8"};
}
Json Receipt(const AttemptRequest& r){
    return {{"id","50000000-0000-0000-0000-000000000001"},{"requestId",r.requestId},
        {"revisionId",r.revisionId},{"gameplaySha256",r.gameplaySha256},{"audioDurationMs",r.audioDurationMs},
        {"ratePercent",r.ratePercent},{"modFlags",r.modFlags},{"modSeed",4294967295u},
        {"judgementVersion",core::kJudgementRulesVersion},{"difficultyVersion",core::kChartDifficultyVersion},
        {"performanceVersion",core::kPerformanceVersion},{"issuedAt","2024-02-28T23:59:59.123456Z"},
        {"expiresAt","2024-03-02T23:59:59.123456Z"},{"state","issued"},{"replaySha256",nullptr},{"replayBytes",nullptr}};
}
}
int main(){
    const Revision revision{"10000000-0000-0000-0000-000000000001","20000000-0000-0000-0000-000000000001",
        "30000000-0000-0000-0000-000000000001","40000000-0000-0000-0000-000000000001",
        std::string(32,'a'),std::string(64,'b'),std::string(64,'c'),std::string(64,'d'),
        std::string(64,'e'),{300,std::string(64,'f')},3000,core::kChartDifficultyVersion};
    const std::string id="60000000-0000-4000-8000-000000000001";
    auto request=MakeAttemptRequest(revision,id,125,core::ModBit(core::PlayMod::Random));
    Check(request.has_value(),"request from verified revision");
    const auto& r=*request;
    const auto body=EncodeAttemptRequest(r);
    Check(body&&Json::parse(*body)==Json{{"revisionId",revision.revisionId},{"ratePercent",125},{"modFlags",32}},
        "only allowed request fields");
    Check(AttemptPath(id)=="/api/v1/attempts/"+id&&!AttemptPath("../evil"),"request path");
    Check(!MakeAttemptRequest(revision,id,49,0)&&!MakeAttemptRequest(revision,id,151,0)&&
        !MakeAttemptRequest(revision,id,100,3)&&!MakeAttemptRequest(revision,id,100,64)&&
        !MakeAttemptRequest(revision,id,100,512)&&!MakeAttemptRequest(revision,"invalid",100,0),
        "invalid mod combination, assisted score, rate, UUID");
    const auto good=Receipt(r);
    auto result=ReadIssuedAttempt(Response(good),r);
    Check(result.status==AttemptStatus::Success&&result.receipt&&result.receipt->modSeed==4294967295u,
        "server-issued random seed");
    auto mods=result.receipt->Mods();
    Check(mods.RatePercent()==125&&mods.flags==32&&mods.randomSeed==4294967295u,"frozen settings");
    Check(ReadIssuedAttempt(Response(good,200),r).status==AttemptStatus::Success,"idempotent receipt");
    for(auto field:{"id","requestId","revisionId","gameplaySha256","audioDurationMs","ratePercent","modFlags",
        "modSeed","judgementVersion","difficultyVersion","performanceVersion","issuedAt","expiresAt","state"}){
        auto bad=good;bad[field]=nullptr;
        Check(!ParseAttemptReceipt(Response(bad),r),"null required field");
    }
    for(auto field:{"requestId","revisionId","gameplaySha256"}){
        auto bad=good;bad[field]=revision.difficultyId;
        Check(!ParseAttemptReceipt(Response(bad),r),"wrong content binding");
    }
    for(auto field:{"audioDurationMs","ratePercent","modFlags","judgementVersion","difficultyVersion","performanceVersion"}){
        auto bad=good;bad[field]=999;
        Check(!ParseAttemptReceipt(Response(bad),r),"wrong frozen numeric field");
    }
    for(const auto& value:{Json(-1),Json(4294967296ULL),Json(1.5),Json("1")}){
        auto bad=good;bad["modSeed"]=value;
        Check(!ParseAttemptReceipt(Response(bad),r),"seed range/type");
    }
    auto bad=good;bad["issuedAt"]="2023-02-29T23:59:59Z";
    Check(!ParseAttemptReceipt(Response(bad),r),"invalid date");
    bad=good;bad["expiresAt"]="2024-03-03T23:59:59.123456Z";
    Check(!ParseAttemptReceipt(Response(bad),r),"unexpected lifetime");
    bad=good;bad["expiresAt"]="2024-03-02T23:59:59.123456+00:00";
    Check(!ParseAttemptReceipt(Response(bad),r),"noncontract timestamp");
    bad=good;bad["state"]="expired";
    Check(ReadIssuedAttempt(Response(bad,200),r).status==AttemptStatus::NotIssued,"expired receipt");
    for(auto state:{"revoked","abandoned"}){
        bad=good;bad["state"]=state;
        Check(ParseAttemptReceipt(Response(bad,200),r).has_value()&&
            ReadIssuedAttempt(Response(bad,200),r).status==AttemptStatus::NotIssued,"unused terminal receipt");
    }
    bad=good;bad["state"]="abandoned";bad["replaySha256"]=std::string(64,'a');bad["replayBytes"]=36;
    Check(!ParseAttemptReceipt(Response(bad,200),r),"abandoned replay forbidden");
    for(auto state:{"uploading","retryable","queued","running","verified","rejected","failed","expired","revoked"}){
        bad=good;bad["state"]=state;bad["replaySha256"]=std::string(64,'a');bad["replayBytes"]=36;
        Check(ParseAttemptReceipt(Response(bad,200),r).has_value()&&
            ReadIssuedAttempt(Response(bad,200),r).status==AttemptStatus::NotIssued,"consumed receipt");
        bad["replayBytes"]=0;
        Check(!ParseAttemptReceipt(Response(bad,200),r),"invalid replay reference");
    }
    bad=good;bad["replayBytes"]=36;
    Check(!ParseAttemptReceipt(Response(bad),r),"issued replay forbidden");
    bad=good;bad["extra"]=true;
    Check(!ParseAttemptReceipt(Response(bad),r),"unexpected field");
    auto duplicate=Response(good);duplicate.body="{\"state\":\"issued\","+duplicate.body.substr(1);
    Check(!ParseAttemptReceipt(duplicate,r),"duplicate property");
    auto normal=MakeAttemptRequest(revision,id,75,0);
    Check(normal.has_value(),"half time");
    bad=Receipt(*normal);
    Check(!ParseAttemptReceipt(Response(bad),*normal),"nonrandom seed rejected");
    bad["modSeed"]=0;
    auto receipt=ParseAttemptReceipt(Response(bad),*normal);
    Check(receipt&&receipt->Mods().RatePercent()==75&&receipt->Mods().flags==0,"half time frozen");
    Check(ReadIssuedAttempt({net::HttpError::None,401,{},{}},r).status==AttemptStatus::Unauthorized&&
        ReadIssuedAttempt({net::HttpError::None,404,{},{}},r).status==AttemptStatus::Unavailable&&
        ReadIssuedAttempt({net::HttpError::None,409,{},{}},r).status==AttemptStatus::Conflict&&
        ReadIssuedAttempt({net::HttpError::None,429,{},{}},r).status==AttemptStatus::RateLimited&&
        ReadIssuedAttempt({net::HttpError::Cancelled,0,{},{}},r).status==AttemptStatus::Cancelled&&
        ReadIssuedAttempt({net::HttpError::TimedOut,0,{},{}},r).status==AttemptStatus::TransportFailed,
        "typed failure statuses");
    return 0;
}
