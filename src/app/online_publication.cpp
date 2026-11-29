#include "app/online_publication.h"
#include "core/strict_json.h"

namespace locus::app::online {
namespace {
using Json=nlohmann::json;
using S=PublicationStatus;
std::optional<PublicationState> State(std::string_view value) {
    if(value=="uploading")return PublicationState::Uploading;
    if(value=="queued")return PublicationState::Queued;
    if(value=="running")return PublicationState::Running;
    if(value=="succeeded")return PublicationState::Succeeded;
    if(value=="rejected")return PublicationState::Rejected;
    if(value=="failed")return PublicationState::Failed;
    return {};
}
}
std::optional<std::string> PublicationPath(std::string_view id) {
    if(!PackagePath(id))return {};
    return "/api/v1/map-publications/"+std::string(id);
}
bool ValidPublicationRequest(const PublicationRequest& request) {
    return PublicationPath(request.requestId)&&net::ValidDownloadIdentity(request.archive);
}
bool PublicationTerminal(PublicationState state) noexcept {
    return state==PublicationState::Succeeded||state==PublicationState::Rejected||state==PublicationState::Failed;
}
bool ValidPublicationReceipt(const PublicationReceipt& r,const PublicationRequest& expected) {
    if(!ValidPublicationRequest(expected)||!PublicationPath(r.id)||r.request.requestId!=expected.requestId||
        r.request.archive.bytes!=expected.archive.bytes||r.request.archive.sha256!=expected.archive.sha256||
        r.runs<0||r.runs>3)return false;
    if(r.state==PublicationState::Succeeded)
        return r.runs>0&&r.publicationId&&PublicationPath(*r.publicationId).has_value();
    if(r.publicationId)return false;
    switch(r.state) {
    case PublicationState::Uploading:return r.runs==0;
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
    if(!j.is_object()||j.size()!=7)return {S::InvalidResponse,{}};
    try {
        if(!j.at("archiveBytes").is_number_unsigned()||!j.at("runs").is_number_unsigned()||
            j.at("runs").get<std::uint64_t>()>3)return {S::InvalidResponse,{}};
        const auto state=State(j.at("state").get<std::string>());
        if(!state)return {S::InvalidResponse,{}};
        PublicationReceipt receipt;
        receipt.request={j.at("requestId").get<std::string>(),
            {j.at("archiveBytes").get<std::uint64_t>(),j.at("archiveSha256").get<std::string>()}};
        receipt.id=j.at("id").get<std::string>();
        receipt.state=*state;receipt.runs=j.at("runs").get<int>();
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
    if(status.status!=S::Unavailable)return status;
    if(cancel.load())return {S::Cancelled,{}};
    return ReadPublication(transport.PutFile(*PublicationPath(request.requestId),bearer,request.archive,
        archive,PublicationResponseLimit,cancel),request);
}
#endif
}
