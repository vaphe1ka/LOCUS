#include "app/online_review.h"
#include "core/strict_json.h"
#include "core/utf8.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <type_traits>

namespace locus::app::online {
namespace {
using Json=nlohmann::json;
constexpr auto MaxVersion=static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
bool Uuid(std::string_view s){return bool(PackagePath(s));}
bool Name(std::string_view s,std::size_t n=256){return core::utf8::ValidName(s,n,1024);}
bool Version(const Json& j,const char* key){return j.at(key).is_number_unsigned()&&j.at(key).get<std::uint64_t>()<=MaxVersion;}
bool Finite(double x,double low,double high){return std::isfinite(x)&&x>=low&&x<=high;}
bool Count(const Json& j,const char* key,int max){
    return j.at(key).is_number_unsigned()&&j.at(key).get<std::uint64_t>()<=static_cast<unsigned>(max);
}
std::optional<Json> JsonBody(const net::HttpResult& r){
    if(ReviewHttpStatus(r)!=FetchStatus::Success||r.body.empty()||r.body.size()>ReviewResponseLimit||
        (r.contentType!="application/json"&&r.contentType!="application/json; charset=utf-8"))return {};
    std::string error;if(!core::detail::ValidateJsonStructure(r.body,error))return {};
    auto j=Json::parse(r.body,nullptr,false);if(!j.is_object())return {};return j;
}
std::string NullableString(const Json& j,const char* key){return j.at(key).is_null()?std::string{}:j.at(key).get<std::string>();}
std::string ScoreState(const ScoreModerationState& s){return s.rankApproved?"approved":s.boardApproved?"public":"private";}
std::optional<std::string> ScoreNext(const ScoreModerationState& s,std::string_view op){
    if(op=="publish"&&!s.boardApproved)return "public";
    if(op=="approve"&&!s.rankApproved)return "approved";
    if(op=="revoke"&&s.boardApproved)return "private";
    return {};
}
ModerationKind Kind(const ModerationEntry& e){
    return std::visit([](const auto& value){
        using T=std::decay_t<decltype(value)>;
        if constexpr(std::is_same_v<T,SetModerationState>)return ModerationKind::Set;
        else if constexpr(std::is_same_v<T,AccountModerationState>)return ModerationKind::Account;
        else if constexpr(std::is_same_v<T,ReportModerationState>)return ModerationKind::Report;
        else return ModerationKind::Score;
    },e);
}
bool Valid(const ModerationEntry& e){
    return std::visit([](const auto& v){
        using T=std::decay_t<decltype(v)>;
        if constexpr(std::is_same_v<T,SetModerationState>)return Uuid(v.setId)&&Uuid(v.publicationId)&&Uuid(v.ownerId)&&Name(v.title)&&
            v.version<=MaxVersion&&((v.visibility=="held"&&(v.heldFrom.empty()||v.heldFrom=="published"||v.heldFrom=="withdrawn"))||
            ((v.visibility=="published"||v.visibility=="withdrawn")&&v.heldFrom.empty()));
        else if constexpr(std::is_same_v<T,AccountModerationState>)return Uuid(v.playerId)&&Name(v.displayName,64)&&
            v.version<=MaxVersion&&(v.reason.empty()||ValidReviewReason(v.reason))&&(!v.active||v.reason.empty());
        else if constexpr(std::is_same_v<T,ReportModerationState>)return Uuid(v.id)&&Uuid(v.reporterId)&&Uuid(v.requestId)&&Uuid(v.targetId)&&
            Uuid(v.subjectId)&&ValidReviewReason(v.reason)&&v.version<=MaxVersion&&
            (v.target=="revision"||v.target=="player"||v.target=="score")&&
            (v.state=="open"||v.state=="resolved"||v.state=="dismissed"||(v.state=="appealed"&&v.appealed));
        else return Uuid(v.attemptId)&&Uuid(v.playerId)&&Uuid(v.revisionId)&&
            net::ValidDownloadIdentity({v.replayBytes,v.replaySha256})&&v.replayBytes>=36&&v.replayBytes<=18000036&&
            v.ratePercent>=50&&v.ratePercent<=150&&v.modFlags>=0&&v.modFlags<=511&&
            v.perfect>=0&&v.good>=0&&v.bad>=0&&v.miss>=0&&
            static_cast<std::int64_t>(v.perfect)+v.good+v.bad+v.miss<=2000000&&
            v.perfect+v.good+v.bad+v.miss>0&&v.maxCombo>=0&&v.maxCombo<=v.perfect+v.good+v.bad&&
            Finite(v.accuracy,0,100)&&Finite(v.pp,0,std::numeric_limits<double>::max())&&
            (!v.rankApproved||v.boardApproved)&&
            (v.meanErrorMs.has_value()==v.unstableRate.has_value())&&
            (v.meanErrorMs?(std::isfinite(*v.meanErrorMs)&&Finite(*v.unstableRate,0,std::numeric_limits<double>::max())&&v.histogram.size()==36):v.histogram.empty())&&
            std::all_of(v.histogram.begin(),v.histogram.end(),[](int n){return n>=0&&n<=2000000;})&&
            (v.riskFlags.empty()||(v.riskFlags.size()==1&&v.riskFlags.front()=="shared-replay-digest"));
    },e);
}
std::optional<ModerationEntry> ParseEntry(const Json& j,ModerationKind kind){
    if(!j.is_object())return {};
    ModerationEntry e;
    if(kind==ModerationKind::Set){
        if(j.size()!=7||!Version(j,"visibilityVersion"))return {};
        e=SetModerationState{j.at("setId").get<std::string>(),j.at("publicationId").get<std::string>(),
            j.at("ownerId").get<std::string>(),j.at("title").get<std::string>(),j.at("visibility").get<std::string>(),
            NullableString(j,"heldFrom"),j.at("visibilityVersion").get<std::uint64_t>()};
    }else if(kind==ModerationKind::Account){
        if(j.size()!=5||!Version(j,"version"))return {};
        e=AccountModerationState{j.at("playerId").get<std::string>(),j.at("displayName").get<std::string>(),
            NullableString(j,"reason"),j.at("active").get<bool>(),j.at("version").get<std::uint64_t>()};
    }else if(kind==ModerationKind::Report||kind==ModerationKind::OwnReport){
        if(j.size()!=12||!Version(j,"version")||!j.at("evidence").is_object()||j.at("evidence").dump().size()>4096||
            !j.at("createdAt").is_string()||!j.at("changedAt").is_string())return {};
        const auto target=j.at("target").get<std::string>();
        const auto& evidence=j.at("evidence");
        const auto subject=evidence.at(target=="revision"?"ownerId":"playerId").get<std::string>();
        const auto id=j.at("targetId").get<std::string>();
        if(evidence.at(target=="revision"?"revisionId":target=="score"?"attemptId":"playerId").get<std::string>()!=id)return {};
        e=ReportModerationState{j.at("id").get<std::string>(),j.at("reporterId").get<std::string>(),
            j.at("requestId").get<std::string>(),target,id,j.at("reason").get<std::string>(),j.at("state").get<std::string>(),
            subject,j.at("appealed").get<bool>(),j.at("version").get<std::uint64_t>()};
    }else{
        if(j.size()!=20||!j.at("replayBytes").is_number_unsigned()||!Count(j,"ratePercent",150)||!Count(j,"modFlags",511))return {};
        for(const char* k:{"perfect","good","bad","miss","maxCombo"})if(!Count(j,k,2000000))return {};
        ScoreModerationState v;
        v.attemptId=j.at("attemptId").get<std::string>();v.playerId=j.at("playerId").get<std::string>();
        v.revisionId=j.at("revisionId").get<std::string>();v.replaySha256=j.at("replaySha256").get<std::string>();
        v.replayBytes=j.at("replayBytes").get<std::uint64_t>();v.ratePercent=j.at("ratePercent").get<int>();v.modFlags=j.at("modFlags").get<int>();
        v.perfect=j.at("perfect").get<int>();v.good=j.at("good").get<int>();v.bad=j.at("bad").get<int>();v.miss=j.at("miss").get<int>();
        v.maxCombo=j.at("maxCombo").get<int>();v.accuracy=j.at("accuracyPercent").get<double>();v.pp=j.at("pp").get<double>();
        if(!j.at("meanErrorMs").is_null())v.meanErrorMs=j.at("meanErrorMs").get<double>();
        if(!j.at("unstableRate").is_null())v.unstableRate=j.at("unstableRate").get<double>();
        if(!j.at("histogram").is_null()){
            if(!j.at("histogram").is_array()||j.at("histogram").size()!=36)return {};
            for(const auto& n:j.at("histogram")){
                if(!n.is_number_unsigned()||n.get<std::uint64_t>()>2000000)return {};
                v.histogram.push_back(n.get<int>());
            }
        }
        v.boardApproved=j.at("boardApproved").get<bool>();v.rankApproved=j.at("rankApproved").get<bool>();
        if(!j.at("riskFlags").is_array()||j.at("riskFlags").size()>1)return {};
        v.riskFlags=j.at("riskFlags").get<std::vector<std::string>>();e=std::move(v);
    }
    if(!Valid(e))return {};return e;
}
bool TransitionMatches(const ModerationEntry& actual,const ModerationDecision& d){
    if(Kind(actual)!=Kind(d.base)||ModerationId(actual)!=ModerationId(d.base))return false;
    return std::visit([&](const auto& base){
        using T=std::decay_t<decltype(base)>;const auto& v=std::get<T>(actual);
        if constexpr(std::is_same_v<T,SetModerationState>)return v.version==base.version+1&&v.publicationId==base.publicationId&&
            v.ownerId==base.ownerId&&(d.operation=="hold"?v.visibility=="held"&&v.heldFrom==base.visibility:
                v.visibility==base.heldFrom&&v.heldFrom.empty());
        else if constexpr(std::is_same_v<T,AccountModerationState>)return v.version==base.version+1&&
            v.active==(d.operation=="reinstate")&&(v.active?v.reason.empty():v.reason==d.reason);
        else if constexpr(std::is_same_v<T,ReportModerationState>)return v.version==base.version+1&&
            v.state==(d.operation=="appeal"?"appealed":d.operation=="resolve"?"resolved":"dismissed")&&
            v.appealed==(base.appealed||d.operation=="appeal")&&v.targetId==base.targetId&&v.reporterId==base.reporterId&&
            v.requestId==base.requestId&&v.subjectId==base.subjectId&&v.target==base.target&&v.reason==base.reason;
        else return ScoreNext(base,d.operation)==ScoreState(v)&&v.playerId==base.playerId&&v.revisionId==base.revisionId&&
            v.replaySha256==base.replaySha256&&v.replayBytes==base.replayBytes;
    },d.base);
}
}
const std::string& ModerationId(const ModerationEntry& e){
    return std::visit([](const auto& v)->const std::string&{
        using T=std::decay_t<decltype(v)>;
        if constexpr(std::is_same_v<T,SetModerationState>)return v.setId;
        else if constexpr(std::is_same_v<T,AccountModerationState>)return v.playerId;
        else if constexpr(std::is_same_v<T,ReportModerationState>)return v.id;
        else return v.attemptId;
    },e);
}
const std::string& ModerationKey(ModerationKind kind,const ModerationEntry& e){
    if(kind==ModerationKind::OwnReport)
        if(const auto* report=std::get_if<ReportModerationState>(&e))return report->requestId;
    return ModerationId(e);
}
std::string_view ReportTargetName(ReportTarget t){
    switch(t){case ReportTarget::Revision:return "revision";case ReportTarget::Player:return "player";case ReportTarget::Score:return "score";}
    return {};
}
bool ValidReportSubmission(const ReportSubmission& s){
    return !ReportTargetName(s.target).empty()&&Uuid(s.targetId)&&ValidReviewReason(s.reason);
}
std::string ModerationLabel(const ModerationEntry& e){
    return std::visit([](const auto& v)->std::string{
        using T=std::decay_t<decltype(v)>;
        if constexpr(std::is_same_v<T,SetModerationState>)return v.visibility+" / "+v.title;
        else if constexpr(std::is_same_v<T,AccountModerationState>)return std::string(v.active?"active":"suspended")+" / "+v.displayName;
        else if constexpr(std::is_same_v<T,ReportModerationState>)return v.state+" / "+v.target+" / "+v.reason;
        else return ScoreState(v)+" / "+std::to_string(v.accuracy)+"% / "+v.attemptId;
    },e);
}
std::string ModerationDetails(const ModerationEntry& e){
    return ModerationLabel(e)+std::visit([](const auto& v)->std::string{
        using T=std::decay_t<decltype(v)>;
        if constexpr(std::is_same_v<T,SetModerationState>)return " / set "+v.setId+" / V"+std::to_string(v.version)+(v.heldFrom.empty()?"":" / prior "+v.heldFrom);
        else if constexpr(std::is_same_v<T,AccountModerationState>)return " / "+v.playerId+" / V"+std::to_string(v.version)+" / "+v.reason;
        else if constexpr(std::is_same_v<T,ReportModerationState>)return " / target "+v.targetId+" / reporter "+v.reporterId+" / V"+std::to_string(v.version);
        else return " / "+std::to_string(v.pp)+" PP / "+std::to_string(v.maxCombo)+" combo / P-G-B-M "+
            std::to_string(v.perfect)+"-"+std::to_string(v.good)+"-"+std::to_string(v.bad)+"-"+std::to_string(v.miss)+
            " / rate "+std::to_string(v.ratePercent)+"% / mods "+std::to_string(v.modFlags)+
            (v.unstableRate?" / UR "+std::to_string(*v.unstableRate):"")+
            (v.riskFlags.empty()?"":" / shared replay digest (review signal)");
    },e);
}
bool CanReadModeration(ModerationKind k,unsigned roles){
    if(k==ModerationKind::OwnReport)return true;
    if(k==ModerationKind::Account)return bool(roles&(ReviewModerator|ReviewAdministrator));
    if(k==ModerationKind::Score)return bool(roles&(ReviewModerator|ReviewReviewer));
    return bool(roles&ReviewModerator);
}
bool CanModerate(const ModerationEntry& e,std::string_view actor,unsigned roles,std::string_view op){
    if(actor.empty()||!Valid(e)||!CanReadModeration(Kind(e),roles))return false;
    return std::visit([&](const auto& v){
        using T=std::decay_t<decltype(v)>;
        if constexpr(std::is_same_v<T,SetModerationState>)return v.version<MaxVersion&&
            ((op=="hold"&&v.visibility!="held")||(op=="release"&&v.visibility=="held"&&!v.heldFrom.empty()&&actor!=v.ownerId));
        else if constexpr(std::is_same_v<T,AccountModerationState>)return v.version<MaxVersion&&actor!=v.playerId&&
            ((op=="suspend"&&v.active)||(op=="reinstate"&&!v.active));
        else if constexpr(std::is_same_v<T,ReportModerationState>)return v.version<MaxVersion&&
            actor!=v.reporterId&&actor!=v.subjectId&&(v.state=="open"||v.state=="appealed")&&(op=="resolve"||op=="dismiss");
        else return bool(ScoreNext(v,op))&&(op=="revoke"||(actor!=v.playerId&&bool(roles&ReviewReviewer)));
    },e);
}
bool CanDecideModeration(ModerationKind kind,const ModerationEntry& e,std::string_view actor,unsigned roles,std::string_view op){
    if(kind!=ModerationKind::OwnReport)return Kind(e)==kind&&CanModerate(e,actor,roles,op);
    const auto* report=std::get_if<ReportModerationState>(&e);
    return report&&Valid(e)&&actor==report->reporterId&&report->version<MaxVersion&&!report->appealed&&
        (report->state=="resolved"||report->state=="dismissed")&&op=="appeal";
}
std::optional<std::string> ModerationPath(const ModerationRequest& q){
    const char* root=q.kind==ModerationKind::Set?"sets":q.kind==ModerationKind::Account?"accounts":
        q.kind==ModerationKind::Report?"reports":"score-evidence";
    auto path=q.kind==ModerationKind::OwnReport?std::string("/api/v1/reports"):std::string("/api/v1/moderation/")+root;
    if(q.submission&&(q.kind!=ModerationKind::OwnReport||q.decision||q.queue||!ValidReportSubmission(*q.submission)))return {};
    if(q.queue){
        if(q.decision||!q.targetId.empty()||(!q.after.empty()&&!Uuid(q.after)))return {};
        if(q.kind==ModerationKind::Set)path+="/held";
        if(q.kind==ModerationKind::Account)path+="/suspended";
        path+="?limit="+std::to_string(ReviewPageLimit);if(!q.after.empty())path+="&after="+q.after;
        return path;
    }
    if(!Uuid(q.targetId)||!q.after.empty())return {};
    return path+"/"+q.targetId;
}
std::optional<std::string> ModerationBody(const ModerationRequest& q){
    if(!ModerationPath(q))return {};
    if(q.submission)return Json{{"target",ReportTargetName(q.submission->target)},{"targetId",q.submission->targetId},
        {"reason",q.submission->reason}}.dump();
    if(!q.decision)return {};
    const auto& d=*q.decision;
    const auto kind=q.kind==ModerationKind::OwnReport?ModerationKind::Report:q.kind;
    if(Kind(d.base)!=kind||ModerationKey(q.kind,d.base)!=q.targetId||!Valid(d.base)||!ValidReviewReason(d.reason))return {};
    // Authorization is checked separately against the real actor. Validate
    // transitions here without substituting an invented player identity.
    return std::visit([&](const auto& v)->std::optional<std::string>{
        using T=std::decay_t<decltype(v)>;const auto& op=d.operation;
        if constexpr(std::is_same_v<T,ScoreModerationState>){
            if(!ScoreNext(v,op))return {};
            return Json{{"operation",op},{"expectedState",ScoreState(v)},{"reason",d.reason}}.dump();
        }else{
            if(v.version==MaxVersion)return {};
            Json body={{"expectedVersion",v.version},{"reason",d.reason}};
            if constexpr(std::is_same_v<T,SetModerationState>){
                if(!((op=="hold"&&v.visibility!="held")||(op=="release"&&v.visibility=="held"&&!v.heldFrom.empty())))return {};
                body["operation"]=op;body["publicationId"]=v.publicationId;
            }else if constexpr(std::is_same_v<T,AccountModerationState>){
                if(!((op=="suspend"&&v.active)||(op=="reinstate"&&!v.active)))return {};
                body["active"]=op=="reinstate";
            }else{
                if(q.kind==ModerationKind::OwnReport){
                    if(op!="appeal"||v.appealed||(v.state!="resolved"&&v.state!="dismissed"))return {};
                }else{
                    if((v.state!="open"&&v.state!="appealed")||(op!="resolve"&&op!="dismiss"))return {};
                    body["operation"]=op;
                }
            }
            return body.dump();
        }
    },d.base);
}
std::optional<std::string> ModerationScoreDecisionPath(const ModerationRequest& q){
    if(q.kind!=ModerationKind::Score||!ModerationBody(q))return {};
    return "/api/v1/moderation/ranking/score/"+q.targetId;
}
bool ValidateScoreDecisionAck(const net::HttpResult& r,const ModerationRequest& q){
    if(!ModerationScoreDecisionPath(q))return false;
    auto j=JsonBody(r);if(!j||j->size()!=3)return false;
    try{return j->at("id").get<std::string>()==q.targetId&&j->at("target").get<std::string>()=="score"&&
        ScoreNext(std::get<ScoreModerationState>(q.decision->base),q.decision->operation)==j->at("state").get<std::string>();}
    catch(const Json::exception&){return false;}
}
bool MatchesModerationPage(const ModerationPage& page,const ModerationRequest& q,unsigned roles){
    if(!ModerationPath(q)||page.kind!=q.kind||!CanReadModeration(q.kind,roles))return false;
    const auto kind=q.kind==ModerationKind::OwnReport?ModerationKind::Report:q.kind;
    if(q.queue){
        if(page.items.size()>ReviewPageLimit)return false;
        auto previous=q.after;
        for(const auto& e:page.items){
            if(Kind(e)!=kind||!Valid(e)||(!previous.empty()&&ModerationKey(q.kind,e)<=previous))return false;
            previous=ModerationKey(q.kind,e);
            if(const auto* v=std::get_if<SetModerationState>(&e);v&&v->visibility!="held")return false;
            if(const auto* v=std::get_if<AccountModerationState>(&e);v&&v->active)return false;
            if(const auto* v=std::get_if<ReportModerationState>(&e);v&&q.kind==ModerationKind::Report&&v->state!="open"&&v->state!="appealed")return false;
            if(const auto* v=std::get_if<ScoreModerationState>(&e);v&&v->boardApproved)return false;
        }
        return page.next.empty()||(page.items.size()==ReviewPageLimit&&page.next==previous);
    }
    if(page.items.size()!=1||!page.next.empty())return false;
    const auto& e=page.items.front();
    if(Kind(e)!=kind||!Valid(e)||ModerationKey(q.kind,e)!=q.targetId)return false;
    if(q.submission){
        const auto& report=std::get<ReportModerationState>(e);
        return report.target==ReportTargetName(q.submission->target)&&report.targetId==q.submission->targetId&&
            report.reason==q.submission->reason;
    }
    return !q.decision||(ModerationBody(q)&&TransitionMatches(e,*q.decision));
}
std::optional<ModerationPage> ParseModeration(const net::HttpResult& response,const ModerationRequest& q,unsigned roles){
    auto j=JsonBody(response);if(!j)return {};
    try{
        ModerationPage page;page.kind=q.kind;
        if(q.queue){
            if(j->size()!=2||!j->at("items").is_array()||j->at("items").size()>ReviewPageLimit)return {};
            for(const auto& row:j->at("items")){
                auto e=ParseEntry(row,q.kind);if(!e)return {};page.items.push_back(std::move(*e));
            }
            page.next=NullableString(*j,"next");
        }else{
            auto e=ParseEntry(*j,q.kind);if(!e)return {};page.items.push_back(std::move(*e));
        }
        if(!MatchesModerationPage(page,q,roles))return {};return page;
    }catch(const Json::exception&){return {};}
}
}
