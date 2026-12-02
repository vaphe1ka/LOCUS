#pragma once
#include "app/online_revision.h"
#include <variant>

namespace locus::app::online {
enum class ModerationKind { Set, Account, Report, Score, OwnReport };
enum class ReportTarget { Revision, Player, Score };
struct ReportSubmission {
    ReportTarget target=ReportTarget::Revision;
    std::string targetId,reason;
};
bool ValidReportSubmission(const ReportSubmission&);
std::string_view ReportTargetName(ReportTarget);
struct SetModerationState {
    std::string setId,publicationId,ownerId,title,visibility,heldFrom;
    std::uint64_t version=0;
};
struct AccountModerationState {
    std::string playerId,displayName,reason;
    bool active=false;
    std::uint64_t version=0;
};
struct ReportModerationState {
    std::string id,reporterId,requestId,target,targetId,reason,state,subjectId;
    bool appealed=false;
    std::uint64_t version=0;
};
struct ScoreModerationState {
    std::string attemptId,playerId,revisionId,replaySha256;
    std::uint64_t replayBytes=0;
    int ratePercent=100,modFlags=0,perfect=0,good=0,bad=0,miss=0,maxCombo=0;
    double accuracy=0,pp=0;
    std::optional<double> meanErrorMs,unstableRate;
    std::vector<int> histogram;
    bool boardApproved=false,rankApproved=false;
    std::vector<std::string> riskFlags;
};
using ModerationEntry=std::variant<SetModerationState,AccountModerationState,ReportModerationState,ScoreModerationState>;
struct ModerationDecision {
    ModerationEntry base;
    std::string operation,reason;
};
struct ModerationRequest {
    ModerationKind kind=ModerationKind::Set;
    bool queue=false;
    std::string targetId,after;
    std::optional<ModerationDecision> decision;
    std::optional<ReportSubmission> submission;
};
struct ModerationPage {
    ModerationKind kind=ModerationKind::Set;
    std::vector<ModerationEntry> items;
    std::string next;
};
const std::string& ModerationId(const ModerationEntry&);
const std::string& ModerationKey(ModerationKind,const ModerationEntry&);
bool CanDecideModeration(ModerationKind,const ModerationEntry&,std::string_view actor,unsigned roles,std::string_view operation);
std::string ModerationLabel(const ModerationEntry&);
std::string ModerationDetails(const ModerationEntry&);
bool CanReadModeration(ModerationKind,unsigned roles);
bool CanModerate(const ModerationEntry&,std::string_view actor,unsigned roles,std::string_view operation);
std::optional<std::string> ModerationPath(const ModerationRequest&);
std::optional<std::string> ModerationBody(const ModerationRequest&);
std::optional<std::string> ModerationScoreDecisionPath(const ModerationRequest&);
bool ValidateScoreDecisionAck(const net::HttpResult&,const ModerationRequest&);
bool MatchesModerationPage(const ModerationPage&,const ModerationRequest&,unsigned roles);
std::optional<ModerationPage> ParseModeration(const net::HttpResult&,const ModerationRequest&,unsigned roles);
}
