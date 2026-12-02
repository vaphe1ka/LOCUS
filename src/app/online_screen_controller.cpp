#include "app/online_screen_controller.h"

namespace locus::app {

bool OnlineScreenController::Enter(account::SessionManager* account,bool viewAvailable,bool loadFirst) {
    if (!account || !viewAvailable || account->Snapshot().phase!=account::SessionPhase::SignedIn)
        return false;
    if(loadFirst)account->BeginCatalog();
    return true;
}

void OnlineScreenController::Leave(account::SessionManager* account) {
    if (!account) return;
    account->CancelCatalog();
    account->CancelHistory();
    account->CancelLeaderboard();
    account->CancelProfile();
    account->CancelRanking();
    account->CancelReview();
    account->CancelMapFetch();
    account->CancelOnlineLaunch();
}

void OnlineScreenController::Apply(account::SessionManager& session,const CatalogCommand& command) {
    switch (command.action) {
        case CatalogAction::First: session.BeginCatalog(); break;
        case CatalogAction::Search: session.BeginCatalogSearch(command.query);break;
        case CatalogAction::SetDetail: session.BeginCatalogSearch(command.query,command.pageRevision);break;
        case CatalogAction::Next: session.BeginCatalog(true); break;
        case CatalogAction::CancelPage: session.CancelCatalog(); break;
        case CatalogAction::HistoryFirst: session.BeginHistory(); break;
        case CatalogAction::HistoryNext: session.BeginHistory(true); break;
        case CatalogAction::HistoryCancel: session.CancelHistory(); break;
        case CatalogAction::Leaderboard:
            session.BeginLeaderboard(command.revisionId,command.pageRevision,command.leaderboardQuery,command.leaderboardNextRevision); break;
        case CatalogAction::LeaderboardCancel: session.CancelLeaderboard(); break;
        case CatalogAction::Profile: session.BeginProfile(command.revisionId,command.profileHistory,command.profileNextRevision); break;
        case CatalogAction::ProfileCancel: session.CancelProfile(); break;
        case CatalogAction::WatchPublicReplay:
            ClearPlaybackError();
            if(!session.BeginPublicReplay(command.revisionId,command.pageRevision,command.replayFromProfile))
                playbackError_="REPLAY NOT AVAILABLE / REFRESH SCORE";
            break;
        case CatalogAction::Competition: session.BeginCompetition(command.revisionId,command.pageRevision);break;
        case CatalogAction::ReviewQueue: session.BeginReviewQueue();break;
        case CatalogAction::ReviewNext: session.BeginReviewQueue(command.pageRevision);break;
        case CatalogAction::ReviewRefresh: session.RefreshReview(command.pageRevision);break;
        case CatalogAction::ReviewDecision: session.BeginReviewDecision(command.pageRevision,command.revisionId,command.reviewOperation,command.reviewReason);break;
        case CatalogAction::Report: session.BeginReport(command.report,command.pageRevision,command.replayFromProfile);break;
        case CatalogAction::Moderation: session.BeginModeration(command.moderationKind,command.revisionId,command.pageRevision);break;
        case CatalogAction::ReviewCancel: session.CancelReview();break;
        case CatalogAction::Ranking: session.BeginRanking(); break;
        case CatalogAction::RankingCancel: session.CancelRanking(); break;
        case CatalogAction::Download:
            session.BeginCatalogMapFetch(command.revisionId,command.pageRevision); break;
        case CatalogAction::RetryDownload: session.RetryMapFetch(command.downloadRevision);break;
        case CatalogAction::DiscardDownload: session.DiscardMapFetch(command.downloadRevision);break;
        case CatalogAction::CancelMap: session.CancelMapFetch(); break;
        case CatalogAction::Play:
            ClearPlaybackError();
            if (!session.BeginOnlineLaunch(command.revisionId,command.pageRevision,command.ratePercent,command.modFlags)) {
                const auto save=session.ReplaySaveSnapshot();
                using P=account::ReplaySavePhase;
                playbackError_=(save.phase==P::Failed || save.phase==P::Queued || save.phase==P::Saving)
                    ? "PREVIOUS REPLAY NOT SAVED YET" : "PLAY NOT AVAILABLE / TRY AGAIN";
            }
            break;
        case CatalogAction::RetryLaunch:
            ClearPlaybackError();
            session.RetryOnlineLaunch(command.launchRevision); break;
        case CatalogAction::CancelLaunch: session.CancelOnlineLaunch(); break;
        case CatalogAction::QueueRefresh:
        case CatalogAction::QueueRetry:
        case CatalogAction::QueueDiscard: {
            using A=account::ReplayQueueAction;
            session.BeginQueueAction(command.action==CatalogAction::QueueRefresh ? A::Refresh :
                command.action==CatalogAction::QueueRetry ? A::Retry : A::Discard,
                command.revisionId,command.queueRevision);
            break;
        }
        case CatalogAction::None: break;
    }
}

OnlineResultPresentation PresentOnlineResult(bool failed,bool captureFailed,
    std::string_view playerId,std::string_view requestId,
    const account::ReplaySaveView& save,const account::ReplayQueueView& queue,
    const account::OnlineScoreView& verified) {
    using P=account::ReplaySavePhase;
    using S=online::SubmissionStatus;
    using V=online::ScoreStatus;
    const bool sameScore=verified.playerId==playerId && verified.requestId==requestId;
    if (failed) return {"ONLINE FAILED",{}};
    if (captureFailed) return {"REPLAY NOT CAPTURED",{}};
    if (save.playerId!=playerId || save.requestId!=requestId) return {"SAVING REPLAY",{}};
    if (save.phase==P::Failed) return {"SAVE FAILED / RETRYING",{}};
    if (save.phase!=P::Saved) return {"SAVING REPLAY",{}};
    if (sameScore && verified.status==V::Verified && verified.score)
        return {"SERVER VERIFIED",verified.score};
    if (sameScore && verified.status==V::Rejected) return {"SERVER REJECTED",{}};
    if (sameScore && verified.status==V::Failed) return {"SERVER FAILED",{}};
    if (sameScore && verified.status==V::Expired) return {"ATTEMPT EXPIRED",{}};
    if (sameScore && verified.accepted)
        return {verified.status==V::Waiting ? "SERVER ACCEPTED / VERIFYING" :
            "SERVER ACCEPTED / CHECKING STATUS",{}};
    if (queue.playerId==playerId && queue.requestId==requestId &&
        queue.status==S::Accepted && !queue.submitting)
        return {"SERVER ACCEPTED / NOT VERIFIED",{}};
    return {"REPLAY SAVED / PENDING",{}};
}

} // namespace locus::app
