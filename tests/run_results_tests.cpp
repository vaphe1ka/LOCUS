#include "app/run_results.h"
#include "app/async_result_history.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;
using locus::app::RunResultsStore;
using locus::app::RunResult;
using locus::app::RunKey;

constexpr const char* kOwner = "dddddddddddddddddddddddddddddddd";
constexpr const char* kOtherOwner = "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee";
constexpr const char* kEasyId = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr const char* kHardId = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
constexpr const char* kParallelId = "cccccccccccccccccccccccccccccccc";
constexpr const char* kRevision = "11111111111111111111111111111111";

bool Check(bool ok, const char* message) {
    if (!ok) std::cerr << "RUN_RESULTS_FAIL: " << message << '\n';
    return ok;
}

int main(int argc, char** argv) {
#ifdef _WIN32
    if (argc == 2 && std::string(argv[1]) == "--race-writer") {
        std::wstring parent(32768, L'\0');
        const DWORD length = GetEnvironmentVariableW(
            L"LOCUS_RESULTS_RACE_ROOT", parent.data(),
            static_cast<DWORD>(parent.size()));
        if (length == 0 || length >= parent.size()) return 2;
        parent.resize(length);
        RunResultsStore writer(fs::path(parent) / "Results",kOwner);
        RunResult run;
        run.id = "1760000000000"; // supplied IDs are ignored for new attempts
        run.songSetId = "parallel-set";
        run.difficultyId = kParallelId;
        run.gameplayRevision = kRevision;
        run.songTitle = "Concurrent song";
        run.chartTitle = "Concurrent chart";
        run.completedAtMs = 1760000000000LL;
        run.grades = {1, 0, 0, 0};
        run.notesJudged = 1;
        run.practiceRate = 1.0;
        std::string failure;
        return writer.Save(run, failure) ? 0 : 3;
    }
#else
    (void)argc;
    (void)argv;
#endif
    const fs::path root = fs::temp_directory_path() /
        ("locus-run-test-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    fs::create_directories(root, ec);
    if (ec) return 1;
    bool ok = true;
    RunResult combo;
    combo.notesJudged=202;
    ok &= Check(locus::app::FormatRunCombo(combo)=="--/202",
                "historical attempt does not invent missing maximum combo");
    combo.statistics=locus::core::RunStatistics{180,190,0.0,0.0};
    ok &= Check(locus::app::FormatRunCombo(combo)=="180/202",
                "combo denominator uses the recorded physical note count");
    ok &= Check(RunResult{}.judgementVersion ==
                locus::core::kJudgementRulesVersion,
                "new score records inherit the authoritative judgement revision");
    RunResultsStore store(root / "Results",kOwner);
    std::string error;
    RunResult first;
    first.songSetId = "set-123";
    first.difficultyId = kEasyId;
    first.gameplayRevision = kRevision;
    first.songTitle = u8"Ночная песня";
    first.chartTitle = u8"Лёгкая";
    first.completedAtMs = 1760000000000LL;
    first.grades = {4, 1, 1, 1};
    first.notesJudged = 7;
    first.practiceRate = 1.0;
    ok &= Check(store.Save(first, error) && error.empty() &&
                !first.id.empty(), "first completed attempt saved");

    RunResult second = first;
    second.id.clear();
    second.completedAtMs -= 1000; // Older but more accurate.
    second.grades = {6, 0, 0, 1};
    second.practiceRate = 0.75;
    ok &= Check(store.Save(second, error) && first.id != second.id,
                "another attempt creates a separate file");
    const auto history = store.Load({"set-123", kEasyId}, error);
    ok &= Check(error.empty() && history.size() == 2 &&
                history[0].id == second.id && history[1].id == first.id &&
                history[0].practiceRate == 0.75 &&
                history[1].songTitle == first.songTitle &&
                history[0].grades.perfect == 6,
                "multiple unrated runs sorted by accuracy with UTF-8 and counts");

    RunResult other = first;
    other.id.clear();
    other.difficultyId = kHardId;
    ok &= Check(store.Save(other, error) &&
                other.id != first.id && other.playerId==kOwner &&
                store.Load({"set-123", kHardId}, error).size() == 1 &&
                store.Load({"set-123", kEasyId}, error).size() == 2 &&
                store.Load({"different-set", kEasyId}, error).empty(),
                "records are isolated by set identity and persistent difficulty ID");

    RunResultsStore otherStore(root/"Results",kOtherOwner);
    RunResult foreign=first;
    ok &= Check(otherStore.Load({"set-123",kEasyId},error).empty() &&
                !otherStore.Save(foreign,error),"another player cannot see or reassign existing scores");
    foreign.playerId.clear();
    ok &= Check(otherStore.Save(foreign,error) && foreign.playerId==kOtherOwner &&
                foreign.id!=first.id &&
                otherStore.Load({"set-123",kEasyId},error).size()==1 &&
                store.Load({"set-123",kEasyId},error).size()==2,
                "separate player histories are isolated");

    locus::app::PlayerPerformanceSummary summary;
    ok &= Check(store.LoadPlayerSummary(summary,error) && summary.playCount==3 &&
                summary.ratedDifficulties==0 &&
                otherStore.LoadPlayerSummary(summary,error) && summary.playCount==1,
                "profile scan spans charts without leaking other owners");
    locus::app::PlayerProfileSnapshot gradeProfile;
    ok &= Check(store.LoadPlayerProfile(gradeProfile,error) && gradeProfile.bestRanks &&
                gradeProfile.bestRanks->Find("set-123",kEasyId,kRevision)==locus::core::ResultRank::B &&
                gradeProfile.bestRanks->Find("set-123",kHardId,kRevision)==locus::core::ResultRank::C &&
                gradeProfile.bestRanks->Find("different-set",kEasyId,kRevision)==locus::core::ResultRank::None,
                "same owner profile scan projects best local grades including unrated attempts");
    std::atomic<bool> cancelledProfile{true};
    ok &= Check(!store.LoadPlayerSummary(summary,error,&cancelledProfile) &&
                summary.playCount==1,"cancelled profile scan preserves prior snapshot");
    RunResult renamedSong = first;
    renamedSong.id.clear();
    renamedSong.songTitle = "Renamed Set";
    renamedSong.chartTitle = "Renamed Display Title";
    renamedSong.completedAtMs += 3000;
    ok &= Check(store.Save(renamedSong, error) &&
                store.Load({"set-123", kEasyId}, error).size() == 3,
                "display-title edits preserve the chart history identity");

    ok &= Check(locus::app::CompareRunRevision(first, kRevision) ==
                    locus::app::RunRevisionState::Current &&
                locus::app::CompareRunRevision(first, "") ==
                    locus::app::RunRevisionState::Unknown,
                "equal revision and missing reference are distinguished");
    RunResult differentRevision = first;
    differentRevision.id.clear();
    differentRevision.gameplayRevision = "22222222222222222222222222222222";
    differentRevision.completedAtMs += 4000;
    ok &= Check(store.Save(differentRevision, error) &&
                store.Load({"set-123", kEasyId}, error).size() == 4 &&
                locus::app::CompareRunRevision(differentRevision, kRevision) ==
                    locus::app::RunRevisionState::OlderChart,
                "old authored revision remains visible in same difficulty history");
    RunResult oldRules = first;
    oldRules.judgementVersion = 2;
    ok &= Check(locus::app::CompareRunRevision(oldRules, kRevision) ==
                    locus::app::RunRevisionState::OlderRules,
                "old scoring rules are shown separately from old chart content");

    // Deliberate corruption and abandoned .pending writes cannot create
    // phantom attempts nor prevent valid results from loading.
    fs::path easyFolder;
    for (const auto& item : fs::directory_iterator(root / "Results" / kOwner)) {
        if (fs::is_directory(item.path())) {
            bool containsEasy = false;
            for (const auto& file : fs::directory_iterator(item.path())) {
                // Find the difficulty directory by its known attempt ID.
                if (file.path().filename() == (second.id + ".json"))
                    containsEasy = true;
            }
            if (containsEasy) easyFolder = item.path();
        }
    }
    ok &= Check(!easyFolder.empty(), "record files exist on disk");
    if (!easyFolder.empty()) {
        std::ofstream(easyFolder / "corrupt.json") << "{ broken json";
        std::ofstream(easyFolder / "stale.pending") << "unfinished";
        ok &= Check(store.Load({"set-123", kEasyId}, error).size() == 4,
                    "corrupt and pending files are ignored independently");
    }

    // Reusing an input record must allocate a fresh attempt ID and never
    // replace an earlier result, even when a stale pending file exists.
    RunResult collision = first;
    collision.completedAtMs += 5000;
    collision.id = first.id;
    if (!easyFolder.empty())
        std::ofstream(easyFolder / (collision.id + "-0.pending")) << "old";
    ok &= Check(store.Save(collision, error) &&
                collision.id != first.id &&
                store.Load({"set-123", kEasyId}, error).size() == 5,
                "new attempt does not reuse the input ID");
    RunResult secondCollision = first;
    secondCollision.completedAtMs += 6000;
    secondCollision.id = first.id;
    ok &= Check(store.Save(secondCollision, error) &&
                secondCollision.id != collision.id &&
                store.Load({"set-123", kEasyId}, error).size() == 6,
                "repeated input gets a new ID despite stale pending files");

#ifdef _WIN32
    // Independent writers use the same owner, chart and completion time.
    // Both results must survive, with distinct attempt IDs.
    {
        std::wstring executable(32768, L'\0');
        const DWORD length = GetModuleFileNameW(
            nullptr, executable.data(), static_cast<DWORD>(executable.size()));
        const bool validExecutable = length > 0 && length < executable.size();
        ok &= Check(validExecutable, "child executable path available");
        if (validExecutable) {
            executable.resize(length);
            const bool envReady =
                SetEnvironmentVariableW(L"LOCUS_RESULTS_RACE_ROOT",
                                        root.c_str()) != 0;
            ok &= Check(envReady, "child process root configured");
            if (envReady) {
                PROCESS_INFORMATION workers[2]{};
                bool launched[2]{false, false};
                for (int i = 0; i < 2; ++i) {
                    STARTUPINFOW startup{};
                    startup.cb = sizeof(startup);
                    std::wstring command = L"\"" + executable +
                                           L"\" --race-writer";
                    launched[i] = CreateProcessW(
                        nullptr, command.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &startup,
                        &workers[i]) != 0;
                }
                SetEnvironmentVariableW(L"LOCUS_RESULTS_RACE_ROOT", nullptr);
                bool passed = launched[0] && launched[1];
                for (int i = 0; i < 2; ++i) {
                    if (!launched[i]) continue;
                    const DWORD waited =
                        WaitForSingleObject(workers[i].hProcess, 30000);
                    DWORD code = 1;
                    if (waited != WAIT_OBJECT_0)
                        TerminateProcess(workers[i].hProcess, 1);
                    if (waited != WAIT_OBJECT_0 ||
                        !GetExitCodeProcess(workers[i].hProcess, &code) ||
                        code != 0)
                        passed = false;
                    CloseHandle(workers[i].hThread);
                    CloseHandle(workers[i].hProcess);
                }
                const auto parallel = store.Load(
                    {"parallel-set", kParallelId}, error);
                ok &= Check(passed && error.empty() &&
                            parallel.size() == 2 &&
                            parallel[0].id != parallel[1].id,
                            "two independent writers preserve both completed attempts");
            }
        }
    }
#endif

    RunResult variable = first;
    variable.id.clear();
    variable.completedAtMs += 7000;
    variable.practiceRate = 1.0;
    variable.variablePracticeRate = true;
    variable.statistics = locus::core::RunStatistics{4, 6, -12.5, 125.0};
    const bool variableSaved = store.Save(variable, error);
    const auto variableHistory = store.Load({"set-123", kEasyId}, error);
    const auto variableRun=std::find_if(variableHistory.begin(),variableHistory.end(),
        [&](const RunResult& r) { return r.id==variable.id; });
    ok &= Check(variableSaved && error.empty() &&
                variableRun!=variableHistory.end() &&
                variableRun->variablePracticeRate &&
                variableRun->practiceRate == 1.0 &&
                variableRun->statistics &&
                variableRun->statistics->maxCombo == 4 &&
                variableRun->statistics->timedHits == 6 &&
                variableRun->statistics->meanErrorMs == -12.5 &&
                variableRun->statistics->unstableRate == 125.0 &&
                !history[0].statistics && !history[1].statistics,
                "mixed-rate run remains distinguishable after returning to 100%");

    RunResult invalidStats = variable;
    invalidStats.statistics->timedHits = 7;
    ok &= Check(!locus::app::ValidRunResult(invalidStats),
                "timing count must equal successful physical arrow count");
    invalidStats = variable;
    invalidStats.statistics->maxCombo = 2;
    ok &= Check(!locus::app::ValidRunResult(invalidStats),
                "combo must be feasible given number of misses");

    // History loads on a worker and only the latest selected difficulty may
    // publish. Repeated requests must cancel/discard earlier results.
    {
        locus::app::AsyncResultHistory reader(root / "Results",kOwner);
        std::string status;
        const RunKey easyKey{"set-123", kEasyId};
        const RunKey hardKey{"set-123", kHardId};
        ok &= Check(reader.Request(easyKey, status) && reader.Busy() &&
                    reader.Request(hardKey, status),
                    "background history reader accepts latest selection while busy");
        std::vector<RunResult> loaded;
        auto outcome = locus::app::AsyncResultHistory::PollState::Pending;
        const auto deadline = std::chrono::steady_clock::now() +
            std::chrono::seconds(15);
        while (std::chrono::steady_clock::now() < deadline) {
            outcome = reader.Poll(hardKey, loaded, status);
            if (outcome == locus::app::AsyncResultHistory::PollState::Ready ||
                outcome == locus::app::AsyncResultHistory::PollState::Failed)
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        ok &= Check(outcome == locus::app::AsyncResultHistory::PollState::Ready &&
                    loaded.size() == 1 &&
                    loaded.front().difficultyId == kHardId &&
                    !reader.Busy(),
                    "stale history never leaks into newly selected difficulty");
        std::atomic<bool> stop{true};
        std::string cancelled;
        ok &= Check(store.Load(easyKey, cancelled, &stop).empty() &&
                    cancelled.find("cancelled") != std::string::npos,
                    "cancelled history read does not publish partial attempts");
        reader.CancelAndJoin();
    }

    RunResult invalid = first;
    invalid.id.clear();
    invalid.grades.miss = -1;
    const std::size_t before = store.Load(
        {"set-123", kEasyId}, error).size();
    ok &= Check(!store.Save(invalid, error) &&
                store.Load({"set-123", kEasyId}, error).size() == before,
                "invalid judgement counts are never written");

    ok &= Check(locus::app::ValidRunResult(first) &&
                locus::app::FormatRunTimestamp(first.completedAtMs).find("UTC") !=
                    std::string::npos,
                "accuracy and UTC timestamp preserve completed-run values");
    // A corrupt Results path is a hard failure, not an empty score history.
    // The data is restored intact after the check, even on Windows.
    if (!easyFolder.empty()) {
        const fs::path held = easyFolder.string() + ".temporarily-held";
        fs::rename(easyFolder, held, ec);
        const bool parked = !ec;
        if (parked) {
            std::ofstream(easyFolder, std::ios::binary) << "not a directory";
            std::string failure;
            const auto inaccessible = store.Load({"set-123", kEasyId}, failure);
            // Windows may diagnose a non-directory path either during
            // exists() or during the subsequent directory probe. Both are
            // valid errors; only an empty-success history would be wrong.
            if (failure.empty() || !inaccessible.empty())
                std::cerr << "RUN_RESULTS_STORAGE_DIAGNOSTIC error='"
                          << failure << "' records=" << inaccessible.size()
                          << " is_file=" << fs::is_regular_file(easyFolder)
                          << '\n';
            ok &= Check(inaccessible.empty() && !failure.empty(),
                        "inaccessible results storage is not reported as no scores");
            fs::remove(easyFolder, ec);
            fs::rename(held, easyFolder, ec);
        }
        ok &= Check(parked && !ec && fs::exists(easyFolder),
                    "saved results survive a temporary directory obstruction");
    }
    // Replay sidecars do not inflate the history model or replace scores.
    {
        locus::core::Chart chart;
        chart.turns = {{2,locus::core::Heading::UpRight,1000},
                       {4,locus::core::Heading::Left,2000}};
        locus::core::TurnJudge judge(chart);
        judge.BeginReplayCapture();
        judge.PressHeading(locus::core::Heading::Up,1.0);
        judge.PressHeading(locus::core::Heading::Right,1.05);
        judge.Advance(2.3);
        RunResult run = first;
        run.id.clear();
        run.songSetId = "replay-set";
        run.completedAtMs += 90000;
        run.grades = judge.Counts();
        run.notesJudged = judge.Counts().Resolved();
        run.statistics = judge.Statistics();
        const auto* trace = judge.CompletedReplay();
        const bool saved = trace && store.Save(run,error,trace);
        const auto records = store.Load({run.songSetId,run.difficultyId},error);
        locus::core::ReplayTrace decoded;
        ok &= Check(saved && records.size() == 1 && records[0].hasReplay &&
                    records[0].statistics && records[0].statistics->histogram == run.statistics->histogram &&
                    store.LoadReplay(records[0],decoded,error) &&
                    locus::app::VerifyRunReplay(records[0],decoded,chart,kRevision,0.0) &&
                    !locus::app::VerifyRunReplay(records[0],decoded,chart,"old",0.0),
                    "replay round trip and matching chart revision verification");
        RunResult invalidHistogram=run;
        ++(*invalidHistogram.statistics->histogram)[0];
        ok &= Check(!locus::app::ValidRunResult(invalidHistogram),
                    "histogram sample count must equal actual hits");
        RunResult collision = run;
        collision.id = std::to_string(run.completedAtMs);
        ok &= Check(store.Save(collision,error,trace) &&
                    collision.id != run.id && collision.hasReplay,
                    "saving another replay allocates a new attempt ID");
        fs::path sidecar;
        for (const auto& item : fs::recursive_directory_iterator(root / "Results")) {
            if (item.path().filename() == run.id + ".locus-replay") {
                sidecar = item.path();
                break;
            }
        }
        if (!sidecar.empty()) std::ofstream(sidecar,std::ios::binary|std::ios::trunc) << "bad";
        ok &= Check(!sidecar.empty() && !store.LoadReplay(run,decoded,error) &&
                    store.Load({run.songSetId,run.difficultyId},error).size() == 2,
                    "corrupt sidecar does not hide either score");
    }
    {
        RunResult rated=first;
        rated.songSetId="performance-set";
        rated.performanceDifficulty=locus::core::PerformanceDifficulty{
            locus::core::kChartDifficultyVersion,4.0,static_cast<std::size_t>(rated.notesJudged)};
        ok &= Check(store.Save(rated,error),"rated result saved");
        const auto saved=store.Load({rated.songSetId,rated.difficultyId},error);
        ok &= Check(saved.size()==1 && saved.front().performanceDifficulty &&
                    saved.front().performanceDifficulty->stars==4.0 &&
                    locus::app::RunPerformance(saved.front())==locus::app::RunPerformance(rated),
                    "difficulty inputs and derived PP round trip");
    }
    {
        locus::app::AsyncRunWriter writer(store);
        auto record=first;
        record.songSetId="async-result-set";
        record.id.clear();
        record.performanceDifficulty.reset();
        record.grades={2,0,0,0};
        record.notesJudged=2;
        record.statistics.reset();
        record.completedAtMs=0;
        locus::core::Chart chart;
        chart.turns={{2,locus::core::Heading::Up,1000},{4,locus::core::Heading::Right,2000}};
        locus::core::TurnJudge judge(chart);
        judge.BeginReplayCapture();
        judge.PressHeading(locus::core::Heading::Up,1.0);
        judge.PressHeading(locus::core::Heading::Right,2.0);
        auto replay=judge.TakeCompletedReplay();
        ok &= Check(writer.Submit({41,record,std::move(replay),chart,0.0},error),
                    "async writer accepts immutable completed attempt");
        record.chartTitle="Second attempt";
        ok &= Check(writer.Submit({42,record,{},chart,0.0},error),
                    "async writer retains FIFO rather than dropping a completion");
        std::optional<locus::app::RunSaveOutcome> outcome;
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while (!outcome && std::chrono::steady_clock::now()<deadline) {
            outcome=writer.Poll();
            if (!outcome) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        ok &= Check(outcome && outcome->ticket==41 && outcome->saved &&
                    outcome->saved->hasReplay && outcome->saved->performanceDifficulty &&
                    outcome->saved->completedAtMs>0,"worker computes PP and commits replay before publishing");
        writer.Finish();
        const auto records=store.Load({record.songSetId,record.difficultyId},error);
        ok &= Check(records.size()==2 && error.empty(),"normal shutdown drains every accepted completion");
    }
    // A transient filesystem obstruction must retain the exact attempt
    // until retry, rather than consuming the only copy of its replay.
    {
        const auto obstructed=root/"retry-results";
        { std::ofstream out(obstructed); out<<"temporarily unavailable"; }
        RunResultsStore retryStore(obstructed,kOwner);
        locus::app::AsyncRunWriter writer(retryStore);
        auto record=first;
        record.songSetId="retry-set";
        record.id.clear();
        record.statistics.reset();
        record.grades={1,0,0,0};
        record.notesJudged=1;
        record.accuracyPercent=100.0;
        record.performanceDifficulty.reset();
        locus::core::Chart chart;
        chart.turns={{2,locus::core::Heading::Up,1000}};
        locus::core::TurnJudge judge(chart);
        judge.BeginReplayCapture();
        judge.PressHeading(locus::core::Heading::Up,1.0);
        ok &= Check(writer.Submit({91,record,judge.TakeCompletedReplay(),chart,0.0},error),
                    "retry writer accepts completion");
        const auto await=[&] {
            std::optional<locus::app::RunSaveOutcome> outcome;
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            while (!outcome && std::chrono::steady_clock::now()<deadline) {
                outcome=writer.Poll();
                if (!outcome) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return outcome;
        };
        auto outcome=await();
        ok &= Check(outcome && !outcome->saved && outcome->retrying && outcome->ticket==91,
                    "transient result failure is retained for retry");
        fs::remove(obstructed,ec);
        outcome=await();
        ok &= Check(!ec && outcome && outcome->saved && outcome->saved->hasReplay &&
                    !outcome->retrying && outcome->ticket==91,
                    "successful retry commits the original replay and ticket");
        writer.Finish();
        const auto records=retryStore.Load({record.songSetId,record.difficultyId},error);
        ok &= Check(records.size()==1 && records.front().hasReplay && error.empty(),
                    "retry never duplicates the committed attempt");
    }
    // Simulate process loss after journal publication, after sidecar
    // publication, and after the summary commit marker but before cleanup.
    {
        const auto recoveryRoot=root/"recovery";
        RunResultsStore beforeCrash(recoveryRoot,kOwner);
        RunResultsStore restarted(recoveryRoot,kOwner);
        auto record=first;
        record.songSetId="recovery-set";
        record.statistics.reset();
        record.grades={1,0,0,0};
        record.notesJudged=1;
        locus::core::Chart chart;
        chart.turns={{2,locus::core::Heading::Up,1000}};
        locus::core::TurnJudge judge(chart);
        judge.BeginReplayCapture();
        judge.PressHeading(locus::core::Heading::Up,1.0);
        const auto trace=judge.TakeCompletedReplay();
        ok &= Check(trace && beforeCrash.Stage(record,error,&*trace) && record.hasReplay &&
            restarted.Load({record.songSetId,record.difficultyId},error).empty(),
            "flushed journal precedes score visibility");
        const auto pending=recoveryRoot/kOwner/".pending-runs";
        const auto journal=pending/(record.id+".locus-run-pending");
        const auto read=[](const fs::path& path) {
            std::ifstream in(path,std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(in),{});
        };
        const auto bytes=read(journal);
        ok &= Check(!bytes.empty() && restarted.RecoverPending(error)==1 && error.empty(),
            "restart recovers a staged attempt");
        auto records=restarted.Load({record.songSetId,record.difficultyId},error);
        locus::core::ReplayTrace decoded;
        ok &= Check(records.size()==1 && records.front().id==record.id &&
            restarted.LoadReplay(records.front(),decoded,error),"recovery preserves replay and attempt identity");
        ok &= Check(beforeCrash.CommitStaged(record,error),"live writer tolerates concurrent recovery");
        { std::ofstream out(journal,std::ios::binary); out<<bytes; }
        ok &= Check(restarted.RecoverPending(error)==1 && !fs::exists(journal) &&
            restarted.Load({record.songSetId,record.difficultyId},error).size()==1,
            "replaying journal after commit is idempotent");
        // Sidecar already exists but the summary has not been published.
        fs::path summaryPath;
        for (const auto& entry:fs::recursive_directory_iterator(recoveryRoot))
            if (entry.path().filename()==record.id+".json") summaryPath=entry.path();
        ok &= Check(!summaryPath.empty(),"recovered summary found");
        if (!summaryPath.empty()) {
            fs::remove(summaryPath,ec);
            { std::ofstream out(journal,std::ios::binary); out<<bytes; }
            ok &= Check(!ec && restarted.RecoverPending(error)==1 &&
                restarted.Load({record.songSetId,record.difficultyId},error).size()==1,
                "sidecar-only interruption resumes same attempt");
        }
        // A conflicting pre-existing sidecar must not be overwritten or
        // cause the journal to disappear, even on a later restart.
        if (!summaryPath.empty()) {
            const auto sidecar=summaryPath.parent_path()/(record.id+".locus-replay");
            const auto correctReplay=read(sidecar);
            fs::remove(summaryPath,ec);
            { std::ofstream out(sidecar,std::ios::binary|std::ios::trunc); out<<"conflict"; }
            { std::ofstream out(journal,std::ios::binary); out<<bytes; }
            ok &= Check(restarted.RecoverPending(error)==0 && !error.empty() &&
                fs::exists(journal) && read(sidecar)=="conflict" && !fs::exists(summaryPath),
                "conflicting publication retains original bytes and pending attempt");
            { std::ofstream out(sidecar,std::ios::binary|std::ios::trunc); out<<correctReplay; }
            ok &= Check(restarted.RecoverPending(error)==1 && !fs::exists(journal) &&
                restarted.Load({record.songSetId,record.difficultyId},error).size()==1,
                "repair permits idempotent recovery");
        }
        const auto unknown=pending/"unknown.tmp";
        const auto corrupt=pending/"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.locus-run-pending";
        { std::ofstream out(unknown); out<<"unowned"; }
        { std::ofstream out(corrupt); out<<"bad"; }
        ok &= Check(restarted.RecoverPending(error)==0 && !error.empty() &&
            fs::exists(unknown) && fs::exists(corrupt),
            "recovery retains unknown and corrupt files");
        RunResultsStore otherOwner(recoveryRoot,kOtherOwner);
        ok &= Check(otherOwner.RecoverPending(error)==0 && error.empty(),"recovery is owner scoped");
    }
    // The JSON history stays small: replay payloads live in sidecars.
    fs::remove_all(root, ec);
    return ok ? 0 : 1;
}
