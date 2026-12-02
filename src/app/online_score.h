#pragma once
#include "app/online_attempt.h"
#include "app/online_catalog.h"
#include "core/judgement.h"

namespace locus::app::online {
// A compact verified server history, independent of the local result store.
inline constexpr std::size_t HistoryPageSize=50;
inline constexpr std::size_t HistoryResponseLimit=1024*1024;
struct HistoryEntry {
    std::string attemptId, requestId, revisionId, title, artist, difficulty, verifiedAt;
    int ratePercent=100, judgementVersion=0, difficultyVersion=0, performanceVersion=0;
    core::ModFlags modFlags=0;
    std::uint32_t modSeed=0;
    double stars=0,pp=0,accuracyPercent=0;
    int maxCombo=0;
    core::GradeCounts grades;
    bool rankApproved=false;
};
struct HistoryPage {
    std::vector<HistoryEntry> items;
    std::string next;
};
struct HistoryResult {
    FetchStatus status=FetchStatus::TransportFailed;
    std::optional<HistoryPage> page;
};
std::optional<std::string> HistoryPath(std::string_view after={});
std::optional<HistoryPage> ParseHistory(const net::HttpResult&,std::string_view after={});
HistoryResult ReadHistory(const net::HttpResult&,std::string_view after);
// Public ranked top 50, bound to one immutable revision. The server owns
// eligibility, PP and order; this read model is never a local score source.
inline constexpr std::size_t LeaderboardLimit=50;
inline constexpr std::size_t LeaderboardResponseLimit=128*1024;
struct LeaderboardEntry {
    std::string attemptId,playerId,displayName;
    double pp=0,accuracyPercent=0;
    int maxCombo=0,ratePercent=100;
    core::ModFlags modFlags=0;
    bool rankApproved=false;
};
struct LeaderboardQuery {
    std::string after,playerId;
    std::optional<int> ratePercent;
    std::optional<core::ModFlags> modFlags;
};
struct LeaderboardPage {
    std::string revisionId;
    int performanceVersion=0;
    std::vector<LeaderboardEntry> items;
    bool ranked=false;
    int policyVersion=1;
    std::uint64_t firstRank=0;
    std::optional<std::uint64_t> ownRank;
    std::string next;
};
struct LeaderboardResult {
    FetchStatus status=FetchStatus::TransportFailed;
    std::optional<LeaderboardPage> page;
};
std::optional<std::string> LeaderboardPath(std::string_view revision,const LeaderboardQuery& query={});
std::optional<LeaderboardPage> ParseLeaderboard(const net::HttpResult&,std::string_view revision,const LeaderboardQuery& query={});
LeaderboardResult ReadLeaderboard(const net::HttpResult&,std::string_view revision,const LeaderboardQuery& query={});
inline constexpr std::size_t ProfileResponseLimit=128*1024;
inline constexpr std::size_t ProfileTopLimit=10;
struct ProfileScore {
    std::string attemptId,revisionId,title,artist,difficulty;
    double pp=0,accuracyPercent=0;
    int maxCombo=0,ratePercent=100;
    core::ModFlags modFlags=0;
};
struct ProfileQuery {
    bool history=false;
    std::string after;
};
struct PublicProfile {
    std::string id,displayName,createdAt;
    int performanceVersion=0;
    std::uint64_t rankedRevisions=0;
    std::vector<ProfileScore> items;
    int rankingVersion=0;
    double totalPp=0;
    std::optional<std::uint64_t> rank;
    bool history=false;
    std::string next;
};
struct ProfileResult {
    FetchStatus status=FetchStatus::TransportFailed;
    std::optional<PublicProfile> profile;
};
std::optional<std::string> ProfilePath(std::string_view id,const ProfileQuery& query={});
std::optional<PublicProfile> ParsePublicProfile(const net::HttpResult&,std::string_view id,const ProfileQuery& query={});
ProfileResult ReadPublicProfile(const net::HttpResult&,std::string_view id,const ProfileQuery& query={});
inline constexpr std::size_t RankingLimit=50;
inline constexpr std::size_t RankingResponseLimit=128*1024;
struct RankingEntry {
    std::string playerId,displayName;
    double totalPp=0;
    std::uint64_t rankedDifficulties=0;
};
struct RankingPage {
    std::string refreshedAt;
    int rankingVersion=0,performanceVersion=0;
    std::vector<RankingEntry> items;
};
struct RankingResult {
    FetchStatus status=FetchStatus::TransportFailed;
    std::optional<RankingPage> page;
};
std::string RankingPath();
std::optional<RankingPage> ParseRanking(const net::HttpResult&);
RankingResult ReadRanking(const net::HttpResult&);
// Spectator-only descriptor. It deliberately cannot be used as an issued
// attempt or supplied to the submission/outbox API.
struct PublicScoreDetail {
    std::string attemptId,playerId,displayName,revisionId,gameplaySha256;
    std::uint64_t audioDurationMs=0;
    int judgementVersion=0,difficultyVersion=0,performanceVersion=0;
    int ratePercent=100;
    core::ModFlags modFlags=0;
    std::uint32_t modSeed=0;
    net::DownloadIdentity replay;
    int keyPresses=0,maxCombo=0;
    core::GradeCounts grades;
    double accuracyPercent=0,pp=0,stars=0;
    bool rankApproved=false;
};
std::optional<std::string> PublicScorePath(std::string_view attemptId);
std::optional<std::string> PublicReplayPath(std::string_view attemptId);
std::optional<PublicScoreDetail> ParsePublicScore(const net::HttpResult&,std::string_view attemptId);
// Worker-only: verify bytes, immutable map identity, exact rules/configuration
// and reproduced score. Never manufacture an AttemptReceipt. On failure
// the caller's trace is unchanged.
bool VerifyPublicReplay(const PublicScoreDetail&,const Revision&,const core::LoadedChart&,
    std::string_view bytes,core::ReplayTrace& trace,core::RunStatistics* statistics=nullptr);

struct SpectatorSelection {
    std::string attemptId,playerId,revisionId; // revision optional on a competition board
};
struct PreparedSpectator {
    std::unique_ptr<PreparedRevision> map;
    PublicScoreDetail detail;
    core::ReplayTrace trace;
    core::RunStatistics statistics;
};
struct SpectatorPrepareResult {
    FetchStatus status=FetchStatus::TransportFailed;
    std::unique_ptr<PreparedSpectator> prepared;
};
// One worker operation: authenticate detail, prepare exact archive, stream
// replay, verify and reauthorize the descriptor. No score issuance.
SpectatorPrepareResult PrepareSpectator(RevisionSource&,const std::filesystem::path& root,
    const SpectatorSelection&,const std::atomic_bool& cancel);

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
