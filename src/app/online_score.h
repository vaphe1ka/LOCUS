#pragma once
#include "app/online_attempt.h"
#include "core/judgement.h"

namespace locus::app::online {
struct VerifiedScore {
    std::string attemptId;
    core::GradeCounts grades;
    core::RunStatistics statistics;
    double accuracyPercent=0,pp=0,stars=0;
    int difficultyVersion=0,performanceVersion=0;
    bool rankApproved=false;
    core::ModFlags modFlags=0;
    int ratePercent=100;
};
// The GET score endpoint is owner-authenticated. Bind it to the already
// accepted attempt and exact scorable count; do not recompute server PP.
std::optional<VerifiedScore> ParseVerifiedScore(const net::HttpResult& response,
    const AttemptReceipt& attempt,std::size_t expectedKeys);

enum class ScoreStatus { Waiting, Verified, Rejected, Failed, Expired,
    Unauthorized, Unavailable, RateLimited, TransportFailed, InvalidResponse, Cancelled };
struct ScoreResult {
    ScoreStatus status=ScoreStatus::Waiting;
    std::optional<VerifiedScore> score;
};
class ScoreSource {
public:
    virtual ~ScoreSource()=default;
    virtual net::HttpResult Get(std::string_view path,const std::atomic_bool& cancel)=0;
};
// Poll only after durable acceptance of the exact replay. Reconcile the
// attempt status first, then retrieve score if and only if verified.
ScoreResult PollVerifiedScore(ScoreSource& source,const AttemptReceipt& attempt,
    std::size_t expectedKeys,const std::atomic_bool& cancel);
#ifdef _WIN32
ScoreResult PollVerifiedScore(net::HttpsTransport& transport,std::string_view bearer,
    const AttemptReceipt& attempt,std::size_t expectedKeys,const std::atomic_bool& cancel);
#endif
}
