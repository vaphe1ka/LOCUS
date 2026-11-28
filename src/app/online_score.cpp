#include "app/online_score.h"
#include "core/strict_json.h"
#include <cmath>
#include <limits>

namespace locus::app::online {
namespace {
using Json=nlohmann::json;
constexpr std::size_t MaxKeys=2000000;
using S=ScoreStatus;
bool Int(const Json& j,const char* name,int max,int& out){
    const auto& n=j.at(name);
    if(!n.is_number_unsigned()||n.get<std::uint64_t>()>static_cast<std::uint64_t>(max))return false;
    out=n.get<int>();return true;
}
bool Number(const Json& j,const char* name,double min,double max,double& out){
    const auto& n=j.at(name);
    if(!n.is_number())return false;
    out=n.get<double>();return std::isfinite(out)&&out>=min&&out<=max;
}
bool ValidBody(const net::HttpResult& r){
    return r.error==net::HttpError::None&&r.status==200&&!r.body.empty()&&
        r.body.size()<=AttemptResponseLimit&&(r.contentType=="application/json"||
        r.contentType=="application/json; charset=utf-8");
}
S HttpStatus(const net::HttpResult& r){
    if(r.error==net::HttpError::Cancelled)return S::Cancelled;
    if(r.error!=net::HttpError::None)return S::TransportFailed;
    switch(r.status){
    case 200:return S::Waiting;
    case 401:case 403:return S::Unauthorized;
    case 404:return S::Unavailable;
    case 429:return S::RateLimited;
    default:return S::TransportFailed;
    }
}
}
std::optional<VerifiedScore> ParseVerifiedScore(const net::HttpResult& response,
    const AttemptReceipt& attempt,std::size_t keys){
    if(!ValidBody(response)||!AttemptPath(attempt.id)||keys==0||keys>MaxKeys||
        !core::ValidModFlags(attempt.request.modFlags)||core::Assisted(attempt.request.modFlags))return {};
    std::string error;
    if(!core::detail::ValidateJsonStructure(response.body,error))return {};
    const auto j=Json::parse(response.body,nullptr,false);
    if(!j.is_object()||j.size()!=16)return {};
    try{
        VerifiedScore s;
        s.attemptId=j.at("attemptId").get<std::string>();
        if(s.attemptId!=attempt.id||!j.at("rankApproved").is_boolean())return {};
        s.rankApproved=j.at("rankApproved").get<bool>();
        auto& g=s.grades;auto& t=s.statistics;
        const int k=static_cast<int>(keys);
        if(!Int(j,"perfect",k,g.perfect)||!Int(j,"good",k,g.good)||
            !Int(j,"bad",k,g.bad)||!Int(j,"miss",k,g.miss)||g.Resolved()!=k||
            !Int(j,"difficultyVersion",attempt.difficultyVersion,s.difficultyVersion)||
            !Int(j,"performanceVersion",attempt.performanceVersion,s.performanceVersion)||
            s.difficultyVersion!=attempt.difficultyVersion||s.performanceVersion!=attempt.performanceVersion)return {};
        const int hits=k-g.miss;
        const auto flags=attempt.request.modFlags;
        s.modFlags=flags;s.ratePercent=attempt.request.ratePercent;
        if((core::HasMod(flags,core::PlayMod::SuddenDeath)&&g.miss!=0)||
            (core::HasMod(flags,core::PlayMod::Perfect)&&g.good+g.bad+g.miss!=0))return {};
        const double window=1000*core::kBadWindowSeconds*core::WindowScale(flags);
        if(!Int(j,"maxCombo",hits,t.maxCombo)||!Int(j,"timedHits",hits,t.timedHits)||t.timedHits!=hits||
            (hits>0&&t.maxCombo<k/(g.miss+1))||
            !Number(j,"accuracyPercent",0,100,s.accuracyPercent)||
            std::abs(s.accuracyPercent-g.AccuracyPercent())>1e-9||
            !Number(j,"pp",0,std::numeric_limits<double>::max(),s.pp)||
            !Number(j,"stars",0,100000,s.stars)||
            !Number(j,"meanErrorMs",-window-1e-6,window+1e-6,t.meanErrorMs)||
            !Number(j,"unstableRate",0,window*10+1e-5,t.unstableRate)||
            (!hits&&(t.meanErrorMs!=0||s.pp!=0))||(hits<=1&&t.unstableRate!=0)||
            (s.stars==0&&s.pp!=0))return {};
        const auto& bins=j.at("histogram");
        if(!bins.is_array()||bins.size()!=core::kHitErrorBinCount)return {};
        core::HitErrorHistogram histogram{};
        int sum=0;
        for(std::size_t i=0;i<bins.size();++i){
            if(!bins[i].is_number_unsigned()||bins[i].get<std::uint64_t>()>static_cast<std::uint64_t>(hits))return {};
            histogram[i]=bins[i].get<int>();sum+=histogram[i];
        }
        if(sum!=hits)return {};
        t.histogram=histogram;
        return s;
    }catch(const Json::exception&){return {};}
}
ScoreResult PollVerifiedScore(ScoreSource& source,const AttemptReceipt& expected,
    std::size_t keys,const std::atomic_bool& cancel){
    const auto path=AttemptPath(expected.request.requestId);
    if(!path||!expected.replay||!net::ValidDownloadIdentity(*expected.replay)||!keys||keys>MaxKeys)
        return {S::InvalidResponse,{}};
    if(cancel.load())return {S::Cancelled,{}};
    const auto response=source.Get(*path,cancel);
    if(cancel.load())return {S::Cancelled,{}};
    const auto status=HttpStatus(response);
    if(status!=S::Waiting)return {status,{}};
    const auto receipt=ParseAttemptReceipt(response,expected.request);
    if(!receipt||receipt->id!=expected.id||receipt->modSeed!=expected.modSeed||
        receipt->issuedAt!=expected.issuedAt||receipt->expiresAt!=expected.expiresAt||
        !receipt->replay||receipt->replay->bytes!=expected.replay->bytes||
        receipt->replay->sha256!=expected.replay->sha256)return {S::InvalidResponse,{}};
    switch(receipt->state){
    case AttemptState::Queued:case AttemptState::Running:return {S::Waiting,{}};
    case AttemptState::Rejected:return {S::Rejected,{}};
    case AttemptState::Failed:return {S::Failed,{}};
    case AttemptState::Expired:return {S::Expired,{}};
    case AttemptState::Verified:break;
    default:return {S::InvalidResponse,{}};
    }
    const auto scoreResponse=source.Get(*path+"/score",cancel);
    if(cancel.load())return {S::Cancelled,{}};
    const auto scoreStatus=HttpStatus(scoreResponse);
    if(scoreStatus!=S::Waiting)return {scoreStatus,{}};
    auto score=ParseVerifiedScore(scoreResponse,*receipt,keys);
    return score?ScoreResult{S::Verified,std::move(score)}:ScoreResult{S::InvalidResponse,{}};
}
#ifdef _WIN32
ScoreResult PollVerifiedScore(net::HttpsTransport& transport,std::string_view bearer,
    const AttemptReceipt& attempt,std::size_t keys,const std::atomic_bool& cancel){
    if(!net::ValidBearer(bearer))return {S::Unauthorized,{}};
    class Source final : public ScoreSource {
    public:
        Source(net::HttpsTransport& t,std::string_view b):transport(t),bearer(b){}
        net::HttpResult Get(std::string_view path,const std::atomic_bool& cancel) override {
            return transport.Get(path,bearer,AttemptResponseLimit,cancel);
        }
        net::HttpsTransport& transport;
        std::string_view bearer;
    } source(transport,bearer);
    return PollVerifiedScore(source,attempt,keys,cancel);
}
#endif
}
