#include "app/online_attempt.h"
#include "core/performance.h"
#include "core/strict_json.h"
#include "core/replay.h"
#include <array>
#include <limits>

namespace locus::app::online {
namespace {
using Json=nlohmann::json;
bool ValidRequest(const AttemptRequest& r) {
    return AttemptPath(r.requestId)&&PackagePath(r.revisionId)&&
        net::ValidDownloadIdentity({1,r.gameplaySha256})&&r.audioDurationMs>=1&&r.audioDurationMs<=86400000&&
        core::ValidModRate(r.ratePercent)&&core::ValidModFlags(r.modFlags)&&!core::Assisted(r.modFlags);
}
bool Unsigned(const Json& j,const char* name,std::uint64_t max) {
    const auto& value=j.at(name);
    return value.is_number_unsigned()&&value.get<std::uint64_t>()<=max;
}
// System.Text.Json emits UTC timestamps with up to seven fractional digits.
// Validate Gregorian dates without locale, timezone or device-clock reliance.
// Count 100ns ticks from year 1; year 9999 remains within int64.
std::optional<std::int64_t> UtcTicks(std::string_view s) {
    if(s.size()<20||s.size()>28||s[4]!='-'||s[7]!='-'||s[10]!='T'||
        s[13]!=':'||s[16]!=':'||s.back()!='Z') return {};
    auto number=[&](std::size_t offset,std::size_t count)->int {
        int n=0;
        for(std::size_t i=offset;i<offset+count;++i) {
            if(s[i]<'0'||s[i]>'9') return -1;
            n=n*10+s[i]-'0';
        }
        return n;
    };
    const int y=number(0,4),m=number(5,2),d=number(8,2),
        hour=number(11,2),minute=number(14,2),second=number(17,2);
    if(y<1||m<1||m>12||d<1||hour<0||hour>23||minute<0||minute>59||second<0||second>59) return {};
    const bool leap=y%4==0&&(y%100!=0||y%400==0);
    const std::array<int,12> months{31,leap?29:28,31,30,31,30,31,31,30,31,30,31};
    if(d>months[static_cast<std::size_t>(m-1)]) return {};
    std::int64_t days=365LL*(y-1)+(y-1)/4-(y-1)/100+(y-1)/400+d-1;
    for(int i=1;i<m;++i) days+=months[static_cast<std::size_t>(i-1)];
    int fraction=0;
    if(s.size()!=20) {
        if(s[19]!='.'||s.size()<22) return {};
        const auto digits=s.size()-21;
        fraction=number(20,digits);
        if(fraction<0) return {};
        for(auto i=digits;i<7;++i) fraction*=10;
    }
    return ((days*24+hour)*60*60+minute*60+second)*10000000LL+fraction;
}
std::optional<AttemptState> State(std::string_view state) {
    if(state=="issued") return AttemptState::Issued;
    if(state=="expired") return AttemptState::Expired;
    if(state=="revoked") return AttemptState::Revoked;
    if(state=="abandoned") return AttemptState::Abandoned;
    if(state=="uploading") return AttemptState::Uploading;
    if(state=="retryable") return AttemptState::Retryable;
    if(state=="queued") return AttemptState::Queued;
    if(state=="running") return AttemptState::Running;
    if(state=="verified") return AttemptState::Verified;
    if(state=="rejected") return AttemptState::Rejected;
    if(state=="failed") return AttemptState::Failed;
    return {};
}
}
std::optional<AttemptRequest> MakeAttemptRequest(const Revision& revision,std::string_view id,
                                                 int rate,core::ModFlags flags) {
    if(!ValidRevision(revision))return {};
    AttemptRequest r{std::string(id),revision.revisionId,revision.gameplaySha256,
        revision.audioDurationMs,rate,flags};
    if(!ValidRequest(r))return {};
    return r;
}
std::optional<std::string> AttemptPath(std::string_view id) {
    if(!PackagePath(id))return {};
    return "/api/v1/attempts/"+std::string(id);
}
std::optional<std::string> EncodeAttemptRequest(const AttemptRequest& r) {
    if(!ValidRequest(r))return {};
    return Json{{"revisionId",r.revisionId},{"ratePercent",r.ratePercent},{"modFlags",r.modFlags}}.dump();
}
core::PlayMods AttemptReceipt::Mods() const noexcept {
    core::PlayMods mods;
    mods.flags=request.modFlags;mods.randomSeed=modSeed;
    mods.SetRatePercent(request.ratePercent);
    return mods;
}
std::optional<AttemptReceipt> ParseAttemptReceipt(const net::HttpResult& response,const AttemptRequest& expected,
    bool requireCurrentRules) {
    if(!ValidRequest(expected)||response.error!=net::HttpError::None||
        (response.status!=200&&response.status!=201&&response.status!=202)||
        (response.contentType!="application/json"&&response.contentType!="application/json; charset=utf-8")||
        response.body.empty()||response.body.size()>AttemptResponseLimit) return {};
    std::string error;
    if(!core::detail::ValidateJsonStructure(response.body,error))return {};
    const auto j=Json::parse(response.body,nullptr,false);
    if(!j.is_object()||j.size()!=16)return {};
    try {
        for(const char* key:{"audioDurationMs","ratePercent","modFlags","modSeed","judgementVersion",
            "difficultyVersion","performanceVersion"})
            if(!Unsigned(j,key,std::numeric_limits<std::uint32_t>::max()))return {};
        if(j.at("requestId").get<std::string>()!=expected.requestId||
            j.at("revisionId").get<std::string>()!=expected.revisionId||
            j.at("gameplaySha256").get<std::string>()!=expected.gameplaySha256||
            j.at("audioDurationMs").get<std::uint64_t>()!=expected.audioDurationMs||
            j.at("ratePercent").get<std::uint64_t>()!=static_cast<std::uint64_t>(expected.ratePercent)||
            j.at("modFlags").get<std::uint64_t>()!=expected.modFlags) return {};
        for(const char* key:{"judgementVersion","difficultyVersion","performanceVersion"})
            if(!Unsigned(j,key,std::numeric_limits<int>::max())||j.at(key)==0)return {};
        if(requireCurrentRules&&(
            j.at("judgementVersion").get<std::uint64_t>()!=core::kJudgementRulesVersion||
            j.at("difficultyVersion").get<std::uint64_t>()!=core::kChartDifficultyVersion||
            j.at("performanceVersion").get<std::uint64_t>()!=core::kPerformanceVersion))return {};
        AttemptReceipt receipt;
        receipt.request=expected;
        receipt.id=j.at("id").get<std::string>();
        receipt.modSeed=j.at("modSeed").get<std::uint32_t>();
        receipt.judgementVersion=j.at("judgementVersion").get<int>();
        receipt.difficultyVersion=j.at("difficultyVersion").get<int>();
        receipt.performanceVersion=j.at("performanceVersion").get<int>();
        if(!AttemptPath(receipt.id)||(!core::HasMod(expected.modFlags,core::PlayMod::Random)&&receipt.modSeed!=0))return {};
        receipt.issuedAt=j.at("issuedAt").get<std::string>();
        receipt.expiresAt=j.at("expiresAt").get<std::string>();
        const auto issued=UtcTicks(receipt.issuedAt),expires=UtcTicks(receipt.expiresAt);
        if(!issued||!expires||*expires<=*issued||*expires-*issued!=72LL*60*60*10000000)return {};
        const auto state=State(j.at("state").get<std::string>());
        if(!state)return {};
        receipt.state=*state;
        // An expired attempt can have a frozen reference from an interrupted
        // upload. Issued never has one, and retryable always has one.
        if(*state==AttemptState::Issued||*state==AttemptState::Abandoned||
            ((*state==AttemptState::Expired||*state==AttemptState::Revoked)&&j.at("replayBytes").is_null())) {
            if(!j.at("replayBytes").is_null()||!j.at("replaySha256").is_null())return {};
        } else {
            if(!Unsigned(j,"replayBytes",core::kMaxReplayBytes))return {};
            net::DownloadIdentity replay{j.at("replayBytes").get<std::uint64_t>(),j.at("replaySha256").get<std::string>()};
            if(!net::ValidDownloadIdentity(replay))return {};
            receipt.replay=std::move(replay);
        }
        return receipt;
    } catch(const Json::exception&) {return {};}
}
AttemptResult ReadIssuedAttempt(const net::HttpResult& response,const AttemptRequest& expected) {
    if(!ValidRequest(expected))return {AttemptStatus::InvalidRequest,{}};
    if(response.error==net::HttpError::Cancelled)return {AttemptStatus::Cancelled,{}};
    if(response.error!=net::HttpError::None)return {AttemptStatus::TransportFailed,{}};
    switch(response.status) {
    case 401: case 403:return {AttemptStatus::Unauthorized,{}};
    case 404:return {AttemptStatus::Unavailable,{}};
    case 409:return {AttemptStatus::Conflict,{}};
    case 429:return {AttemptStatus::RateLimited,{}};
    case 200: case 201: {
        auto receipt=ParseAttemptReceipt(response,expected);
        if(!receipt)return {AttemptStatus::InvalidResponse,{}};
        if(receipt->state!=AttemptState::Issued)return {AttemptStatus::NotIssued,{}};
        return {AttemptStatus::Success,std::move(receipt)};
    }
    default:return {AttemptStatus::TransportFailed,{}};
    }
}
#ifdef _WIN32
AttemptResult IssueAttempt(net::HttpsTransport& transport,std::string_view bearer,
                           const AttemptRequest& request,const std::atomic_bool& cancel) {
    const auto body=EncodeAttemptRequest(request),path=AttemptPath(request.requestId);
    if(!body||!path||!net::ValidBearer(bearer))return {AttemptStatus::InvalidRequest,{}};
    const auto response=transport.PutJson(*path,bearer,*body,AttemptResponseLimit,cancel);
    if(cancel.load())return {AttemptStatus::Cancelled,{}};
    return ReadIssuedAttempt(response,request);
}
#endif
}
