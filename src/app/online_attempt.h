#pragma once
#include "app/online_revision.h"
#include "core/play_mods.h"

namespace locus::app::online {
inline constexpr std::size_t AttemptResponseLimit=8192;

// The caller owns the request identity across ambiguous transport failures.
// Reusing it with another revision or configuration is forbidden.
struct AttemptRequest {
    std::string requestId, revisionId, gameplaySha256;
    std::uint64_t audioDurationMs=0;
    int ratePercent=100;
    core::ModFlags modFlags=0;
};
std::optional<AttemptRequest> MakeAttemptRequest(const Revision& revision,std::string_view requestId,
                                                 int ratePercent,core::ModFlags flags);
std::optional<std::string> AttemptPath(std::string_view requestId);
std::optional<std::string> EncodeAttemptRequest(const AttemptRequest& request);

enum class AttemptState { Issued, Expired, Revoked, Abandoned, Uploading, Retryable, Queued, Running, Verified, Rejected, Failed };
// All fields are validated against the original immutable request.
// Owner identity is supplied by the authenticated session, not the response.
struct AttemptReceipt {
    AttemptRequest request;
    std::string id, issuedAt, expiresAt;
    std::uint32_t modSeed=0;
    int judgementVersion=0,difficultyVersion=0,performanceVersion=0;
    AttemptState state=AttemptState::Issued;
    std::optional<net::DownloadIdentity> replay;
    core::PlayMods Mods() const noexcept;
};
std::optional<AttemptReceipt> ParseAttemptReceipt(const net::HttpResult& response,
                                                  const AttemptRequest& expected,
                                                  bool requireCurrentRules=true);
enum class AttemptStatus { Success, Cancelled, Unauthorized, Unavailable, Conflict,
    RateLimited, TransportFailed, InvalidResponse, NotIssued, InvalidRequest, LocalFailure };
struct AttemptResult {
    AttemptStatus status=AttemptStatus::TransportFailed;
    std::optional<AttemptReceipt> receipt;
};
// Only a still-issued attempt without a replay may launch. A terminal
// idempotent receipt never authorizes a new run.
AttemptResult ReadIssuedAttempt(const net::HttpResult& response,const AttemptRequest& expected);
#ifdef _WIN32
// Worker-only authenticated operation; never retries on its own.
AttemptResult IssueAttempt(net::HttpsTransport& transport,std::string_view bearer,
                           const AttemptRequest& request,const std::atomic_bool& cancel);
#endif
}
