#pragma once
#include "app/replay_outbox.h"

namespace locus::app::online {
// Only the authenticated worker implements this interface. A submission
// reconciles with GET before sending any bytes, even after process restart.
class ReplaySource {
public:
    virtual ~ReplaySource()=default;
    virtual net::HttpResult Describe(std::string_view path,const std::atomic_bool& cancel)=0;
    virtual net::HttpResult Upload(std::string_view path,const net::DownloadIdentity& identity,
                                   std::string_view bytes,const std::atomic_bool& cancel)=0;
};
// Recovery never issues gameplay or abandons a durable local replay.
class AttemptRecoverySource {
public:
    virtual ~AttemptRecoverySource()=default;
    virtual net::HttpResult Describe(std::string_view path,const std::atomic_bool& cancel)=0;
    virtual net::HttpResult Abandon(std::string_view path,std::string_view body,
                                    const std::atomic_bool& cancel)=0;
};
enum class AttemptRecoveryStatus { Clean, Reconciled, Cancelled, Unauthorized,
    RateLimited, TransportFailed, InvalidResponse, Conflict, LocalFailure, Busy };
// Caller holds the origin/owner intent lease and has no active playback
// or unsaved trace for this intent. Reconcile one record, with no retry.
AttemptRecoveryStatus RecoverAttemptIntent(AttemptRecoverySource& source,
    const std::filesystem::path& root,std::string_view playerId,const std::atomic_bool& cancel);
#ifdef _WIN32
AttemptRecoveryStatus RecoverAttemptIntent(net::HttpsTransport& transport,std::string_view bearer,
    const std::filesystem::path& root,std::string_view playerId,const std::atomic_bool& cancel);
#endif
enum class SubmissionStatus { Accepted, Waiting, Cancelled, Unauthorized, Unavailable,
    Conflict, RateLimited, TransportFailed, InvalidResponse, Terminal, LocalFailure };
struct SubmissionResult {
    SubmissionStatus status=SubmissionStatus::TransportFailed;
    std::optional<AttemptState> state;
    std::optional<net::DownloadIdentity> acceptedReplay;
};
// One bounded operation for one existing owner-scoped record. No implicit
// retry, no replacement attempt, and never discard on a failed upload.
SubmissionResult SubmitPendingReplay(ReplaySource& source,const std::filesystem::path& root,
    std::string_view playerId,std::string_view requestId,const std::atomic_bool& cancel);
#ifdef _WIN32
SubmissionResult SubmitPendingReplay(net::HttpsTransport& transport,std::string_view bearer,
    const std::filesystem::path& root,std::string_view playerId,std::string_view requestId,
    const std::atomic_bool& cancel);
#endif
}
