#include "app/online_score.h"
#include "core/performance.h"
#include <nlohmann/json.hpp>
#include <cstdlib>
#include <iostream>
using namespace locus;
using namespace locus::app;
using namespace locus::app::online;
using Json=nlohmann::json;
namespace {
void Check(bool ok,const char* message){if(!ok){std::cerr<<message<<'\n';std::exit(1);}}
net::HttpResult Response(const Json& j){return {net::HttpError::None,200,j.dump(),"application/json"};}
struct Source:ScoreSource{
    net::HttpResult attempt,score;
    int reads=0;
    std::string path;
    net::HttpResult Get(std::string_view p,const std::atomic_bool&) override{
        ++reads;path=std::string(p);
        return p.substr(p.size()-6)=="/score"?score:attempt;
    }
};
}
int main(){
    {
        const std::string id="10000000-0000-0000-0000-000000000001";
        core::LoadedChart chart;
        chart.route.turns={{2,core::Heading::Right,1000},{3,core::Heading::Up,1500}};
        core::TurnJudge judge(chart.route);
        judge.BeginReplayCapture(100);
        judge.PressHeading(core::Heading::Right,1.0);
        judge.PressHeading(core::Heading::Up,1.5);
        Check(judge.CompletedReplay()!=nullptr,"public replay fixture");
        std::string bytes;
        Check(core::EncodeReplay(*judge.CompletedReplay(),bytes),"encode public replay");
        Revision map;map.revisionId="30000000-0000-0000-0000-000000000001";
        map.gameplaySha256=std::string(64,'a');map.audioDurationMs=3000;
        map.difficultyVersion=core::kChartDifficultyVersion;
        const auto& g=judge.Counts();
        Json detail={{"attemptId",id},{"playerId","20000000-0000-0000-0000-000000000001"},
            {"displayName","Alpha"},{"revisionId",map.revisionId},{"gameplaySha256",map.gameplaySha256},
            {"audioDurationMs",map.audioDurationMs},{"judgementVersion",core::kJudgementRulesVersion},
            {"difficultyVersion",core::kChartDifficultyVersion},{"performanceVersion",core::kPerformanceVersion},
            {"ratePercent",100},{"modFlags",0},{"modSeed",0},{"replaySha256",HashContentBytes(bytes)},
            {"replayBytes",bytes.size()},{"keyPresses",g.Resolved()},{"perfect",g.perfect},{"good",g.good},
            {"bad",g.bad},{"miss",g.miss},{"maxCombo",judge.MaxCombo()},{"accuracyPercent",g.AccuracyPercent()},
            {"pp",12.5},{"stars",2.0},{"rankApproved",false}};
        const auto parsed=ParsePublicScore(Response(detail),id);
        Check(parsed.has_value(),"public score descriptor");
        core::ReplayTrace trace;
        Check(VerifyPublicReplay(*parsed,map,chart,bytes,trace)&&trace.events.size()==judge.CompletedReplay()->events.size(),
            "public replay verified by shared judge");
        auto corrupt=bytes;corrupt.back()^=1;
        Check(!VerifyPublicReplay(*parsed,map,chart,corrupt,trace),"replay digest mismatch");
        auto wrong=map;wrong.gameplaySha256=std::string(64,'b');
        Check(!VerifyPublicReplay(*parsed,wrong,chart,bytes,trace),"wrong immutable chart");
        auto modified=*parsed;modified.ratePercent=125;
        Check(!VerifyPublicReplay(modified,map,chart,bytes,trace),"wrong replay settings");
        modified=*parsed;modified.grades.perfect--;modified.grades.good++;
        Check(!VerifyPublicReplay(modified,map,chart,bytes,trace),"claimed grade mismatch");
        auto bad=detail;bad["replayBytes"]=core::kMaxReplayBytes+1;
        Check(!ParsePublicScore(Response(bad),id),"oversized replay");
        bad=detail;bad["modFlags"]=64;
        Check(!ParsePublicScore(Response(bad),id),"assisted score");
        Check(!PublicReplayPath("../bad")&&!ParsePublicScore(Response(detail),map.revisionId),"bind public score ID");
    }
    {
        Json row={{"playerId","20000000-0000-0000-0000-000000000001"},{"displayName","Alpha"},
            {"totalPp",39.5},{"rankedDifficulties",2}};
        Json page={{"rankingVersion",1},{"performanceVersion",core::kPerformanceVersion},{"refreshedAt","2026-11-29T10:00:00Z"},
            {"items",Json::array({row})}};
        auto parsed=ParseRanking(Response(page));
        Check(parsed&&parsed->items[0].totalPp==39.5&&parsed->items[0].rankedDifficulties==2,"ranking contract");
        auto bad=page;bad["rankingVersion"]=2;Check(!ParseRanking(Response(bad)),"unknown ranking version");
        bad=page;bad["items"][0]["rankedDifficulties"]=0;Check(!ParseRanking(Response(bad)),"zero ranked difficulties");
        bad=page;bad["items"].push_back(row);Check(!ParseRanking(Response(bad)),"duplicate ranking player");
        bad["items"][1]["playerId"]="20000000-0000-0000-0000-000000000002";
        bad["items"][1]["totalPp"]=40;Check(!ParseRanking(Response(bad)),"invalid ranking order");
        bad["items"][1]["totalPp"]=39.5;Check(ParseRanking(Response(bad)).has_value(),"preserve server tie order");
        bad=page;bad["items"]=Json::array();Check(ParseRanking(Response(bad)).has_value(),"empty ranking");
    }
    {
        const std::string id="20000000-0000-0000-0000-000000000001";
        Json score={{"attemptId","10000000-0000-0000-0000-000000000001"},
            {"revisionId","30000000-0000-0000-0000-000000000001"},{"title","Song"},{"artist",""},
            {"difficulty","Hard"},{"pp",20.0},{"accuracyPercent",99.0},{"maxCombo",10},{"ratePercent",100},{"modFlags",0}};
        Json profile={{"id",id},{"displayName","Alpha"},{"createdAt","2026-01-01T00:00:00Z"},
            {"performanceVersion",core::kPerformanceVersion},{"rankedRevisions",1},{"items",Json::array({score})},
            {"rankingVersion",1},{"totalPp",20.0},{"rank",1},{"history",false},{"next",nullptr}};
        auto parsed=ParsePublicProfile(Response(profile),id);
        Check(parsed&&parsed->rankedRevisions==1&&parsed->items.front().pp==20.0&&parsed->rank==1&&parsed->totalPp==20.0,"public ranked profile");
        Check(ProfilePath(id)&&!ProfilePath("../bad"),"profile path");
        auto bad=profile;bad["id"]=score["attemptId"];Check(!ParsePublicProfile(Response(bad),id),"wrong profile identity");
        bad=profile;bad["rankedRevisions"]=2;Check(!ParsePublicProfile(Response(bad),id),"inconsistent top count");
        bad["items"].push_back(score);Check(!ParsePublicProfile(Response(bad),id),"duplicate revision");
        bad=profile;bad["items"][0]["pp"]=-1;Check(!ParsePublicProfile(Response(bad),id),"invalid top score");
        bad=profile;bad["rank"]=nullptr;Check(!ParsePublicProfile(Response(bad),id),"missing ranked position");
        bad=profile;bad["rank"]=0;Check(!ParsePublicProfile(Response(bad),id),"zero rank");
        bad=profile;bad["totalPp"]=-1;Check(!ParsePublicProfile(Response(bad),id),"negative total PP");
        bad=profile;bad["rankingVersion"]=2;Check(!ParsePublicProfile(Response(bad),id),"unsupported ranking version");
        bad=profile;bad["items"]=Json::array();bad["rankedRevisions"]=0;bad["rank"]=nullptr;bad["totalPp"]=0;
        Check(ParsePublicProfile(Response(bad),id).has_value(),"empty profile");
        auto publicHistory=profile;publicHistory["history"]=true;
        auto repeat=score;repeat["attemptId"]="10000000-0000-0000-0000-000000000002";repeat["pp"]=19.0;
        publicHistory["items"].push_back(repeat);
        ProfileQuery history{true,{}};
        Check(ParsePublicProfile(Response(publicHistory),id,history).has_value(),"public history retains multiple scores per map");
        Check(!ParsePublicProfile(Response(publicHistory),id),"history mode bound to request");
        history.after=repeat["attemptId"].get<std::string>();
        Check(!ParsePublicProfile(Response(publicHistory),id,history),"cursor cannot repeat");
        Check(!ProfilePath(id,{false,history.after}),"best profile has no cursor");
        Check(ReadPublicProfile({net::HttpError::None,404,{},{}},id).status==FetchStatus::Unavailable,"missing profile");
    }
    {
        const std::string revision="30000000-0000-0000-0000-000000000001";
        Json row={{"attemptId","10000000-0000-0000-0000-000000000001"},
            {"playerId","20000000-0000-0000-0000-000000000001"},{"displayName","Player"},
            {"pp",12.5},{"accuracyPercent",99.0},{"maxCombo",10},{"ratePercent",100},{"modFlags",0}};
        row["rankApproved"]=true;
        Json page={{"revisionId",revision},{"performanceVersion",core::kPerformanceVersion},{"policyVersion",1},{"ranked",true},{"items",Json::array({row})},{"firstRank",1},{"ownRank",nullptr},{"next",nullptr}};
        Check(LeaderboardPath(revision)&&!LeaderboardPath("../bad"),"leaderboard request path");
        auto parsed=ParseLeaderboard(Response(page),revision);
        Check(parsed&&parsed->ranked&&parsed->items.size()==1&&parsed->items[0].pp==12.5&&parsed->items[0].rankApproved,"leaderboard contract");
        auto unranked=page;unranked["ranked"]=false;unranked["items"][0]["rankApproved"]=false;
        auto local=ParseLeaderboard(Response(unranked),revision);
        Check(local&&!local->ranked&&!local->items[0].rankApproved,"unranked visible score");
        auto bad=page;bad["revisionId"]=row["attemptId"];Check(!ParseLeaderboard(Response(bad),revision),"wrong revision");
        bad=page;bad["performanceVersion"]=1;Check(!ParseLeaderboard(Response(bad),revision),"wrong PP version");
        bad=page;bad["items"].push_back(row);Check(!ParseLeaderboard(Response(bad),revision),"duplicate player");
        bad=page;bad["items"][0]["accuracyPercent"]=101;Check(!ParseLeaderboard(Response(bad),revision),"invalid accuracy");
        bad=page;bad["items"][0]["pp"]=-1;Check(!ParseLeaderboard(Response(bad),revision),"invalid PP");
        bad=page;auto second=row;second["playerId"]="20000000-0000-0000-0000-000000000002";
        second["attemptId"]="10000000-0000-0000-0000-000000000002";second["pp"]=13;
        bad["items"].push_back(second);Check(!ParseLeaderboard(Response(bad),revision),"invalid order");
        second["pp"]=12;bad["items"][1]=second;Check(ParseLeaderboard(Response(bad),revision).has_value(),"server order");
        bad=page;bad["items"]=Json::array();bad["firstRank"]=0;Check(ParseLeaderboard(Response(bad),revision).has_value(),"empty ranked board");
        LeaderboardQuery query;query.playerId=row["playerId"].get<std::string>();query.ratePercent=100;query.modFlags=0;
        bad=page;bad["ownRank"]=1;
        Check(LeaderboardPath(revision,query)&&ParseLeaderboard(Response(bad),revision,query),"own rank and exact mod filter");
        bad["ownRank"]=2;Check(!ParseLeaderboard(Response(bad),revision,query),"incorrect own rank");
        bad["ownRank"]=1;query.ratePercent=125;Check(!ParseLeaderboard(Response(bad),revision,query),"wrong mod category");
        Check(ReadLeaderboard({net::HttpError::None,404,{},{ }},revision).status==FetchStatus::Unavailable,"hidden or missing board unavailable");
    }
    {
        const std::string id="10000000-0000-0000-0000-000000000001";
        const std::string request="20000000-0000-0000-0000-000000000001";
        const std::string revision="30000000-0000-0000-0000-000000000001";
        nlohmann::json row={{"attemptId",id},{"requestId",request},{"revisionId",revision},
            {"title","Song"},{"artist",""},{"difficulty","Hard"},{"ratePercent",100},
            {"modFlags",0},{"modSeed",0},{"judgementVersion",1},{"difficultyVersion",4},
            {"performanceVersion",core::kPerformanceVersion},{"stars",2.5},{"pp",10.0},{"accuracyPercent",100.0},
            {"maxCombo",3},{"perfect",3},{"good",0},{"bad",0},{"miss",0},
            {"rankApproved",false},{"verifiedAt","2026-11-29T10:00:00Z"}};
        nlohmann::json page={{"items",nlohmann::json::array({row})},{"next",nullptr}};
        const auto parse=[&]{
            return locus::app::online::ParseHistory({locus::app::net::HttpError::None,200,
                page.dump(),"application/json"});
        };
        if(!parse()||parse()->items.front().pp!=10.0)return 1;
        page["items"][0]["accuracyPercent"]=99;
        if(parse())return 1;
        page["items"][0]=row;
        page["items"].push_back(row);
        if(parse())return 1;
        page["items"]=nlohmann::json::array({row});page["next"]=id;
        if(parse())return 1;
    }
    AttemptReceipt a;
    a.id="10000000-0000-0000-0000-000000000001";
    a.request={"20000000-0000-4000-8000-000000000001","30000000-0000-0000-0000-000000000001",std::string(64,'a'),3000,100,0};
    a.issuedAt="2026-01-01T00:00:00Z";a.expiresAt="2026-01-04T00:00:00Z";
    a.judgementVersion=core::kJudgementRulesVersion;a.difficultyVersion=core::kChartDifficultyVersion;
    a.performanceVersion=core::kPerformanceVersion;
    a.replay=net::DownloadIdentity{36,std::string(64,'b')};
    Json bins=Json::array();for(int i=0;i<36;++i)bins.push_back(i==18?3:0);
    Json score={{"attemptId",a.id},{"perfect",2},{"good",1},{"bad",0},{"miss",1},{"maxCombo",2},
        {"accuracyPercent",68.75},{"difficultyVersion",a.difficultyVersion},{"performanceVersion",a.performanceVersion},
        {"pp",12.5},{"rankApproved",false},{"stars",2.0},{"timedHits",3},{"meanErrorMs",2.5},{"unstableRate",8.0},{"histogram",bins}};
    auto parsed=ParseVerifiedScore(Response(score),a,4);
    Check(parsed&&parsed->pp==12.5&&!parsed->rankApproved&&parsed->grades.Resolved()==4&&
        parsed->statistics.histogram&&(*parsed->statistics.histogram)[18]==3,"score contract");
    for(auto field:{"attemptId","perfect","good","bad","miss","maxCombo","accuracyPercent","difficultyVersion",
        "performanceVersion","pp","rankApproved","stars","timedHits","meanErrorMs","unstableRate","histogram"}){
        auto bad=score;bad[field]=nullptr;Check(!ParseVerifiedScore(Response(bad),a,4),"null field");
    }
    auto bad=score;bad["accuracyPercent"]=100;Check(!ParseVerifiedScore(Response(bad),a,4),"wrong accuracy");
    bad=score;bad["histogram"][18]=2;Check(!ParseVerifiedScore(Response(bad),a,4),"wrong histogram");
    bad=score;bad["maxCombo"]=4;Check(!ParseVerifiedScore(Response(bad),a,4),"wrong combo");
    bad=score;bad["pp"]=-1;Check(!ParseVerifiedScore(Response(bad),a,4),"negative pp");
    bad=score;bad["attemptId"]=a.request.requestId;Check(!ParseVerifiedScore(Response(bad),a,4),"wrong attempt");
    bad=score;bad["rankApproved"]=true;Check(ParseVerifiedScore(Response(bad),a,4)->rankApproved,"approval separate");
    Check(!ParseVerifiedScore(Response(score),a,5),"wrong scorable count");
    auto duplicate=Response(score);duplicate.body="{\"pp\":0,"+duplicate.body.substr(1);
    Check(!ParseVerifiedScore(duplicate,a,4),"duplicate property");
    Json receipt={{"id",a.id},{"requestId",a.request.requestId},{"revisionId",a.request.revisionId},
        {"gameplaySha256",a.request.gameplaySha256},{"audioDurationMs",a.request.audioDurationMs},
        {"ratePercent",100},{"modFlags",0},{"modSeed",0},{"judgementVersion",a.judgementVersion},
        {"difficultyVersion",a.difficultyVersion},{"performanceVersion",a.performanceVersion},
        {"issuedAt",a.issuedAt},{"expiresAt",a.expiresAt},{"state","queued"},
        {"replaySha256",a.replay->sha256},{"replayBytes",a.replay->bytes}};
    Source source;source.attempt=Response(receipt);source.score=Response(score);
    std::atomic_bool cancel{false};
    using S=ScoreStatus;
    Check(PollVerifiedScore(source,a,4,cancel).status==S::Waiting&&source.reads==1,"queued no score");
    receipt["state"]="rejected";source.attempt=Response(receipt);
    Check(PollVerifiedScore(source,a,4,cancel).status==S::Rejected&&source.reads==2,"rejected no score");
    receipt["state"]="verified";receipt["replaySha256"]=std::string(64,'c');source.attempt=Response(receipt);
    Check(PollVerifiedScore(source,a,4,cancel).status==S::InvalidResponse&&source.reads==3,"wrong replay");
    receipt["replaySha256"]=a.replay->sha256;source.attempt=Response(receipt);
    auto result=PollVerifiedScore(source,a,4,cancel);
    Check(result.status==S::Verified&&result.score&&result.score->pp==12.5&&source.reads==5&&
        source.path==*AttemptPath(a.request.requestId)+"/score","verified fetch");
    cancel=true;Check(PollVerifiedScore(source,a,4,cancel).status==S::Cancelled&&source.reads==5,"cancelled");
    return 0;
}
