#include "app/replay_submission.h"

namespace locus::app::online {
namespace {
using Status=SubmissionStatus;
bool SameAttempt(const PendingReplay& pending,const AttemptReceipt& receipt){
    return receipt.id==pending.attempt.id&&receipt.modSeed==pending.attempt.modSeed&&
        receipt.issuedAt==pending.attempt.issuedAt&&receipt.expiresAt==pending.attempt.expiresAt;
}
SubmissionResult Inspect(const PendingReplay& pending,const net::HttpResult& response,bool upload){
    if(response.error==net::HttpError::Cancelled)return {Status::Cancelled,{}};
    if(response.error!=net::HttpError::None)return {Status::TransportFailed,{}};
    switch(response.status){
    case 401:case 403:return {Status::Unauthorized,{}};
    case 404:return {Status::Unavailable,{}};
    case 409:return {Status::Conflict,{}};
    case 429:return {Status::RateLimited,{}};
    case 200:break;
    case 202:if(upload)break;return {Status::InvalidResponse,{}};
    default:return {Status::TransportFailed,{}};
    }
    const auto receipt=ParseAttemptReceipt(response,pending.attempt.request);
    if(!receipt||!SameAttempt(pending,*receipt))return {Status::InvalidResponse,{}};
    if(receipt->replay&&(receipt->replay->bytes!=pending.identity.bytes||
        receipt->replay->sha256!=pending.identity.sha256))return {Status::Conflict,{}};
    switch(receipt->state){
    case AttemptState::Issued:
        return {upload?Status::InvalidResponse:Status::Waiting,receipt->state};
    case AttemptState::Uploading:case AttemptState::Retryable:return {Status::Waiting,receipt->state};
    case AttemptState::Queued:case AttemptState::Running:case AttemptState::Verified:
        return {Status::Accepted,receipt->state};
    case AttemptState::Expired:case AttemptState::Revoked:case AttemptState::Abandoned:
    case AttemptState::Rejected:case AttemptState::Failed:
        return {Status::Terminal,receipt->state};
    }
    return {Status::InvalidResponse,{}};
}
}
SubmissionResult SubmitPendingReplay(ReplaySource& source,const std::filesystem::path& root,
    std::string_view playerId,std::string_view requestId,const std::atomic_bool& cancel){
    if(cancel.load())return {Status::Cancelled,{}};
    PendingReplay pending;
    std::string error;
    if(!LoadPendingReplay(root,playerId,requestId,pending,error))return {Status::LocalFailure,{}};
    const auto path=AttemptPath(requestId);
    if(!path)return {Status::LocalFailure,{}};
    if(cancel.load())return {Status::Cancelled,{}};
    auto response=source.Describe(*path,cancel);
    if(cancel.load())return {Status::Cancelled,{}};
    auto result=Inspect(pending,response,false);
    if(result.status==Status::Waiting&&(result.state==AttemptState::Issued||result.state==AttemptState::Retryable)){
        response=source.Upload(*path+"/replay",pending.identity,pending.bytes,cancel);
        if(cancel.load())return {Status::Cancelled,{}};
        result=Inspect(pending,response,true);
    }
    if(result.status==Status::Accepted){
        if(!RemoveAcceptedReplay(root,pending,response,error))result.status=Status::LocalFailure;
        else result.acceptedReplay=std::move(pending.identity);
    }
    return result;
}
#ifdef _WIN32
SubmissionResult SubmitPendingReplay(net::HttpsTransport& transport,std::string_view bearer,
    const std::filesystem::path& root,std::string_view playerId,std::string_view requestId,
    const std::atomic_bool& cancel){
    static_assert(net::MaxUploadBytes==core::kMaxReplayBytes);
    if(!net::ValidBearer(bearer))return {Status::Unauthorized,{}};
    class Source final : public ReplaySource {
    public:
        Source(net::HttpsTransport& transport,std::string_view bearer):transport_(transport),bearer_(bearer){}
        net::HttpResult Describe(std::string_view path,const std::atomic_bool& cancel) override {
            return transport_.Get(path,bearer_,AttemptResponseLimit,cancel);
        }
        net::HttpResult Upload(std::string_view path,const net::DownloadIdentity& identity,
                               std::string_view bytes,const std::atomic_bool& cancel) override {
            return transport_.PutBinary(path,bearer_,identity,bytes,AttemptResponseLimit,cancel);
        }
    private:
        net::HttpsTransport& transport_;
        std::string_view bearer_;
    } source(transport,bearer);
    return SubmitPendingReplay(source,root,playerId,requestId,cancel);
}
#endif
}
