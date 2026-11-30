#include "app/run_result_model.h"
#include "core/chart_revision.h"
#include <iostream>
#include <limits>

using namespace locus;
int main() {
    core::LoadedChart chart;
    chart.route.turns={{2,core::Heading::Right,1000}};
    core::TurnJudge judge(chart.route);
    judge.BeginReplayCapture();
    judge.PressHeading(core::Heading::Right,1.0);
    app::CompletedRunContext context;
    context.completedThisFrame=true;
    context.key={"set","aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"};
    context.songTitle="Song"; context.chartTitle="Hard";
    context.gameplayRevision=core::ChartGameplayRevision(chart);
    context.grades=judge.Counts(); context.scorableCount=judge.ScorableCount();
    context.statistics=judge.Statistics(); context.replay=judge.CompletedReplay();
    std::string error;
    auto result=app::BuildCompletedRun(context,error);
    if (!result || result->accuracyPercent!=100.0 || !result->id.empty() ||
        result->completedAtMs!=0 || !context.replay) {
        std::cerr<<"Could not build pure completed-run snapshot: "<<error<<'\n'; return 1;
    }
    result->id="bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"; result->playerId="cccccccccccccccccccccccccccccccc"; result->completedAtMs=1000;
    if (!app::ValidRunResult(*result) ||
        !app::VerifyRunReplay(*result,*context.replay,chart.route,context.gameplayRevision,0.0)) {
        std::cerr<<"Portable score model did not reproduce completed run\n"; return 1;
    }
    auto make=[&](char id,int stars,core::GradeCounts grades,std::int64_t time) {
        auto run=*result;
        run.id=std::string(32,id);
        run.completedAtMs=time;
        run.grades=grades;
        run.notesJudged=grades.Resolved();
        run.accuracyPercent=grades.AccuracyPercent();
        run.statistics.reset();
        if (stars>=0) run.performanceDifficulty=core::PerformanceDifficulty{
            core::kChartDifficultyVersion,static_cast<double>(stars),
            static_cast<std::size_t>(run.notesJudged)};
        return run;
    };
    const auto best=make('1',10,{9,1,0,0},100);
    const auto weaker=make('2',1,{10,0,0,0},900);
    const auto tied=make('3',1,{10,0,0,0},900);
    const auto zero=make('4',0,{10,0,0,0},200);
    const auto unrated=make('5',-1,{10,0,0,0},1000);
    const auto unratedBad=make('6',-1,{1,9,0,0},2000);
    const auto newer=make('7',1,{10,0,0,0},1000);
    std::vector<app::RunResult> history{unratedBad,tied,zero,best,unrated,weaker,newer};
    for (const auto& run : history) if (!app::ValidRunResult(run)) return 1;
    app::SortRunHistory(history);
    const std::string expected="1723456";
    for (std::size_t i=0;i<history.size();++i)
        if (history[i].id!=std::string(32,expected[i])) {
            std::cerr<<"Score history ordering mismatch\n"; return 1;
        }
    {
        auto old=unrated;
        old.id=std::string(32,'8');
        old.gameplayRevision=std::string(32,'a');
        auto obsolete=unrated;
        obsolete.id=std::string(32,'9');
        obsolete.judgementVersion=core::kJudgementRulesVersion+1;
        auto foreign=unrated;
        foreign.id=std::string(32,'a');
        foreign.playerId=std::string(32,'d');
        auto b=make('b',-1,{8,0,0,2},100);
        auto profile=app::ProjectPlayerProfile(result->playerId,{best,b,old,obsolete,foreign});
        if (!profile.bestRanks ||
            profile.bestRanks->Find(best.songSetId,best.difficultyId,best.gameplayRevision)!=core::ResultRank::S ||
            profile.bestRanks->Find(old.songSetId,old.difficultyId,old.gameplayRevision)!=core::ResultRank::SS ||
            profile.bestRanks->Find(best.songSetId,best.difficultyId,"unknown")!=core::ResultRank::None) {
            std::cerr<<"Best grade projection mixed owners, revisions or judgement versions\n"; return 1;
        }
        profile=app::ProjectPlayerProfile(result->playerId,{best,unrated});
        if (profile.bestRanks->Find(best.songSetId,best.difficultyId,best.gameplayRevision)!=core::ResultRank::SS) {
            std::cerr<<"Unrated higher grade must beat rated lower grade\n"; return 1;
        }
    }
    context.spectator=true;
    if (app::BuildCompletedRun(context,error) || !error.empty()) return 1;
    context.spectator=false;
    context.grades.perfect=std::numeric_limits<int>::max();
    context.grades.good=std::numeric_limits<int>::max();
    if (app::BuildCompletedRun(context,error)) return 1;
    return 0;
}
