#pragma once
#include "app/online_revision.h"
#include "app/online_moderation.h"

namespace locus::app::online {
inline constexpr std::size_t ReviewPageLimit=50,ReviewResponseLimit=256*1024;
inline constexpr unsigned ReviewAdministrator=1,ReviewModerator=2,ReviewReviewer=4;
struct ReviewState {
    std::string competitionId,revisionId,ownerId,setId,title,difficulty,status;
    std::uint64_t version=0;
};
struct ReviewDecision {
    ReviewState base;
    std::string operation,reason;
};
struct ReviewRequest {
    std::string revisionId,after;
    bool queue=false;
    std::optional<ReviewDecision> decision;
    std::optional<ModerationRequest> moderation;
};
struct ReviewPage {
    bool queue=false;
    unsigned capabilities=0;
    std::vector<ReviewState> items;
    std::string next;
    std::optional<ModerationPage> moderation;
};
struct ReviewResult {
    FetchStatus status=FetchStatus::TransportFailed;
    std::optional<ReviewPage> page;
    bool conflict=false;
};
bool ValidReviewReason(std::string_view reason);
std::optional<std::string_view> ReviewTransition(std::string_view status,std::string_view operation);
bool CanReview(const ReviewState&,std::string_view actor,unsigned capabilities,std::string_view operation);
std::optional<std::string> ReviewPath(const ReviewRequest&);
std::optional<std::string> ReviewBody(const ReviewRequest&);
FetchStatus ReviewHttpStatus(const net::HttpResult&);
std::optional<unsigned> ParseReviewCapabilities(const net::HttpResult&);
bool MatchesReviewPage(const ReviewPage&,const ReviewRequest&);
ReviewResult ReadReview(const net::HttpResult&,const ReviewRequest&,unsigned capabilities);
}
