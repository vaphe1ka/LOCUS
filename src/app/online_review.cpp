#include "app/online_review.h"
#include "core/strict_json.h"
#include "core/utf8.h"
#include <limits>
#include <set>

namespace locus::app::online {
namespace {
using Json=nlohmann::json;
constexpr unsigned AllCapabilities=ReviewAdministrator|ReviewModerator|ReviewReviewer;
constexpr auto MaxVersion=static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
bool KnownStatus(std::string_view s){return s=="unranked"||s=="pending"||s=="qualified"||s=="ranked"||s=="loved";}
bool ValidState(const ReviewState& s){
    return PackagePath(s.competitionId)&&PackagePath(s.revisionId)&&PackagePath(s.ownerId)&&PackagePath(s.setId)&&
        core::utf8::ValidName(s.title,256,1024)&&core::utf8::ValidName(s.difficulty,1024,1024)&&
        KnownStatus(s.status)&&s.version<=MaxVersion;
}
bool Whitespace(std::uint32_t c){
    return c==' '||c==0x85||c==0xa0||c==0x1680||(c>=0x2000&&c<=0x200a)||
        c==0x2028||c==0x2029||c==0x202f||c==0x205f||c==0x3000;
}
std::optional<Json> Body(const net::HttpResult& r,std::size_t limit){
    if(ReviewHttpStatus(r)!=FetchStatus::Success||r.body.empty()||r.body.size()>limit||
        (r.contentType!="application/json"&&r.contentType!="application/json; charset=utf-8"))return {};
    std::string error;
    if(!core::detail::ValidateJsonStructure(r.body,error))return {};
    auto j=Json::parse(r.body,nullptr,false);if(!j.is_object())return {};return j;
}
std::optional<ReviewState> ParseState(const Json& j){
    if(!j.is_object()||j.size()!=8||!j.at("version").is_number_unsigned())return {};
    ReviewState s{j.at("competitionId").get<std::string>(),j.at("revisionId").get<std::string>(),
        j.at("ownerId").get<std::string>(),j.at("setId").get<std::string>(),j.at("title").get<std::string>(),
        j.at("difficulty").get<std::string>(),j.at("status").get<std::string>(),j.at("version").get<std::uint64_t>()};
    if(!ValidState(s))return {};return s;
}
}
bool ValidReviewReason(std::string_view reason){
    if(!core::utf8::ValidName(reason,256,1024))return false;
    std::size_t offset=0,units=0;std::uint32_t cp=0,first=0;
    while(offset<reason.size()){
        if(!core::utf8::Next(reason,offset,cp))return false;
        if(!units)first=cp;
        units+=cp>0xffff?2:1;
    }
    return units<=256&&!Whitespace(first)&&!Whitespace(cp);
}
std::optional<std::string_view> ReviewTransition(std::string_view s,std::string_view action){
    if(action=="submit"&&s=="unranked")return "pending";
    if(action=="withdraw"&&(s=="pending"||s=="qualified"))return "unranked";
    if(action=="qualify"&&s=="pending")return "qualified";
    if(action=="rank"&&s=="qualified")return "ranked";
    if(action=="love"&&(s=="pending"||s=="qualified"))return "loved";
    if(action=="reject"&&(s=="pending"||s=="qualified"))return "unranked";
    if(action=="unrank"&&(s=="ranked"||s=="loved"||s=="qualified"))return "unranked";
    return {};
}
bool CanReview(const ReviewState& s,std::string_view actor,unsigned roles,std::string_view action){
    if(actor.empty()||!ValidState(s)||s.version==MaxVersion||!ReviewTransition(s.status,action)||(roles&~AllCapabilities))return false;
    const bool owner=s.ownerId==actor;
    if(action=="submit"||action=="withdraw")return owner;
    if(action=="reject"||action=="unrank")return bool(roles&(ReviewModerator|ReviewReviewer));
    return !owner&&bool(roles&ReviewReviewer);
}
std::optional<std::string> ReviewPath(const ReviewRequest& q){
    if(q.moderation){
        if(q.queue||q.decision||!q.revisionId.empty()||!q.after.empty())return {};
        return ModerationPath(*q.moderation);
    }
    if(q.queue){
        if(q.decision||!q.revisionId.empty()||(!q.after.empty()&&!PackagePath(q.after)))return {};
        auto path=std::string("/api/v1/moderation/reviews?limit=")+std::to_string(ReviewPageLimit);
        if(!q.after.empty())path+="&after="+q.after;
        return path;
    }
    if(!PackagePath(q.revisionId)||!q.after.empty())return {};
    return "/api/v1/revisions/"+q.revisionId+"/competition";
}
std::optional<std::string> ReviewBody(const ReviewRequest& q){
    if(!ReviewPath(q))return {};
    if(q.moderation)return ModerationBody(*q.moderation);
    if(!q.decision)return {};
    const auto& d=*q.decision;
    if(!ValidState(d.base)||d.base.revisionId!=q.revisionId||d.base.version==MaxVersion||
        !ReviewTransition(d.base.status,d.operation)||!ValidReviewReason(d.reason))return {};
    return Json{{"operation",d.operation},{"expectedVersion",d.base.version},{"reason",d.reason}}.dump();
}
FetchStatus ReviewHttpStatus(const net::HttpResult& r){
    using F=FetchStatus;
    if(r.error==net::HttpError::Cancelled)return F::Cancelled;
    if(r.error!=net::HttpError::None)return F::TransportFailed;
    switch(r.status){case 200:case 201:return F::Success;case 401:case 403:return F::Unauthorized;
    case 404:case 409:return F::Unavailable;case 429:return F::RateLimited;default:return F::TransportFailed;}
}
std::optional<unsigned> ParseReviewCapabilities(const net::HttpResult& response){
    if(response.status!=200)return {};
    const auto j=Body(response,8192);
    if(!j||j->size()!=1)return {};
    try{
        const auto& items=j->at("items");if(!items.is_array()||items.size()>3)return {};
        unsigned result=0;
        for(const auto& v:items){
            auto role=v.get<std::string>();
            const unsigned bit=role=="administrator"?ReviewAdministrator:role=="moderator"?ReviewModerator:
                role=="ranking-reviewer"?ReviewReviewer:0;
            if(!bit||(result&bit))return {};result|=bit;
        }
        return result;
    }catch(const Json::exception&){return {};}
}
bool MatchesReviewPage(const ReviewPage& page,const ReviewRequest& q){
    if(!ReviewPath(q)||(page.capabilities&~AllCapabilities))return false;
    if(q.moderation)return page.moderation&&page.items.empty()&&page.queue==q.moderation->queue&&
        page.next==page.moderation->next&&MatchesModerationPage(*page.moderation,*q.moderation,page.capabilities);
    if(page.moderation||page.queue!=q.queue)return false;
    if(q.queue){
        if(!(page.capabilities&(ReviewModerator|ReviewReviewer))||page.items.size()>ReviewPageLimit)return false;
        std::set<std::string> revisions;
        auto previous=q.after;
        for(const auto& row:page.items){
            if(!ValidState(row)||(row.status!="pending"&&row.status!="qualified")||
                (!previous.empty()&&row.competitionId<=previous)||!revisions.insert(row.revisionId).second)return false;
            previous=row.competitionId;
        }
        return page.next.empty()||(page.items.size()==ReviewPageLimit&&page.next==previous);
    }
    if(page.items.size()!=1||!page.next.empty())return false;
    const auto& row=page.items.front();
    if(!ValidState(row)||row.revisionId!=q.revisionId)return false;
    if(!q.decision)return true;
    const auto& d=*q.decision;
    const auto expected=ReviewTransition(d.base.status,d.operation);
    return ReviewBody(q)&&expected&&row.status==*expected&&row.version==d.base.version+1&&
        row.competitionId==d.base.competitionId&&row.ownerId==d.base.ownerId&&row.setId==d.base.setId;
}
ReviewResult ReadReview(const net::HttpResult& response,const ReviewRequest& q,unsigned roles){
    using F=FetchStatus;
    auto status=ReviewHttpStatus(response);
    if(status!=F::Success)return {status,{},response.error==net::HttpError::None&&response.status==409};
    if(response.status!=200&&!(response.status==201&&q.moderation&&q.moderation->submission))return {F::InvalidDescriptor,{}};
    if(q.moderation){
        auto value=ParseModeration(response,*q.moderation,roles);
        if(!value)return {F::InvalidDescriptor,{}};
        ReviewPage page;page.queue=q.moderation->queue;page.capabilities=roles;page.next=value->next;page.moderation=std::move(value);
        return {F::Success,std::move(page)};
    }
    auto j=Body(response,ReviewResponseLimit);if(!j)return {F::InvalidDescriptor,{}};
    try{
        ReviewPage page;page.queue=q.queue;page.capabilities=roles;
        if(q.queue){
            if(j->size()!=2||!j->at("items").is_array()||j->at("items").size()>ReviewPageLimit)return {F::InvalidDescriptor,{}};
            for(const auto& v:j->at("items")){
                auto row=ParseState(v);if(!row)return {F::InvalidDescriptor,{}};
                page.items.push_back(std::move(*row));
            }
            if(!j->at("next").is_null())page.next=j->at("next").get<std::string>();
        }else{
            auto row=ParseState(*j);if(!row)return {F::InvalidDescriptor,{}};
            page.items.push_back(std::move(*row));
        }
        if(!MatchesReviewPage(page,q))return {F::InvalidDescriptor,{}};
        return {F::Success,std::move(page)};
    }catch(const Json::exception&){return {F::InvalidDescriptor,{}};}
}
}
