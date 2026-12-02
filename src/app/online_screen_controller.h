#pragma once
#include "app/account_session.h"
#include <string_view>
#include <utility>

namespace locus::app {

enum class CatalogAction { None, First, Search, SetDetail, Next, CancelPage, Download, RetryDownload, DiscardDownload, CancelMap, Play, RetryLaunch, CancelLaunch, QueueRefresh, QueueRetry, QueueDiscard, HistoryFirst, HistoryNext, HistoryCancel, Leaderboard, LeaderboardCancel, Profile, ProfileCancel, Ranking, RankingCancel, WatchPublicReplay, Competition, ReviewQueue, ReviewNext, ReviewRefresh, ReviewDecision, ReviewCancel, Moderation, Report };
struct CatalogCommand {
    CatalogAction action=CatalogAction::None;
    std::string revisionId;
    std::uint64_t pageRevision=0;
    std::uint64_t launchRevision=0;
    int ratePercent=100;
    core::ModFlags modFlags=0;
    std::uint64_t queueRevision=0;
    online::CatalogQuery query;
    std::uint64_t downloadRevision=0;
    online::LeaderboardQuery leaderboardQuery;
    std::optional<std::uint64_t> leaderboardNextRevision;
    bool profileHistory=false;
    std::optional<std::uint64_t> profileNextRevision;
    bool replayFromProfile=false;
    std::string reviewOperation,reviewReason;
    online::ModerationKind moderationKind=online::ModerationKind::Set;
    online::ReportSubmission report;
};

// View-independent screen commands. The controller does not own threads,
// credentials, graphics, or gameplay. The account manager remains the
// authority for request identity, cancellation, and session lifetime.
class OnlineScreenController {
public:
    bool Enter(account::SessionManager* account,bool viewAvailable,bool loadFirst=true);
    void Leave(account::SessionManager* account);
    void Apply(account::SessionManager& account,const CatalogCommand& command);

    const std::string& PlaybackError() const noexcept { return playbackError_; }
    void ClearPlaybackError() noexcept { playbackError_.clear(); }
    void SetPlaybackError(std::string error) { playbackError_=std::move(error); }
private:
    std::string playbackError_;
};

struct OnlineResultPresentation {
    std::string status;
    std::shared_ptr<const online::VerifiedScore> verifiedScore;
};

// Pure presentation policy: never attribute a verified score to a
// different attempt or account. No GUI or gameplay clock dependency.
OnlineResultPresentation PresentOnlineResult(bool failed,bool captureFailed,
    std::string_view playerId,std::string_view requestId,
    const account::ReplaySaveView& save,const account::ReplayQueueView& queue,
    const account::OnlineScoreView& verified);

} // namespace locus::app
