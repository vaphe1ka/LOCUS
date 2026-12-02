#include "app/online_score.h"
#include "core/performance.h"
#include "core/score_verification.h"
#include "core/utf8.h"
#include <set>
#include <algorithm>
#include <tuple>
#include "core/strict_json.h"
#include <cmath>
#include <limits>

namespace locus::app::online {
namespace {
using Json=nlohmann::json;
constexpr std::size_t MaxKeys=2000000;
using S=ScoreStatus;
bool Int(const Json& j,const char* name,int max,int& out){
    const auto& n=j.at(name);
    if(!n.is_number_unsigned()||n.get<std::uint64_t>()>static_cast<std::uint64_t>(max))return false;
    out=n.get<int>();return true;
}
bool Number(const Json& j,const char* name,double min,double max,double& out){
    const auto& n=j.at(name);
    if(!n.is_number())return false;
    out=n.get<double>();return std::isfinite(out)&&out>=min&&out<=max;
}
bool ValidBody(const net::HttpResult& r){
    return r.error==net::HttpError::None&&r.status==200&&!r.body.empty()&&
        r.body.size()<=AttemptResponseLimit&&(r.contentType=="application/json"||
        r.contentType=="application/json; charset=utf-8");
}
S HttpStatus(const net::HttpResult& r){
    if(r.error==net::HttpError::Cancelled)return S::Cancelled;
    if(r.error!=net::HttpError::None)return S::TransportFailed;
    switch(r.status){
    case 200:return S::Waiting;
    case 401:case 403:return S::Unauthorized;
    case 404:return S::Unavailable;
    case 429:return S::RateLimited;
    default:return S::TransportFailed;
    }
}
}
std::optional<std::string> HistoryPath(std::string_view after) {
    if(!after.empty()&&!AttemptPath(after))return {};
    auto path=std::string("/api/v1/attempts/history?limit=")+std::to_string(HistoryPageSize);
    if(!after.empty())path+="&after="+std::string(after);
    return path;
}
std::optional<HistoryPage> ParseHistory(const net::HttpResult& response,std::string_view after) {
    if(!HistoryPath(after)||response.error!=net::HttpError::None||response.status!=200||
        (response.contentType!="application/json"&&response.contentType!="application/json; charset=utf-8")||
        response.body.empty()||response.body.size()>HistoryResponseLimit)return {};
    std::string error;
    if(!core::detail::ValidateJsonStructure(response.body,error))return {};
    const auto j=Json::parse(response.body,nullptr,false);
    if(!j.is_object()||j.size()!=2)return {};
    HistoryPage result;
    std::set<std::string> ids,requests;
    try {
        const auto& items=j.at("items");
        if(!items.is_array()||items.size()>HistoryPageSize)return {};
        for(const auto& v:items) {
            if(!v.is_object()||v.size()!=22||!v.at("rankApproved").is_boolean())return {};
            HistoryEntry e;
            e.attemptId=v.at("attemptId").get<std::string>();
            e.requestId=v.at("requestId").get<std::string>();
            e.revisionId=v.at("revisionId").get<std::string>();
            if(!AttemptPath(e.attemptId)||!AttemptPath(e.requestId)||!PackagePath(e.revisionId)||
                e.attemptId==after||!ids.insert(e.attemptId).second||!requests.insert(e.requestId).second)return {};
            e.title=v.at("title").get<std::string>();
            e.artist=v.at("artist").get<std::string>();
            e.difficulty=v.at("difficulty").get<std::string>();
            e.verifiedAt=v.at("verifiedAt").get<std::string>();
            if(!core::utf8::ValidName(e.title,256,1024)||
                (!e.artist.empty()&&!core::utf8::ValidName(e.artist,256,1024))||
                !core::utf8::ValidName(e.difficulty,256,1024)||
                e.verifiedAt.size()<20||e.verifiedAt.size()>40||e.verifiedAt.back()!='Z')return {};
            for(char c:e.verifiedAt)if(!((c>='0'&&c<='9')||c=='-'||c==':'||c=='.'||c=='T'||c=='Z'))return {};
            int flags=0;
            if(!Int(v,"ratePercent",150,e.ratePercent)||!core::ValidModRate(e.ratePercent)||
                !Int(v,"modFlags",511,flags)||!core::ValidModFlags(static_cast<core::ModFlags>(flags))||
                core::Assisted(static_cast<core::ModFlags>(flags)))return {};
            e.modFlags=static_cast<core::ModFlags>(flags);
            const auto& seed=v.at("modSeed");
            if(!seed.is_number_unsigned()||seed.get<std::uint64_t>()>4294967295ULL)return {};
            e.modSeed=seed.get<std::uint32_t>();
            if(!core::HasMod(e.modFlags,core::PlayMod::Random)&&e.modSeed)return {};
            if(!Int(v,"judgementVersion",2147483647,e.judgementVersion)||!e.judgementVersion||
                !Int(v,"difficultyVersion",2147483647,e.difficultyVersion)||!e.difficultyVersion||
                !Int(v,"performanceVersion",2147483647,e.performanceVersion)||!e.performanceVersion||
                !Number(v,"stars",0,100000,e.stars)||
                !Number(v,"pp",0,std::numeric_limits<double>::max(),e.pp)||
                !Number(v,"accuracyPercent",0,100,e.accuracyPercent))return {};
            auto& g=e.grades;
            if(!Int(v,"perfect",2000000,g.perfect)||!Int(v,"good",2000000,g.good)||
                !Int(v,"bad",2000000,g.bad)||!Int(v,"miss",2000000,g.miss)||
                g.Resolved()<1||g.Resolved()>2000000)return {};
            const int hits=g.perfect+g.good+g.bad;
            if(!Int(v,"maxCombo",hits,e.maxCombo)||e.maxCombo<(hits+g.miss)/(g.miss+1)||
                (core::HasMod(e.modFlags,core::PlayMod::SuddenDeath)&&g.miss)||
                (core::HasMod(e.modFlags,core::PlayMod::Perfect)&&(g.good||g.bad||g.miss)))return {};
            if(e.judgementVersion==core::kJudgementRulesVersion&&
                std::abs(e.accuracyPercent-g.AccuracyPercent())>1e-9)return {};
            e.rankApproved=v.at("rankApproved").get<bool>();
            if(!result.items.empty()){
                const auto& p=result.items.back();
                if(std::make_tuple(-p.performanceVersion,-p.pp,-p.accuracyPercent,p.attemptId)>=
                    std::make_tuple(-e.performanceVersion,-e.pp,-e.accuracyPercent,e.attemptId))return {};
            }
            result.items.push_back(std::move(e));
        }
        const auto& next=j.at("next");
        if(!next.is_null()){
            result.next=next.get<std::string>();
            if(result.items.size()!=HistoryPageSize||result.next!=result.items.back().attemptId)return {};
        }
        return result;
    }catch(const Json::exception&){return {};}
}
HistoryResult ReadHistory(const net::HttpResult& response,std::string_view after){
    if(response.error==net::HttpError::Cancelled)return {FetchStatus::Cancelled,{}};
    if(response.error!=net::HttpError::None)return {FetchStatus::TransportFailed,{}};
    switch(response.status){
    case 401:case 403:return {FetchStatus::Unauthorized,{}};
    case 404:return {FetchStatus::Unavailable,{}};
    case 429:return {FetchStatus::RateLimited,{}};
    case 200:{
        auto page=ParseHistory(response,after);
        return {page?FetchStatus::Success:FetchStatus::InvalidDescriptor,std::move(page)};
    }
    default:return {FetchStatus::TransportFailed,{}};
    }
}
std::optional<std::string> LeaderboardPath(std::string_view revision,const LeaderboardQuery& query){
    if(!PackagePath(revision)||(!query.after.empty()&&!AttemptPath(query.after))||
        (!query.playerId.empty()&&!PackagePath(query.playerId))||
        (query.ratePercent&&!core::ValidModRate(*query.ratePercent))||
        (query.modFlags&&(!core::ValidModFlags(*query.modFlags)||core::Assisted(*query.modFlags))))return {};
    auto path="/api/v1/revisions/"+std::string(revision)+"/leaderboard?limit="+std::to_string(LeaderboardLimit);
    if(!query.after.empty())path+="&after="+query.after;
    if(!query.playerId.empty())path+="&playerId="+query.playerId;
    if(query.ratePercent)path+="&ratePercent="+std::to_string(*query.ratePercent);
    if(query.modFlags)path+="&modFlags="+std::to_string(*query.modFlags);
    return path;
}
std::optional<LeaderboardPage> ParseLeaderboard(const net::HttpResult& response,std::string_view revision,const LeaderboardQuery& query){
    if(!LeaderboardPath(revision,query)||response.error!=net::HttpError::None||response.status!=200||
        (response.contentType!="application/json"&&response.contentType!="application/json; charset=utf-8")||
        response.body.empty()||response.body.size()>LeaderboardResponseLimit)return {};
    std::string error;
    if(!core::detail::ValidateJsonStructure(response.body,error))return {};
    const auto j=Json::parse(response.body,nullptr,false);
    if(!j.is_object()||j.size()!=8)return {};
    LeaderboardPage page;
    std::set<std::string> players,attempts;
    try{
        page.revisionId=j.at("revisionId").get<std::string>();
        if(!j.at("ranked").is_boolean()||!Int(j,"policyVersion",1,page.policyVersion)||page.policyVersion!=1)return {};
        page.ranked=j.at("ranked").get<bool>();
        if(!j.at("firstRank").is_number_unsigned())return {};
        page.firstRank=j.at("firstRank").get<std::uint64_t>();
        const auto& own=j.at("ownRank");
        if(!own.is_null()){
            if(query.playerId.empty()||!own.is_number_unsigned())return {};
            page.ownRank=own.get<std::uint64_t>();
            if(!*page.ownRank||*page.ownRank>std::uint64_t(std::numeric_limits<std::int64_t>::max()))return {};
        }
        if(page.revisionId!=revision||!Int(j,"performanceVersion",core::kPerformanceVersion,page.performanceVersion)||
            page.performanceVersion!=core::kPerformanceVersion)return {};
        const auto& items=j.at("items");
        if(!items.is_array()||items.size()>LeaderboardLimit||
            (items.empty()!=(page.firstRank==0))||(!items.empty()&&query.after.empty()&&page.firstRank!=1)||
            page.firstRank>std::uint64_t(std::numeric_limits<std::int64_t>::max())-LeaderboardLimit)return {};
        for(const auto& row:items){
            if(!row.is_object()||row.size()!=9||!row.at("rankApproved").is_boolean())return {};
            LeaderboardEntry e;
            e.rankApproved=row.at("rankApproved").get<bool>();
            e.attemptId=row.at("attemptId").get<std::string>();
            e.playerId=row.at("playerId").get<std::string>();
            e.displayName=row.at("displayName").get<std::string>();
            int flags=0;
            if(!AttemptPath(e.attemptId)||!PackagePath(e.playerId)||
                !players.insert(e.playerId).second||!attempts.insert(e.attemptId).second||
                !core::utf8::ValidName(e.displayName,256,1024)||
                !Number(row,"pp",0,std::numeric_limits<double>::max(),e.pp)||
                !Number(row,"accuracyPercent",0,100,e.accuracyPercent)||
                !Int(row,"maxCombo",static_cast<int>(MaxKeys),e.maxCombo)||
                !Int(row,"ratePercent",150,e.ratePercent)||!core::ValidModRate(e.ratePercent)||
                !Int(row,"modFlags",511,flags)||!core::ValidModFlags(static_cast<core::ModFlags>(flags))||
                core::Assisted(static_cast<core::ModFlags>(flags)))return {};
            e.modFlags=static_cast<core::ModFlags>(flags);
            if(e.attemptId==query.after||(query.ratePercent&&e.ratePercent!=*query.ratePercent)||
                (query.modFlags&&e.modFlags!=*query.modFlags))return {};
            const auto position=page.firstRank+page.items.size();
            if(e.playerId==query.playerId&&(!page.ownRank||*page.ownRank!=position))return {};
            if(page.ownRank&&*page.ownRank==position&&e.playerId!=query.playerId)return {};
            if(!page.items.empty()){
                const auto& p=page.items.back();
                if(std::make_tuple(-p.pp,-p.accuracyPercent,p.attemptId)>=
                    std::make_tuple(-e.pp,-e.accuracyPercent,e.attemptId))return {};
            }
            page.items.push_back(std::move(e));
        }
        const auto& next=j.at("next");
        if(!next.is_null()){
            page.next=next.get<std::string>();
            if(page.items.size()!=LeaderboardLimit||page.next!=page.items.back().attemptId)return {};
        }
        return page;
    }catch(const Json::exception&){return {};}
}
LeaderboardResult ReadLeaderboard(const net::HttpResult& response,std::string_view revision,const LeaderboardQuery& query){
    switch(HttpStatus(response)){
    case S::Cancelled:return {FetchStatus::Cancelled,{}};
    case S::Unauthorized:return {FetchStatus::Unauthorized,{}};
    case S::Unavailable:return {FetchStatus::Unavailable,{}};
    case S::RateLimited:return {FetchStatus::RateLimited,{}};
    case S::Waiting:{
        auto page=ParseLeaderboard(response,revision,query);
        return {page?FetchStatus::Success:FetchStatus::InvalidDescriptor,std::move(page)};
    }
    default:return {FetchStatus::TransportFailed,{}};
    }
}
std::optional<std::string> ProfilePath(std::string_view id,const ProfileQuery& query){
    if(!PackagePath(id)||(!query.after.empty()&&(!query.history||!AttemptPath(query.after))))return {};
    auto path="/api/v1/players/"+std::string(id)+"/profile";
    if(query.history)path+="?history=true";
    if(!query.after.empty())path+="&after="+query.after;
    return path;
}
std::optional<PublicProfile> ParsePublicProfile(const net::HttpResult& response,std::string_view id,const ProfileQuery& query){
    if(!ProfilePath(id,query)||response.error!=net::HttpError::None||response.status!=200||
        (response.contentType!="application/json"&&response.contentType!="application/json; charset=utf-8")||
        response.body.empty()||response.body.size()>ProfileResponseLimit)return {};
    std::string error;
    if(!core::detail::ValidateJsonStructure(response.body,error))return {};
    const auto j=Json::parse(response.body,nullptr,false);
    if(!j.is_object()||j.size()!=11)return {};
    PublicProfile profile;
    std::set<std::string> revisions,attempts;
    try{
        if(!j.at("history").is_boolean()||j.at("history").get<bool>()!=query.history)return {};
        profile.history=query.history;
        profile.id=j.at("id").get<std::string>();
        profile.displayName=j.at("displayName").get<std::string>();
        profile.createdAt=j.at("createdAt").get<std::string>();
        if(profile.id!=id||!core::utf8::ValidName(profile.displayName,64,256)||
            !Int(j,"performanceVersion",core::kPerformanceVersion,profile.performanceVersion)||profile.performanceVersion!=core::kPerformanceVersion||
            !j.at("rankedRevisions").is_number_unsigned()||
            profile.createdAt.size()<20||profile.createdAt.size()>40||profile.createdAt.back()!='Z')return {};
        for(char c:profile.createdAt)if(!((c>='0'&&c<='9')||c=='-'||c==':'||c=='.'||c=='T'||c=='Z'))return {};
        profile.rankedRevisions=j.at("rankedRevisions").get<std::uint64_t>();
        if(!Int(j,"rankingVersion",1,profile.rankingVersion)||profile.rankingVersion!=1||
            !Number(j,"totalPp",0,std::numeric_limits<double>::max(),profile.totalPp))return {};
        const auto& rank=j.at("rank");
        if(profile.rankedRevisions==0){
            if(!rank.is_null()||profile.totalPp!=0)return {};
        }else{
            if(!rank.is_number_unsigned())return {};
            profile.rank=rank.get<std::uint64_t>();
            if(*profile.rank==0)return {};
        }
        const auto& items=j.at("items");
        if(!items.is_array()||items.size()>ProfileTopLimit||(!query.history&&
            items.size()!=std::min<std::uint64_t>(profile.rankedRevisions,ProfileTopLimit)))return {};
        for(const auto& row:items){
            if(!row.is_object()||row.size()!=10)return {};
            ProfileScore e;
            e.attemptId=row.at("attemptId").get<std::string>();e.revisionId=row.at("revisionId").get<std::string>();
            e.title=row.at("title").get<std::string>();e.artist=row.at("artist").get<std::string>();
            e.difficulty=row.at("difficulty").get<std::string>();
            int flags=0;
            if(!AttemptPath(e.attemptId)||!PackagePath(e.revisionId)||
                (!query.history&&!revisions.insert(e.revisionId).second)||!attempts.insert(e.attemptId).second||e.attemptId==query.after||
                !core::utf8::ValidName(e.title,256,1024)||
                (!e.artist.empty()&&!core::utf8::ValidName(e.artist,256,1024))||
                !core::utf8::ValidName(e.difficulty,1024,1024)||
                !Number(row,"pp",0,std::numeric_limits<double>::max(),e.pp)||
                !Number(row,"accuracyPercent",0,100,e.accuracyPercent)||
                !Int(row,"maxCombo",static_cast<int>(MaxKeys),e.maxCombo)||
                !Int(row,"ratePercent",150,e.ratePercent)||!core::ValidModRate(e.ratePercent)||
                !Int(row,"modFlags",511,flags)||!core::ValidModFlags(static_cast<core::ModFlags>(flags))||
                core::Assisted(static_cast<core::ModFlags>(flags)))return {};
            e.modFlags=static_cast<core::ModFlags>(flags);
            if(!profile.items.empty()){
                const auto& p=profile.items.back();
                if(std::make_tuple(-p.pp,-p.accuracyPercent,p.attemptId)>=
                    std::make_tuple(-e.pp,-e.accuracyPercent,e.attemptId))return {};
            }
            profile.items.push_back(std::move(e));
        }
        const auto& next=j.at("next");
        if(!next.is_null()){
            if(!query.history||profile.items.size()!=ProfileTopLimit)return {};
            profile.next=next.get<std::string>();
            if(profile.next!=profile.items.back().attemptId)return {};
        }
        return profile;
    }catch(const Json::exception&){return {};}
}
ProfileResult ReadPublicProfile(const net::HttpResult& response,std::string_view id,const ProfileQuery& query){
    switch(HttpStatus(response)){
    case S::Cancelled:return {FetchStatus::Cancelled,{}};
    case S::Unauthorized:return {FetchStatus::Unauthorized,{}};
    case S::Unavailable:return {FetchStatus::Unavailable,{}};
    case S::RateLimited:return {FetchStatus::RateLimited,{}};
    case S::Waiting:{
        auto profile=ParsePublicProfile(response,id,query);
        return {profile?FetchStatus::Success:FetchStatus::InvalidDescriptor,std::move(profile)};
    }
    default:return {FetchStatus::TransportFailed,{}};
    }
}
std::string RankingPath(){
    return "/api/v1/rankings/players?limit="+std::to_string(RankingLimit);
}
std::optional<RankingPage> ParseRanking(const net::HttpResult& response){
    if(response.error!=net::HttpError::None||response.status!=200||
        (response.contentType!="application/json"&&response.contentType!="application/json; charset=utf-8")||
        response.body.empty()||response.body.size()>RankingResponseLimit)return {};
    std::string error;
    if(!core::detail::ValidateJsonStructure(response.body,error))return {};
    const auto j=Json::parse(response.body,nullptr,false);
    if(!j.is_object()||j.size()!=4)return {};
    RankingPage page;
    std::set<std::string> players;
    try{
        page.refreshedAt=j.at("refreshedAt").get<std::string>();
        if(!Int(j,"rankingVersion",1,page.rankingVersion)||page.rankingVersion!=1||
            !Int(j,"performanceVersion",core::kPerformanceVersion,page.performanceVersion)||page.performanceVersion!=core::kPerformanceVersion||
            page.refreshedAt.size()<20||page.refreshedAt.size()>40||page.refreshedAt.back()!='Z')return {};
        for(char c:page.refreshedAt)if(!((c>='0'&&c<='9')||c=='-'||c==':'||c=='.'||c=='T'||c=='Z'))return {};
        const auto& items=j.at("items");
        if(!items.is_array()||items.size()>RankingLimit)return {};
        for(const auto& row:items){
            if(!row.is_object()||row.size()!=4)return {};
            RankingEntry e;
            e.playerId=row.at("playerId").get<std::string>();e.displayName=row.at("displayName").get<std::string>();
            if(!PackagePath(e.playerId)||!players.insert(e.playerId).second||
                !core::utf8::ValidName(e.displayName,64,256)||
                !Number(row,"totalPp",0,std::numeric_limits<double>::max(),e.totalPp)||
                !row.at("rankedDifficulties").is_number_unsigned())return {};
            e.rankedDifficulties=row.at("rankedDifficulties").get<std::uint64_t>();
            if(!e.rankedDifficulties||e.rankedDifficulties>9223372036854775807ULL||
                (!page.items.empty()&&page.items.back().totalPp<e.totalPp))return {};
            // Preserve server order for ties: the wire double can collapse
            // distinct database numeric totals to the same representation.
            page.items.push_back(std::move(e));
        }
        return page;
    }catch(const Json::exception&){return {};}
}
RankingResult ReadRanking(const net::HttpResult& response){
    switch(HttpStatus(response)){
    case S::Cancelled:return {FetchStatus::Cancelled,{}};
    case S::Unauthorized:return {FetchStatus::Unauthorized,{}};
    case S::Unavailable:return {FetchStatus::Unavailable,{}};
    case S::RateLimited:return {FetchStatus::RateLimited,{}};
    case S::Waiting:{
        auto page=ParseRanking(response);
        return {page?FetchStatus::Success:FetchStatus::InvalidDescriptor,std::move(page)};
    }
    default:return {FetchStatus::TransportFailed,{}};
    }
}
std::optional<std::string> PublicScorePath(std::string_view id){
    if(!AttemptPath(id))return {};
    return "/api/v1/scores/"+std::string(id);
}
std::optional<std::string> PublicReplayPath(std::string_view id){
    auto path=PublicScorePath(id);
    if(path)*path+="/replay";
    return path;
}
std::optional<PublicScoreDetail> ParsePublicScore(const net::HttpResult& response,std::string_view id){
    if(!PublicScorePath(id)||!ValidBody(response))return {};
    std::string error;
    if(!core::detail::ValidateJsonStructure(response.body,error))return {};
    const auto j=Json::parse(response.body,nullptr,false);
    if(!j.is_object()||j.size()!=24)return {};
    try{
        PublicScoreDetail d;
        d.attemptId=j.at("attemptId").get<std::string>();
        d.playerId=j.at("playerId").get<std::string>();
        d.displayName=j.at("displayName").get<std::string>();
        d.revisionId=j.at("revisionId").get<std::string>();
        d.gameplaySha256=j.at("gameplaySha256").get<std::string>();
        d.replay.sha256=j.at("replaySha256").get<std::string>();
        if(d.attemptId!=id||!PackagePath(d.playerId)||!PackagePath(d.revisionId)||
            !core::utf8::ValidName(d.displayName,64,256)||!net::ValidDownloadIdentity({1,d.gameplaySha256})||
            !j.at("rankApproved").is_boolean()||!j.at("audioDurationMs").is_number_unsigned()||
            !j.at("replayBytes").is_number_unsigned()||!j.at("modSeed").is_number_unsigned())return {};
        d.rankApproved=j.at("rankApproved").get<bool>();
        d.audioDurationMs=j.at("audioDurationMs").get<std::uint64_t>();
        d.replay.bytes=j.at("replayBytes").get<std::uint64_t>();
        const auto seed=j.at("modSeed").get<std::uint64_t>();
        if(!d.audioDurationMs||d.audioDurationMs>86400000||!net::ValidDownloadIdentity(d.replay)||
            d.replay.bytes<core::kReplayHeaderBytes+core::kReplayEventBytes||
            d.replay.bytes>core::kMaxReplayBytes||
            (d.replay.bytes-core::kReplayHeaderBytes)%core::kReplayEventBytes||seed>4294967295ULL)return {};
        d.modSeed=static_cast<std::uint32_t>(seed);
        int flags=0;
        if(!Int(j,"judgementVersion",core::kJudgementRulesVersion,d.judgementVersion)||d.judgementVersion!=core::kJudgementRulesVersion||
            !Int(j,"difficultyVersion",core::kChartDifficultyVersion,d.difficultyVersion)||d.difficultyVersion!=core::kChartDifficultyVersion||
            !Int(j,"performanceVersion",core::kPerformanceVersion,d.performanceVersion)||d.performanceVersion!=core::kPerformanceVersion||
            !Int(j,"ratePercent",150,d.ratePercent)||!core::ValidModRate(d.ratePercent)||
            !Int(j,"modFlags",511,flags)||!core::ValidModFlags(static_cast<core::ModFlags>(flags))||
            core::Assisted(static_cast<core::ModFlags>(flags)))return {};
        d.modFlags=static_cast<core::ModFlags>(flags);
        if(!core::HasMod(d.modFlags,core::PlayMod::Random)&&d.modSeed)return {};
        auto& g=d.grades;
        if(!Int(j,"keyPresses",static_cast<int>(MaxKeys),d.keyPresses)||d.keyPresses==0||
            !Int(j,"perfect",d.keyPresses,g.perfect)||!Int(j,"good",d.keyPresses,g.good)||
            !Int(j,"bad",d.keyPresses,g.bad)||!Int(j,"miss",d.keyPresses,g.miss)||g.Resolved()!=d.keyPresses||
            !Int(j,"maxCombo",d.keyPresses-g.miss,d.maxCombo)||
            ((d.keyPresses>g.miss)&&d.maxCombo<d.keyPresses/(g.miss+1))||
            (core::HasMod(d.modFlags,core::PlayMod::SuddenDeath)&&g.miss)||
            (core::HasMod(d.modFlags,core::PlayMod::Perfect)&&(g.good+g.bad+g.miss))||
            !Number(j,"accuracyPercent",0,100,d.accuracyPercent)||std::abs(d.accuracyPercent-g.AccuracyPercent())>1e-9||
            !Number(j,"pp",0,std::numeric_limits<double>::max(),d.pp)||
            !Number(j,"stars",0,100000,d.stars)||((d.stars==0||g.miss==d.keyPresses)&&d.pp!=0))return {};
        return d;
    }catch(const Json::exception&){return {};}
}
bool VerifyPublicReplay(const PublicScoreDetail& d,const Revision& map,const core::LoadedChart& chart,
    std::string_view bytes,core::ReplayTrace& trace,core::RunStatistics* statistics){
    if(d.revisionId!=map.revisionId||d.gameplaySha256!=map.gameplaySha256||
        d.audioDurationMs!=map.audioDurationMs||d.difficultyVersion!=map.difficultyVersion||
        d.judgementVersion!=core::kJudgementRulesVersion||d.performanceVersion!=core::kPerformanceVersion||
        bytes.size()!=d.replay.bytes||bytes.size()>core::kMaxReplayBytes||
        HashContentBytes(bytes)!=d.replay.sha256)return false;
    core::ReplayTrace candidate;
    if(!core::DecodeReplay(bytes,candidate)||candidate.events.empty()||
        candidate.judgementVersion!=d.judgementVersion||candidate.ratePercent!=d.ratePercent||
        candidate.modFlags!=d.modFlags||candidate.modSeed!=d.modSeed||
        candidate.offsetSeconds!=chart.offsetSeconds)return false;
    const double duration=d.audioDurationMs/1000.0,margin=d.ratePercent/100.0+1.0;
    for(const auto& event:candidate.events)
        if(event.action==core::ReplayAction::Finish||event.songSeconds< -margin||
            event.songSeconds>duration+margin)return false;
    const auto score=core::EvaluateCompletedReplay(chart.route,chart.offsetSeconds,candidate);
    if(!score)return false;
    const auto& g=score->grades;
    if(g.Resolved()!=d.keyPresses||g.perfect!=d.grades.perfect||g.good!=d.grades.good||
        g.bad!=d.grades.bad||g.miss!=d.grades.miss||score->statistics.maxCombo!=d.maxCombo||
        std::abs(g.AccuracyPercent()-d.accuracyPercent)>1e-9)return false;
    // The server PP is presentation data. Do not compare platform-dependent
    // floating point rating calculations or submit a new score.
    if(statistics)*statistics=score->statistics;
    trace=std::move(candidate);return true;
}
SpectatorPrepareResult PrepareSpectator(RevisionSource& source,const std::filesystem::path& root,
    const SpectatorSelection& selection,const std::atomic_bool& cancel){
    using F=FetchStatus;
    const auto detailPath=PublicScorePath(selection.attemptId);
    const auto replayPath=PublicReplayPath(selection.attemptId);
    if(!detailPath||!replayPath||!PackagePath(selection.playerId)||
        (!selection.revisionId.empty()&&!PackagePath(selection.revisionId)))return {F::InvalidDescriptor,{}};
    const auto describe=[&](std::optional<PublicScoreDetail>& out){
        if(cancel.load())return F::Cancelled;
        const auto response=source.Describe(*detailPath,cancel);
        switch(HttpStatus(response)){
        case S::Cancelled:return F::Cancelled;
        case S::Unauthorized:return F::Unauthorized;
        case S::Unavailable:return F::Unavailable;
        case S::RateLimited:return F::RateLimited;
        case S::Waiting:break;
        default:return F::TransportFailed;
        }
        out=ParsePublicScore(response,selection.attemptId);
        if(!out||out->playerId!=selection.playerId||
            (!selection.revisionId.empty()&&out->revisionId!=selection.revisionId))return F::InvalidDescriptor;
        return F::Success;
    };
    std::optional<PublicScoreDetail> detail;
    auto status=describe(detail);
    if(status!=F::Success)return {status,{}};
    auto map=PrepareRevision(source,root,detail->revisionId,cancel);
    if(map.status!=F::Success||!map.lease)return {map.status==F::Success?F::LocalFailure:map.status,{}};
    const auto& identity=map.lease->Identity();
    if(identity.gameplaySha256!=detail->gameplaySha256||identity.audioDurationMs!=detail->audioDurationMs||
        identity.difficultyVersion!=detail->difficultyVersion)return {F::IntegrityFailed,{}};
    std::string bytes;
    status=DownloadReplayBytes(source,root,*replayPath,detail->replay,cancel,bytes);
    if(status!=F::Success)return {status,{}};
    auto result=std::make_unique<PreparedSpectator>();
    if(!VerifyPublicReplay(*detail,identity,map.lease->Chart(),bytes,result->trace,&result->statistics))
        return {F::IntegrityFailed,{}};
    // Reauthorize after the potentially expensive package/score verification.
    std::optional<PublicScoreDetail> confirmed;
    status=describe(confirmed);
    if(status!=F::Success)return {status,{}};
    if(confirmed->revisionId!=detail->revisionId||confirmed->gameplaySha256!=detail->gameplaySha256||
        confirmed->replay.sha256!=detail->replay.sha256||confirmed->replay.bytes!=detail->replay.bytes||
        confirmed->ratePercent!=detail->ratePercent||confirmed->modFlags!=detail->modFlags||
        confirmed->modSeed!=detail->modSeed||confirmed->audioDurationMs!=detail->audioDurationMs||
        confirmed->keyPresses!=detail->keyPresses||confirmed->grades.perfect!=detail->grades.perfect||
        confirmed->grades.good!=detail->grades.good||confirmed->grades.bad!=detail->grades.bad||
        confirmed->grades.miss!=detail->grades.miss||confirmed->maxCombo!=detail->maxCombo)
        return {F::IntegrityFailed,{}};
    if(cancel.load())return {F::Cancelled,{}};
    result->map=std::move(map.lease);result->detail=std::move(*confirmed);
    return {F::Success,std::move(result)};
}

std::optional<VerifiedScore> ParseVerifiedScore(const net::HttpResult& response,
    const AttemptReceipt& attempt,std::size_t keys){
    if(!ValidBody(response)||!AttemptPath(attempt.id)||keys==0||keys>MaxKeys||
        !core::ValidModFlags(attempt.request.modFlags)||core::Assisted(attempt.request.modFlags))return {};
    std::string error;
    if(!core::detail::ValidateJsonStructure(response.body,error))return {};
    const auto j=Json::parse(response.body,nullptr,false);
    if(!j.is_object()||j.size()!=16)return {};
    try{
        VerifiedScore s;
        s.attemptId=j.at("attemptId").get<std::string>();
        if(s.attemptId!=attempt.id||!j.at("rankApproved").is_boolean())return {};
        s.rankApproved=j.at("rankApproved").get<bool>();
        auto& g=s.grades;auto& t=s.statistics;
        const int k=static_cast<int>(keys);
        if(!Int(j,"perfect",k,g.perfect)||!Int(j,"good",k,g.good)||
            !Int(j,"bad",k,g.bad)||!Int(j,"miss",k,g.miss)||g.Resolved()!=k||
            !Int(j,"difficultyVersion",attempt.difficultyVersion,s.difficultyVersion)||
            !Int(j,"performanceVersion",attempt.performanceVersion,s.performanceVersion)||
            s.difficultyVersion!=attempt.difficultyVersion||s.performanceVersion!=attempt.performanceVersion)return {};
        const int hits=k-g.miss;
        const auto flags=attempt.request.modFlags;
        s.modFlags=flags;s.ratePercent=attempt.request.ratePercent;
        if((core::HasMod(flags,core::PlayMod::SuddenDeath)&&g.miss!=0)||
            (core::HasMod(flags,core::PlayMod::Perfect)&&g.good+g.bad+g.miss!=0))return {};
        const double window=1000*core::kBadWindowSeconds*core::WindowScale(flags);
        if(!Int(j,"maxCombo",hits,t.maxCombo)||!Int(j,"timedHits",hits,t.timedHits)||t.timedHits!=hits||
            (hits>0&&t.maxCombo<k/(g.miss+1))||
            !Number(j,"accuracyPercent",0,100,s.accuracyPercent)||
            std::abs(s.accuracyPercent-g.AccuracyPercent())>1e-9||
            !Number(j,"pp",0,std::numeric_limits<double>::max(),s.pp)||
            !Number(j,"stars",0,100000,s.stars)||
            !Number(j,"meanErrorMs",-window-1e-6,window+1e-6,t.meanErrorMs)||
            !Number(j,"unstableRate",0,window*10+1e-5,t.unstableRate)||
            (!hits&&(t.meanErrorMs!=0||s.pp!=0))||(hits<=1&&t.unstableRate!=0)||
            (s.stars==0&&s.pp!=0))return {};
        const auto& bins=j.at("histogram");
        if(!bins.is_array()||bins.size()!=core::kHitErrorBinCount)return {};
        core::HitErrorHistogram histogram{};
        int sum=0;
        for(std::size_t i=0;i<bins.size();++i){
            if(!bins[i].is_number_unsigned()||bins[i].get<std::uint64_t>()>static_cast<std::uint64_t>(hits))return {};
            histogram[i]=bins[i].get<int>();sum+=histogram[i];
        }
        if(sum!=hits)return {};
        t.histogram=histogram;
        return s;
    }catch(const Json::exception&){return {};}
}
ScoreResult PollVerifiedScore(ScoreSource& source,const AttemptReceipt& expected,
    std::size_t keys,const std::atomic_bool& cancel){
    const auto path=AttemptPath(expected.request.requestId);
    if(!path||!expected.replay||!net::ValidDownloadIdentity(*expected.replay)||!keys||keys>MaxKeys)
        return {S::InvalidResponse,{}};
    if(cancel.load())return {S::Cancelled,{}};
    const auto response=source.Get(*path,cancel);
    if(cancel.load())return {S::Cancelled,{}};
    const auto status=HttpStatus(response);
    if(status!=S::Waiting)return {status,{}};
    const auto receipt=ParseAttemptReceipt(response,expected.request);
    if(!receipt||receipt->id!=expected.id||receipt->modSeed!=expected.modSeed||
        receipt->issuedAt!=expected.issuedAt||receipt->expiresAt!=expected.expiresAt||
        !receipt->replay||receipt->replay->bytes!=expected.replay->bytes||
        receipt->replay->sha256!=expected.replay->sha256)return {S::InvalidResponse,{}};
    switch(receipt->state){
    case AttemptState::Queued:case AttemptState::Running:return {S::Waiting,{}};
    case AttemptState::Rejected:case AttemptState::Revoked:case AttemptState::Abandoned:return {S::Rejected,{}};
    case AttemptState::Failed:return {S::Failed,{}};
    case AttemptState::Expired:return {S::Expired,{}};
    case AttemptState::Verified:break;
    default:return {S::InvalidResponse,{}};
    }
    const auto scoreResponse=source.Get(*path+"/score",cancel);
    if(cancel.load())return {S::Cancelled,{}};
    const auto scoreStatus=HttpStatus(scoreResponse);
    if(scoreStatus!=S::Waiting)return {scoreStatus,{}};
    auto score=ParseVerifiedScore(scoreResponse,*receipt,keys);
    return score?ScoreResult{S::Verified,std::move(score)}:ScoreResult{S::InvalidResponse,{}};
}
#ifdef _WIN32
ScoreResult PollVerifiedScore(net::HttpsTransport& transport,std::string_view bearer,
    const AttemptReceipt& attempt,std::size_t keys,const std::atomic_bool& cancel){
    if(!net::ValidBearer(bearer))return {S::Unauthorized,{}};
    class Source final : public ScoreSource {
    public:
        Source(net::HttpsTransport& t,std::string_view b):transport(t),bearer(b){}
        net::HttpResult Get(std::string_view path,const std::atomic_bool& cancel) override {
            return transport.Get(path,bearer,AttemptResponseLimit,cancel);
        }
        net::HttpsTransport& transport;
        std::string_view bearer;
    } source(transport,bearer);
    return PollVerifiedScore(source,attempt,keys,cancel);
}
#endif
}
