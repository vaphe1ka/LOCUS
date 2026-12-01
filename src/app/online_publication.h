#pragma once
#include "app/online_revision.h"

namespace locus::app::online {
inline constexpr std::size_t PublicationResponseLimit=8192;
inline constexpr std::size_t OwnerSetResponseLimit=16384;
struct OwnerSet {
    std::string setId,authoringId,publicationId,title,artist;
    std::string visibility="published";
    std::uint64_t visibilityVersion=0;
};
struct OwnerSetResult {
    FetchStatus status=FetchStatus::TransportFailed;
    // Success with no entry means this authoring identity has no current
    // package publication for this owner. An HTTP error is not absence.
    std::optional<OwnerSet> entry;
};
std::optional<std::string> OwnerSetPath(std::string_view authoringId);
OwnerSetResult ReadOwnerSet(const net::HttpResult& response,std::string_view authoringId);
std::optional<std::string> SetVisibilityPath(const OwnerSet& base);
std::optional<std::string> SetVisibilityBody(const OwnerSet& base,bool withdraw);
OwnerSetResult ReadSetVisibility(const net::HttpResult& response,const OwnerSet& base,bool withdraw);
struct PublicationRequest {
    std::string requestId;
    net::DownloadIdentity archive;
    std::optional<std::string> expectedSetId,expectedBasePublicationId;
};
std::optional<std::string> PublicationPath(std::string_view requestId);
bool ValidPublicationRequest(const PublicationRequest& request);
std::optional<std::string> PublicationUploadPath(const PublicationRequest& request);
enum class PublicationState { Uploading, Retryable, Queued, Running, Succeeded, Rejected, Failed };
struct PublicationReceipt {
    PublicationRequest request;
    std::string id;
    PublicationState state=PublicationState::Uploading;
    int runs=0;
    std::optional<std::string> publicationId;
    int uploadRuns=1;
    std::optional<std::string> failureCode;
};
enum class PublicationStatus { Success, Cancelled, Unauthorized, Unavailable, Conflict,
    RateLimited, TransportFailed, InvalidResponse, InvalidRequest, LocalFailure };
struct PublicationResult {
    PublicationStatus status=PublicationStatus::TransportFailed;
    std::optional<PublicationReceipt> receipt;
};
bool ValidPublicationReceipt(const PublicationReceipt& receipt,const PublicationRequest& expected);
bool PublicationTerminal(PublicationState state) noexcept;
PublicationResult ReadPublication(const net::HttpResult& response,const PublicationRequest& expected);
#ifdef _WIN32
// Reconcile before sending bytes. Never create another UUID on failure.
// The caller owns the immutable file and request until a terminal receipt.
PublicationResult SubmitPublication(net::HttpsTransport& transport,std::string_view bearer,
    const PublicationRequest& request,const std::filesystem::path& archive,const std::atomic_bool& cancel);
PublicationResult PollPublication(net::HttpsTransport& transport,std::string_view bearer,
    const PublicationRequest& request,const std::atomic_bool& cancel);
#endif
}
