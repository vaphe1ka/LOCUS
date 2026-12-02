#include "app/online_publication.h"
#include "core/strict_json.h"
#include "core/utf8.h"

namespace locus::app::online {
namespace {
using Json=nlohmann::json;
using S=PublicationStatus;
std::optional<PublicationState> State(std::string_view value) {
    if(value=="uploading")return PublicationState::Uploading;
    if(value=="retryable")return PublicationState::Retryable;
    if(value=="queued")return PublicationState::Queued;
    if(value=="running")return PublicationState::Running;
    if(value=="succeeded")return PublicationState::Succeeded;
    if(value=="rejected")return PublicationState::Rejected;
    if(value=="failed")return PublicationState::Failed;
    return {};
}
}
std::optional<std::string> OwnerSetPath(std::string_view id) {
    if(!core::utf8::ValidName(id,128,128))return {};
    return "/api/v1/me/sets?limit=1&authoringId="+net::FormEncode(id);
}
OwnerSetResult ReadOwnerSet(const net::HttpResult& response,std::string_view id) {
    using F=FetchStatus;
    if(!OwnerSetPath(id))return {F::InvalidDescriptor,{}};
    if(response.error==net::HttpError::Cancelled)return {F::Cancelled,{}};
    if(response.error!=net::HttpError::None)return {F::TransportFailed,{}};
    if(response.status==401||response.status==403)return {F::Unauthorized,{}};
    if(response.status==429)return {F::RateLimited,{}};
    if(response.status!=200)return {F::Unavailable,{}};
    if(response.body.empty()||response.body.size()>OwnerSetResponseLimit||
        (response.contentType!="application/json"&&response.contentType!="application/json; charset=utf-8"))
        return {F::InvalidDescriptor,{}};
    std::string error;
    if(!core::detail::ValidateJsonStructure(response.body,error))return {F::InvalidDescriptor,{}};
    const auto j=Json::parse(response.body,nullptr,false);
    try {
        if(!j.is_object()||j.size()!=2||!j.at("next").is_null())return {F::InvalidDescriptor,{}};
        const auto& items=j.at("items");
        if(!items.is_array()||items.size()>1)return {F::InvalidDescriptor,{}};
        if(items.empty())return {F::Success,{}};
        const auto& v=items[0];
        if(!v.is_object()||v.size()!=7)return {F::InvalidDescriptor,{}};
        OwnerSet row{v.at("setId").get<std::string>(),v.at("authoringId").get<std::string>(),
            v.at("publicationId").get<std::string>(),v.at("title").get<std::string>(),v.at("artist").get<std::string>(),
            v.at("visibility").get<std::string>(),v.at("visibilityVersion").get<std::uint64_t>()};
        if(!v.at("visibilityVersion").is_number_unsigned()||row.visibilityVersion>=0x7fffffffffffffffULL||
            (row.visibility!="published"&&row.visibility!="withdrawn"&&row.visibility!="held"))
            return {F::InvalidDescriptor,{}};
        const auto text=[](const std::string& value){
            return value.empty()||core::utf8::ValidName(value,1024,1024);
        };
        if(!PackagePath(row.setId)||!PackagePath(row.publicationId)||row.authoringId!=id||
            !text(row.title)||!text(row.artist))return {F::InvalidDescriptor,{}};
        return {F::Success,std::move(row)};
    }catch(const Json::exception&){return {F::InvalidDescriptor,{}};}
}
std::optional<std::string> SetVisibilityPath(const OwnerSet& base){
    if(!PackagePath(base.setId)||!PackagePath(base.publicationId)||!OwnerSetPath(base.authoringId)||
        base.visibilityVersion>=0x7ffffffffffffffeULL)return {};
    return "/api/v1/me/sets/"+base.setId+"/visibility";
}
std::optional<std::string> SetVisibilityBody(const OwnerSet& base,bool withdraw){
    if(!SetVisibilityPath(base)||base.visibility!=(withdraw?"published":"withdrawn"))return {};
    return Json{{"publicationId",base.publicationId},{"visibilityVersion",base.visibilityVersion},
        {"visibility",withdraw?"withdrawn":"published"}}.dump();
}
OwnerSetResult ReadSetVisibility(const net::HttpResult& response,const OwnerSet& base,bool withdraw){
    using F=FetchStatus;
    if(!SetVisibilityBody(base,withdraw))return {F::InvalidDescriptor,{}};
    if(response.error==net::HttpError::Cancelled)return {F::Cancelled,{}};
    if(response.error!=net::HttpError::None)return {F::TransportFailed,{}};
    if(response.status==401||response.status==403)return {F::Unauthorized,{}};
    if(response.status==429)return {F::RateLimited,{}};
    if(response.status!=200)return {F::Unavailable,{}};
    if(response.body.empty()||response.body.size()>OwnerSetResponseLimit||
        (response.contentType!="application/json"&&response.contentType!="application/json; charset=utf-8"))
        return {F::InvalidDescriptor,{}};
    std::string error;
    if(!core::detail::ValidateJsonStructure(response.body,error))return {F::InvalidDescriptor,{}};
    const auto j=Json::parse(response.body,nullptr,false);
    try{
        const std::string desired=withdraw?"withdrawn":"published";
        if(!j.is_object()||j.size()!=4||j.at("setId").get<std::string>()!=base.setId||
            j.at("publicationId").get<std::string>()!=base.publicationId||
            j.at("visibility").get<std::string>()!=desired||!j.at("visibilityVersion").is_number_unsigned()||
            j.at("visibilityVersion").get<std::uint64_t>()!=base.visibilityVersion+1)
            return {F::InvalidDescriptor,{}};
        auto row=base;row.visibility=desired;++row.visibilityVersion;return {F::Success,std::move(row)};
    }catch(const Json::exception&){return {F::InvalidDescriptor,{}};}
}
std::optional<std::string> PublicationPath(std::string_view id) {
    if(!PackagePath(id))return {};
    return "/api/v1/map-publications/"+std::string(id);
}
bool ValidPublicationRequest(const PublicationRequest& request) {
    return PublicationPath(request.requestId)&&net::ValidDownloadIdentity(request.archive)&&
        request.expectedSetId.has_value()==request.expectedBasePublicationId.has_value()&&
        (!request.expectedSetId||(PackagePath(*request.expectedSetId)&&PackagePath(*request.expectedBasePublicationId)));
}
std::optional<std::string> PublicationUploadPath(const PublicationRequest& request) {
    if(!ValidPublicationRequest(request))return {};
    return *PublicationPath(request.requestId)+(request.expectedSetId?
        "?base="+*request.expectedBasePublicationId+"&set="+*request.expectedSetId+"&rights=1":"?base=none&rights=1");
}
bool PublicationTerminal(PublicationState state) noexcept {
    return state==PublicationState::Succeeded||state==PublicationState::Rejected||state==PublicationState::Failed;
}
bool ValidPublicationReceipt(const PublicationReceipt& r,const PublicationRequest& expected) {
    if(!ValidPublicationRequest(expected)||!PublicationPath(r.id)||r.request.requestId!=expected.requestId||
        r.request.archive.bytes!=expected.archive.bytes||r.request.archive.sha256!=expected.archive.sha256||
        r.request.expectedSetId!=expected.expectedSetId||r.request.expectedBasePublicationId!=expected.expectedBasePublicationId||
        r.runs<0||r.runs>3||r.uploadRuns<1||r.uploadRuns>3||
        (r.failureCode&&(r.state!=PublicationState::Rejected||*r.failureCode!="base_conflict")))return false;
    if(r.state==PublicationState::Succeeded)
        return r.runs>0&&r.publicationId&&PublicationPath(*r.publicationId).has_value();
    if(r.publicationId)return false;
    switch(r.state) {
    case PublicationState::Uploading:return r.runs==0;
    case PublicationState::Retryable:return r.runs==0&&r.uploadRuns<3;
    case PublicationState::Queued:return r.runs<3;
    case PublicationState::Running:case PublicationState::Rejected:return r.runs>0;
    case PublicationState::Failed:return true;
    default:return false;
    }
}
PublicationResult ReadPublication(const net::HttpResult& response,const PublicationRequest& expected) {
    if(!ValidPublicationRequest(expected))return {S::InvalidRequest,{}};
    switch(response.error) {
    case net::HttpError::None:break;
    case net::HttpError::Cancelled:return {S::Cancelled,{}};
    case net::HttpError::LocalIo:case net::HttpError::IntegrityMismatch:return {S::LocalFailure,{}};
    case net::HttpError::InvalidInput:return {S::InvalidRequest,{}};
    default:return {S::TransportFailed,{}};
    }
    switch(response.status) {
    case 401:case 403:return {S::Unauthorized,{}};
    case 404:return {S::Unavailable,{}};
    case 409:return {S::Conflict,{}};
    case 429:return {S::RateLimited,{}};
    case 200:case 202:break;
    default:return {S::TransportFailed,{}};
    }
    if(response.body.empty()||response.body.size()>PublicationResponseLimit||
        (response.contentType!="application/json"&&response.contentType!="application/json; charset=utf-8"))
        return {S::InvalidResponse,{}};
    std::string error;
    if(!core::detail::ValidateJsonStructure(response.body,error))return {S::InvalidResponse,{}};
    const auto j=Json::parse(response.body,nullptr,false);
    if(!j.is_object()||j.size()!=13)return {S::InvalidResponse,{}};
    try {
        if(!j.at("archiveBytes").is_number_unsigned()||!j.at("runs").is_number_unsigned()||
            j.at("runs").get<std::uint64_t>()>3||!j.at("uploadRuns").is_number_unsigned()||
            j.at("uploadRuns").get<std::uint64_t>()>3)return {S::InvalidResponse,{}};
        const auto state=State(j.at("state").get<std::string>());
        if(!state)return {S::InvalidResponse,{}};
        PublicationReceipt receipt;
        receipt.request={j.at("requestId").get<std::string>(),
            {j.at("archiveBytes").get<std::uint64_t>(),j.at("archiveSha256").get<std::string>()}};
        if(!j.at("hasPrecondition").is_boolean()||!j.at("hasPrecondition").get<bool>()||
            !j.at("rightsVersion").is_number_unsigned()||j.at("rightsVersion")!=1)return {S::InvalidResponse,{}};
        if(!j.at("expectedSetId").is_null())receipt.request.expectedSetId=j.at("expectedSetId").get<std::string>();
        if(!j.at("expectedBasePublicationId").is_null())receipt.request.expectedBasePublicationId=j.at("expectedBasePublicationId").get<std::string>();
        if(!j.at("failureCode").is_null())receipt.failureCode=j.at("failureCode").get<std::string>();
        receipt.id=j.at("id").get<std::string>();
        receipt.state=*state;receipt.runs=j.at("runs").get<int>();
        receipt.uploadRuns=j.at("uploadRuns").get<int>();
        if(!j.at("publicationId").is_null())receipt.publicationId=j.at("publicationId").get<std::string>();
        if(!ValidPublicationReceipt(receipt,expected)||(response.status==202&&PublicationTerminal(receipt.state)))
            return {S::InvalidResponse,{}};
        return {S::Success,std::move(receipt)};
    }catch(const Json::exception&){return {S::InvalidResponse,{}};}
}
#ifdef _WIN32
PublicationResult PollPublication(net::HttpsTransport& transport,std::string_view bearer,
    const PublicationRequest& request,const std::atomic_bool& cancel) {
    const auto path=PublicationPath(request.requestId);
    if(!path||!ValidPublicationRequest(request)||!net::ValidBearer(bearer))return {S::InvalidRequest,{}};
    if(cancel.load())return {S::Cancelled,{}};
    return ReadPublication(transport.Get(*path,bearer,PublicationResponseLimit,cancel),request);
}
PublicationResult SubmitPublication(net::HttpsTransport& transport,std::string_view bearer,
    const PublicationRequest& request,const std::filesystem::path& archive,const std::atomic_bool& cancel) {
    auto status=PollPublication(transport,bearer,request,cancel);
    if(status.status!=S::Unavailable&&!(status.status==S::Success&&status.receipt&&
        status.receipt->state==PublicationState::Retryable))return status;
    if(cancel.load())return {S::Cancelled,{}};
    return ReadPublication(transport.PutFile(*PublicationUploadPath(request),bearer,request.archive,
        archive,PublicationResponseLimit,cancel),request);
}
#endif
}
