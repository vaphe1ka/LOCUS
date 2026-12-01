#include "app/run_results.h"
#include "app/atomic_text_file.h"
#include "app/local_identity.h"

#include "core/utf8.h"
#include "core/chart_json.h"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <system_error>

namespace locus::app {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;

// Two independently seeded FNV-1a halves: opaque stable directory names,
// no user-controlled path segments or platform-dependent std::hash.
std::string PathToken(const RunKey& key) {
    const std::string source = key.songSetId + std::string(1, '\0') +
                               key.difficultyId;
    const auto hash = [&](std::uint64_t seed) {
        std::uint64_t h = seed;
        for (unsigned char c : source) {
            h ^= c;
            h *= 1099511628211ULL;
        }
        return h;
    };
    std::ostringstream out;
    out << std::hex << std::setfill('0') <<
        std::setw(16) << hash(14695981039346656037ULL) <<
        std::setw(16) << hash(1099511628211ULL);
    return out.str();
}

std::int64_t ClockMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

Json Encode(const RunResult& r) {
    Json result{
        {"version", 3}, {"id", r.id}, {"playerId", r.playerId}, {"songSetId", r.songSetId},
        {"difficultyId", r.difficultyId},
        {"gameplayRevision", r.gameplayRevision},
        {"judgementVersion", r.judgementVersion},
        {"songTitle", r.songTitle}, {"chartTitle", r.chartTitle},
        {"completedAtMs", r.completedAtMs},
        {"perfect", r.grades.perfect}, {"good", r.grades.good},
        {"bad", r.grades.bad}, {"miss", r.grades.miss},
        {"notesJudged", r.notesJudged},
        {"accuracyPercent", r.accuracyPercent},
        {"practiceRate", r.practiceRate},
        {"variablePracticeRate", r.variablePracticeRate}, {"modFlags", r.modFlags}, {"modSeed", r.modSeed}
    };
    result["hasReplay"] = r.hasReplay;
    if (r.performanceDifficulty) {
        const auto& d=*r.performanceDifficulty;
        result["performanceDifficulty"]={{"difficultyVersion",d.difficultyVersion},
            {"stars",d.stars},{"keyPresses",d.keyPresses}};
    }
    if (r.statistics) {
        const auto& s = *r.statistics;
        result["statistics"] = {{"maxCombo", s.maxCombo},
                                {"timedHits", s.timedHits},
                                {"meanErrorMs", s.meanErrorMs},
                                {"unstableRate", s.unstableRate}};
        if (s.histogram) result["statistics"]["hitErrorHistogram"] = *s.histogram;
    }
    return result;
}

bool Decode(const Json& obj, RunResult& out) {
    try {
        if (!obj.is_object() || obj.at("version") != 3)
            return false;
        RunResult r;
        r.id = obj.at("id").get<std::string>();
        r.playerId = obj.at("playerId").get<std::string>();
        r.songSetId = obj.at("songSetId").get<std::string>();
        r.difficultyId = obj.at("difficultyId").get<std::string>();
        r.gameplayRevision = obj.at("gameplayRevision").get<std::string>();
        r.judgementVersion = obj.at("judgementVersion").get<int>();
        r.songTitle = obj.at("songTitle").get<std::string>();
        r.chartTitle = obj.at("chartTitle").get<std::string>();
        r.completedAtMs = obj.at("completedAtMs").get<std::int64_t>();
        r.grades.perfect = obj.at("perfect").get<int>();
        r.grades.good = obj.at("good").get<int>();
        r.grades.bad = obj.at("bad").get<int>();
        r.grades.miss = obj.at("miss").get<int>();
        r.notesJudged = obj.at("notesJudged").get<int>();
        r.accuracyPercent = obj.at("accuracyPercent").get<double>();
        r.practiceRate = obj.at("practiceRate").get<double>();
        // Historical variable-rate metadata is not a ranked fixed-rate result.
        r.variablePracticeRate = obj.value("variablePracticeRate", false);
        r.hasReplay = obj.value("hasReplay", false);
        if (obj.contains("modFlags")) {
            if (!obj.at("modFlags").is_number_unsigned() && !obj.at("modFlags").is_number_integer()) return false;
            const auto flags = obj.at("modFlags").get<std::int64_t>();
            if (flags < 0 || flags > 511 || !core::ValidModFlags(static_cast<core::ModFlags>(flags))) return false;
            r.modFlags = static_cast<core::ModFlags>(flags);
        }
        if (obj.contains("modSeed")) {
            if (!obj.at("modSeed").is_number_integer()) return false;
            const auto seed=obj.at("modSeed").get<std::int64_t>();
            if (seed<0 || seed>0xffffffffLL) return false;
            r.modSeed=static_cast<std::uint32_t>(seed);
        }
        if (obj.contains("statistics")) {
            const auto& s = obj.at("statistics");
            if (!s.is_object() || !s.at("maxCombo").is_number_integer() ||
                !s.at("timedHits").is_number_integer()) return false;
            r.statistics = core::RunStatistics{
                s.at("maxCombo").get<int>(), s.at("timedHits").get<int>(),
                s.at("meanErrorMs").get<double>(), s.at("unstableRate").get<double>()};
            if (s.contains("hitErrorHistogram")) {
                const auto& bins = s.at("hitErrorHistogram");
                if (!bins.is_array() || bins.size()!=core::kHitErrorBinCount)
                    return false;
                core::HitErrorHistogram histogram{};
                for (std::size_t i=0;i<histogram.size();++i) {
                    if (!bins[i].is_number_integer()) return false;
                    const auto value = bins[i].get<std::int64_t>();
                    if (value<0 || value>2000000) return false;
                    histogram[i]=static_cast<int>(value);
                }
                r.statistics->histogram=histogram;
            }
        }
        if (obj.contains("performanceDifficulty")) {
            const auto& d=obj.at("performanceDifficulty");
            if (!d.is_object() || !d.at("difficultyVersion").is_number_integer() ||
                !d.at("keyPresses").is_number_integer() || !d.at("stars").is_number()) return false;
            const auto version=d.at("difficultyVersion").get<std::int64_t>();
            const auto keys=d.at("keyPresses").get<std::int64_t>();
            if (version<1 || version>1000 || keys<=0 || keys>2000000) return false;
            r.performanceDifficulty=core::PerformanceDifficulty{static_cast<int>(version),
                d.at("stars").get<double>(),static_cast<std::size_t>(keys)};
        }
        if (!ValidRunResult(r)) return false;
        out = std::move(r);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

constexpr std::string_view kPendingMagic="LOCRUN01\n";
constexpr std::size_t kMaxSummaryBytes=16384;
constexpr std::size_t kMaxPendingBytes=kPendingMagic.size()+kMaxSummaryBytes+1+core::kMaxReplayBytes;

bool ReadBounded(const fs::path& path,std::size_t limit,std::string& bytes,std::string& error) {
    std::error_code ec;
    if (fs::symlink_status(path,ec).type()!=fs::file_type::regular || ec) {
        error="Cannot read "+path.filename().u8string()+".";
        return false;
    }
    const auto size=fs::file_size(path,ec);
    if (ec || size>limit) {
        error="Invalid size of "+path.filename().u8string()+".";
        return false;
    }
    std::ifstream in(path,std::ios::binary);
    bytes.resize(static_cast<std::size_t>(size));
    if (!in.read(bytes.data(),static_cast<std::streamsize>(bytes.size())) ||
        in.peek()!=std::char_traits<char>::eof()) {
        error="File changed while reading "+path.filename().u8string()+".";
        return false;
    }
    return true;
}

bool ReplayMatches(const RunResult& result,const core::ReplayTrace& replay) {
    return replay.judgementVersion==result.judgementVersion &&
        !result.variablePracticeRate && replay.modFlags==result.modFlags &&
        replay.modSeed==result.modSeed && !replay.events.empty() &&
        std::abs(replay.ratePercent/100.0-result.practiceRate)<1e-9;
}

bool DecodePending(const std::string& bytes,RunResult& result,std::string_view& replay) {
    if (bytes.compare(0,kPendingMagic.size(),kPendingMagic)!=0) return false;
    const auto end=bytes.find('\n',kPendingMagic.size());
    if (end==std::string::npos || end-kPendingMagic.size()>kMaxSummaryBytes) return false;
    try {
        if (!Decode(Json::parse(bytes.begin()+kPendingMagic.size(),bytes.begin()+end),result))
            return false;
        replay=std::string_view(bytes).substr(end+1);
        if (!result.hasReplay) return replay.empty();
        core::ReplayTrace decoded;
        return replay.size()<=core::kMaxReplayBytes &&
            core::DecodeReplay(replay,decoded) && ReplayMatches(result,decoded);
    } catch (...) { return false; }
}

// The journal owns the exact bytes. AlreadyExists is successful only when
// the existing publication is byte-identical; never overwrite a conflict.
bool PublishExact(const fs::path& path,std::string_view bytes,std::string& error,bool* retryable) {
    // A previous process may already have published this file. Compare
    // directly rather than needing free space for a second staging copy.
    std::error_code ec;
    const auto existingType=fs::symlink_status(path,ec);
    const bool missing=existingType.type()==fs::file_type::not_found &&
        (!ec || ec==std::errc::no_such_file_or_directory);
    if (missing) {
        const auto status=AtomicCreateTextFile(path,bytes,error);
        if (status==AtomicTextWriteStatus::Published) return true;
        if (status==AtomicTextWriteStatus::Failed) {
            if (retryable) *retryable=true;
            return false;
        }
    } else if (ec) {
        error="Cannot inspect publication: "+ec.message();
        if (retryable) *retryable=true;
        return false;
    }
    std::string existing;
    if (ReadBounded(path,bytes.size(),existing,error) && existing==bytes) {
        error.clear();
        return true;
    }
    error="Conflicting publication: "+path.filename().u8string()+". Pending result retained.";
    return false;
}
} // namespace

bool CaptureCompletedRun(const RunResultsStore& store,
                         const CompletedRunContext& completion,
                         RunResult& saved, std::string& error) {
    auto record=BuildCompletedRun(completion,error);
    if (!record || !store.Save(*record,error,completion.replay)) return false;
    saved=std::move(*record);
    return true;
}

AsyncRunWriter::~AsyncRunWriter() {
    try { Finish(); } catch (...) {}
}

bool AsyncRunWriter::Submit(RunSaveJob job,std::string& error) {
    if (pending_.size()>=16) {
        error="Result writer is busy; storage backlog is full.";
        return false;
    }
    try {
        if (!job.record.completedAtMs) job.record.completedAtMs=ClockMs();
        pending_.push_back(std::make_shared<Pending>(Pending{std::move(job)}));
        error.clear();
        return true;
    } catch (const std::exception& e) { error=e.what(); return false; }
}

RunSaveOutcome AsyncRunWriter::Execute(const RunResultsStore& store,RunSaveJob& job) {
    RunSaveOutcome outcome;
    outcome.ticket=job.ticket;
    try {
        auto& record=job.record;
        if (job.chart) {
            try {
                auto difficulty=core::CalculatePerformanceDifficulty(*job.chart,job.offsetSeconds,
                    static_cast<int>(std::lround(record.practiceRate*100)),record.modFlags,record.modSeed);
                if (difficulty && difficulty->keyPresses==static_cast<std::size_t>(record.notesJudged))
                    record.performanceDifficulty=std::move(difficulty);
            } catch (...) {
                // A failed optional PP computation must not lose the attempt.
            }
            // PP is computed at most once, even if the disk must retry.
            job.chart.reset();
        }
        if (!job.staged) {
            if (!store.Stage(record,outcome.error,job.replay?&*job.replay:nullptr,&outcome.retryable))
                return outcome;
            job.staged=true;
            job.replay.reset(); // the durable journal now owns the trace
        }
        if (store.CommitStaged(record,outcome.error,&outcome.retryable))
            outcome.saved=std::move(record);
    } catch (const std::exception& e) { outcome.error=e.what(); }
    catch (...) { outcome.error="Unexpected result writer failure."; }
    return outcome;
}

RunSaveOutcome AsyncRunWriter::AcceptOutcome(RunSaveOutcome outcome) {
    auto& entry=*pending_.front();
    constexpr unsigned maxRetries=3;
    if (!outcome.saved && outcome.retryable && entry.failures<maxRetries) {
        ++entry.failures;
        entry.notBefore=std::chrono::steady_clock::now()+std::chrono::seconds(1);
        outcome.retrying=true;
    } else {
        pending_.pop_front();
    }
    return outcome;
}

void AsyncRunWriter::StartRecovery() {
    if (recovery_.valid()) return;
    try {
        recovery_=std::async(std::launch::async,[store=store_] {
            RunSaveOutcome outcome;
            try { outcome.recovered=store.RecoverPending(outcome.error); }
            catch (const std::exception& e) { outcome.error=e.what(); }
            catch (...) { outcome.error="Unexpected result recovery failure."; }
            return outcome;
        });
    } catch (...) {
        std::cerr<<"RESULT_RECOVERY_UNAVAILABLE\n";
    }
}

std::optional<RunSaveOutcome> AsyncRunWriter::Poll() {
    if (recovery_.valid()) {
        if (recovery_.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return {};
        try {
            auto outcome=recovery_.get();
            if (outcome.recovered || !outcome.error.empty()) return outcome;
        } catch (...) { return RunSaveOutcome{0,{},"Result recovery worker failed."}; }
    }
    if (worker_.valid()) {
        if (worker_.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return {};
        RunSaveOutcome outcome;
        try { outcome=worker_.get(); }
        catch (...) { outcome={pending_.front()->job.ticket,{},"Result worker failed."}; }
        return AcceptOutcome(std::move(outcome));
    }
    if (pending_.empty() || std::chrono::steady_clock::now()<pending_.front()->notBefore) return {};
    try {
        worker_=std::async(std::launch::async,[store=store_,entry=pending_.front()] {
            return Execute(store,entry->job);
        });
    } catch (...) {
        return AcceptOutcome({pending_.front()->job.ticket,{},"Cannot start result writer.",true});
    }
    return {};
}

void AsyncRunWriter::Finish() {
    if (recovery_.valid()) {
        try {
            const auto outcome=recovery_.get();
            if (!outcome.error.empty()) std::cerr<<"RESULT_RECOVERY_FAILED "<<outcome.error<<'\n';
        } catch (...) {}
    }
    const auto report=[](const RunSaveOutcome& outcome) {
        if (!outcome.saved && !outcome.retrying)
            std::cerr<<"RESULT_NOT_SAVED "<<outcome.error<<'\n';
    };
    if (worker_.valid()) {
        RunSaveOutcome outcome;
        try { outcome=worker_.get(); }
        catch (...) { outcome={pending_.front()->job.ticket,{},"Result worker failed."}; }
        report(AcceptOutcome(std::move(outcome)));
    }
    // Shutdown drains accepted attempts, including bounded retries. Do
    // not wait for the UI's retry timer once normal teardown has begun.
    while (!pending_.empty())
        report(AcceptOutcome(Execute(store_,pending_.front()->job)));
}

std::string FormatRunCombo(const RunResult& result) {
    const std::string numerator=result.statistics
        ? std::to_string(result.statistics->maxCombo) : "--";
    return numerator+"/"+std::to_string(result.notesJudged);
}

std::string FormatRunMods(const RunResult& r) {
    return r.variablePracticeRate ? "VAR / " + std::to_string(static_cast<int>(std::lround(r.practiceRate*100))) + "%" :
        core::FormatMods(static_cast<int>(std::lround(r.practiceRate*100)),r.modFlags);
}

std::string FormatRunTimestamp(std::int64_t ms) {
    if (ms <= 0) return "--";
    const std::time_t sec = static_cast<std::time_t>(ms / 1000);
    std::tm utc{};
#ifdef _WIN32
    if (gmtime_s(&utc, &sec) != 0) return "--";
#else
    if (!gmtime_r(&sec, &utc)) return "--";
#endif
    std::ostringstream text;
    text << std::put_time(&utc, "%Y-%m-%d %H:%M") << " UTC";
    return text.str();
}

fs::path RunResultsStore::Directory(const RunKey& key) const {
    return root_ / playerId_ / PathToken(key);
}

fs::path RunResultsStore::PendingDirectory() const {
    return root_/playerId_/".pending-runs";
}

bool RunResultsStore::Save(RunResult& r,std::string& error,
                          const core::ReplayTrace* replay,bool* retryable) const {
    return Stage(r,error,replay,retryable) && CommitStaged(r,error,retryable);
}

bool RunResultsStore::Stage(RunResult& r,std::string& error,
                           const core::ReplayTrace* replay,bool* retryable) const {
    if (retryable) *retryable=false;
    if (!core::ValidDifficultyId(playerId_) || (!r.playerId.empty() && r.playerId!=playerId_)) {
        error="No valid local player or result belongs to another player.";
        return false;
    }
    const auto& grades=r.grades;
    if (r.notesJudged<=0 || r.notesJudged>2000000 ||
        grades.perfect<0 || grades.good<0 || grades.bad<0 || grades.miss<0 ||
        static_cast<std::int64_t>(grades.perfect)+grades.good+grades.bad+grades.miss!=r.notesJudged) {
        error="Invalid completed result counts.";
        return false;
    }
    std::string replayBytes;
    if (replay && ReplayMatches(r,*replay)) {
        try { if (!core::EncodeReplay(*replay,replayBytes)) replayBytes.clear(); }
        catch (...) { replayBytes.clear(); }
    }
    RunResult candidate=r;
    candidate.hasReplay=!replayBytes.empty();
    candidate.playerId=playerId_;
    if (!candidate.completedAtMs) candidate.completedAtMs=ClockMs();
    candidate.accuracyPercent=candidate.grades.AccuracyPercent();
    std::error_code ec;
    const auto pending=PendingDirectory();
    for (unsigned attempt=0;attempt<32;++attempt) {
        try { candidate.id=NewLocalId(); }
        catch (const std::exception& e) { error=e.what(); return false; }
        if (!ValidRunResult(candidate)) { error="Invalid completed result."; return false; }
        fs::create_directories(pending,ec);
        if (ec) {
            error="Result journal could not be created: "+ec.message();
            if (retryable) *retryable=true;
            return false;
        }
        const auto dir=Directory({candidate.songSetId,candidate.difficultyId});
        // Existing committed IDs are never reassigned. The exclusive
        // journal creation also arbitrates simultaneous staging writers.
        const bool summaryExists=fs::exists(dir/(candidate.id+".json"),ec);
        const bool replayExists=!ec && fs::exists(dir/(candidate.id+".locus-replay"),ec);
        if (ec) {
            error="Cannot inspect result destination: "+ec.message();
            if (retryable) *retryable=true;
            return false;
        }
        if (summaryExists || replayExists) continue;
        const auto summary=Encode(candidate).dump();
        if (summary.size()>kMaxSummaryBytes) { error="Result summary too large."; return false; }
        std::string envelope;
        envelope.reserve(kPendingMagic.size()+summary.size()+1+replayBytes.size());
        envelope.append(kPendingMagic);
        envelope.append(summary);
        envelope.push_back('\n');
        envelope.append(replayBytes);
        const auto status=AtomicCreateTextFile(pending/(candidate.id+".locus-run-pending"),envelope,error);
        if (status==AtomicTextWriteStatus::AlreadyExists) continue;
        if (status!=AtomicTextWriteStatus::Published) {
            if (retryable) *retryable=true;
            return false;
        }
        r=std::move(candidate);
        error.clear();
        return true;
    }
    error="Could not allocate a unique result filename.";
    return false;
}

bool RunResultsStore::PublishPending(const RunResult& r,std::string_view replayBytes,
        std::string& error,bool* retryable) const {
    const auto dir=Directory({r.songSetId,r.difficultyId});
    std::error_code ec;
    fs::create_directories(dir,ec);
    if (ec) {
        error="Results directory could not be created: "+ec.message();
        if (retryable) *retryable=true;
        return false;
    }
    const auto summary=Encode(r).dump(2);
    const auto destination=dir/(r.id+".json");
    // Check an existing summary before attaching a sidecar to its ID.
    if (fs::exists(destination,ec)) {
        std::string existing;
        if (!ReadBounded(destination,summary.size(),existing,error) || existing!=summary) {
            error="Conflicting result summary. Pending result retained.";
            return false;
        }
    } else if (ec) {
        error="Cannot inspect result destination: "+ec.message();
        if (retryable) *retryable=true;
        return false;
    }
    if (r.hasReplay && !PublishExact(dir/(r.id+".locus-replay"),replayBytes,error,retryable))
        return false;
    if (!PublishExact(destination,summary,error,retryable)) return false;
    // Summary is the commit marker. A crash or cleanup failure after this
    // point leaves a redundant journal that may be replayed idempotently.
    fs::remove(PendingDirectory()/(r.id+".locus-run-pending"),ec);
    if (ec) std::cerr<<"RESULT_JOURNAL_CLEANUP_FAILED "<<ec.message()<<'\n';
    error.clear();
    return true;
}

bool RunResultsStore::CommitStaged(const RunResult& r,std::string& error,bool* retryable) const {
    if (retryable) *retryable=false;
    if (!core::ValidDifficultyId(playerId_) || r.playerId!=playerId_ || !ValidRunResult(r)) {
        error="Invalid staged attempt.";
        return false;
    }
    const auto path=PendingDirectory()/(r.id+".locus-run-pending");
    std::string bytes;
    if (!ReadBounded(path,kMaxPendingBytes,bytes,error)) {
        // Another process may have recovered and removed the journal.
        const auto summary=Encode(r).dump(2);
        std::string existing;
        if (ReadBounded(Directory({r.songSetId,r.difficultyId})/(r.id+".json"),
                        summary.size(),existing,error) && existing==summary) {
            error.clear();
            return true;
        }
        if (retryable) *retryable=true;
        return false;
    }
    RunResult decoded;
    std::string_view replay;
    if (!DecodePending(bytes,decoded,replay) || Encode(decoded)!=Encode(r)) {
        error="Invalid or mismatched result journal; retained for inspection.";
        return false;
    }
    return PublishPending(decoded,replay,error,retryable);
}

std::size_t RunResultsStore::RecoverPending(std::string& error) const {
    error.clear();
    if (!core::ValidDifficultyId(playerId_)) { error="Local player unavailable."; return 0; }
    const auto dir=PendingDirectory();
    std::error_code ec;
    const auto status=fs::symlink_status(dir,ec);
    if (status.type()==fs::file_type::not_found &&
        (!ec || ec==std::errc::no_such_file_or_directory)) return 0;
    if (ec || status.type()!=fs::file_type::directory) {
        error="Cannot inspect pending results.";
        return 0;
    }
    std::size_t recovered=0,failed=0;
    std::string firstFailure;
    for (fs::directory_iterator it(dir,ec),end; !ec && it!=end;it.increment(ec)) {
        const auto path=it->path();
        if (path.extension()!=".locus-run-pending" ||
            !core::ValidDifficultyId(path.stem().u8string())) continue;
        std::string bytes,failure;
        RunResult r;
        std::string_view replay;
        if (ReadBounded(path,kMaxPendingBytes,bytes,failure) &&
            DecodePending(bytes,r,replay) && r.playerId==playerId_ &&
            r.id==path.stem().u8string() && PublishPending(r,replay,failure,nullptr)) {
            ++recovered;
            continue;
        }
        std::error_code gone;
        if (!fs::exists(path,gone) && !gone) continue; // concurrent recovery
        ++failed;
        if (firstFailure.empty()) firstFailure=failure.empty()?"Invalid result journal.":failure;
    }
    if (ec) error="Cannot enumerate pending results: "+ec.message();
    else if (failed) error=std::to_string(failed)+" pending result(s) retained: "+firstFailure;
    return recovered;
}

bool RunResultsStore::LoadReplay(const RunResult& run, core::ReplayTrace& replay,
                                 std::string& error) const {
    error.clear();
    if (!core::ValidDifficultyId(playerId_) || run.playerId!=playerId_ ||
        !run.hasReplay || !ValidRunResult(run)) {
        error = "No replay for this attempt.";
        return false;
    }
    const fs::path path = Directory({run.songSetId,run.difficultyId}) /
                          (run.id + ".locus-replay");
    std::error_code ec;
    if (fs::symlink_status(path,ec).type() != fs::file_type::regular || ec) {
        error = "Replay is missing or inaccessible.";
        return false;
    }
    const auto size = fs::file_size(path,ec);
    if (ec || size < core::kReplayHeaderBytes || size > core::kMaxReplayBytes) {
        error = "Invalid replay file size.";
        return false;
    }
    try {
        std::ifstream in(path, std::ios::binary);
        std::string bytes(static_cast<std::size_t>(size),'\0');
        core::ReplayTrace decoded;
        if (!in.read(bytes.data(),static_cast<std::streamsize>(bytes.size())) ||
            in.peek() != std::char_traits<char>::eof() ||
            !core::DecodeReplay(bytes,decoded) ||
            decoded.judgementVersion != run.judgementVersion || run.variablePracticeRate || decoded.modFlags != run.modFlags || decoded.modSeed != run.modSeed ||
             std::abs(decoded.ratePercent / 100.0 - run.practiceRate) > 1e-9) {
            error = "Invalid or incompatible replay.";
            return false;
        }
        replay = std::move(decoded);
        return true;
    } catch (const std::exception&) {
        error = "Cannot read replay.";
        return false;
    }
}

bool RunResultsStore::ReadDirectory(const fs::path& dir,const RunKey* key,
                                    std::vector<RunResult>& records,std::string& error,
                                    const std::atomic<bool>* cancelled) const {
    std::error_code ec;
    // One non-following status probe distinguishes missing history from a
    // regular file, a symlink, or an inaccessible directory. Combining
    // exists() + is_directory() can lose the actual error between probes
    // on Windows and follows links before validating their location.
    const fs::file_status state = fs::symlink_status(dir, ec);
    if (state.type() == fs::file_type::not_found &&
        (!ec || ec == std::errc::no_such_file_or_directory))
        return true; // A difficulty with no attempts is ordinary.
    if (ec) {
        error = "Cannot inspect saved results: " + ec.message();
        return false;
    }
    if (state.type() != fs::file_type::directory) {
        error = "Saved results path is not an accessible directory.";
        return false;
    }
    // An unreadable folder or failed traversal is NOT an empty history.
    // Never publish an incomplete result list after an iterator failure.
    fs::directory_iterator current(dir, fs::directory_options::none, ec);
    if (ec) {
        error = "Could not list saved results: " + ec.message();
        return false;
    }
    const fs::directory_iterator end;
    while (current != end) {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) {
            error = "History loading cancelled.";
            return false;
        }
        const fs::directory_entry entry = *current;
        current.increment(ec);
        if (ec) {
            error = "Saved results directory traversal failed: " + ec.message();
            return false;
        }
        if (entry.path().extension() != ".json") continue;
        const auto type=entry.symlink_status(ec).type();
        if (ec) { error="Cannot inspect saved result: "+ec.message(); return false; }
        if (type!=fs::file_type::regular) continue;
        const auto size=entry.file_size(ec);
        if (ec) { error="Cannot inspect saved result size: "+ec.message(); return false; }
        if (size>16384) continue;
        try {
            std::ifstream stream(entry.path(), std::ios::binary);
            if (!stream) { error="Cannot open saved result."; return false; }
            // Parse only the bounded snapshot, not an unbounded stream
            // that may have grown between file_size and the actual open.
            std::string bytes(static_cast<std::size_t>(size),'\0');
            if (!stream.read(bytes.data(),static_cast<std::streamsize>(bytes.size())) ||
                stream.peek()!=std::char_traits<char>::eof()) continue;
            Json json = Json::parse(bytes);
            RunResult record;
            if (!Decode(json, record) ||
                record.playerId != playerId_ ||
                (key && (record.songSetId != key->songSetId ||
                         record.difficultyId != key->difficultyId)) ||
                PathToken({record.songSetId,record.difficultyId}) != dir.filename().string() ||
                entry.path().stem().string() != record.id) continue;
            records.push_back(std::move(record));
        } catch (const std::exception&) {
            // A corrupt or incomplete record never hides independent runs.
        }
    }
    if (cancelled && cancelled->load(std::memory_order_relaxed)) {
        error = "History loading cancelled.";
        return false;
    }
    return true;
}

bool RunResultsStore::LoadPlayerProfile(PlayerProfileSnapshot& snapshot,std::string& error,
                                         const std::atomic<bool>* cancelled) const {
    error.clear();
    if (!core::ValidDifficultyId(playerId_)) { error="Local player unavailable."; return false; }
    if (cancelled && cancelled->load(std::memory_order_relaxed)) {
        error="Profile loading cancelled."; return false;
    }
    const auto owner=root_/playerId_;
    std::error_code ec;
    const auto status=fs::symlink_status(owner,ec);
    if (status.type()==fs::file_type::not_found && (!ec || ec==std::errc::no_such_file_or_directory)) {
        snapshot={}; return true;
    }
    if (ec || status.type()!=fs::file_type::directory) {
        error="Cannot inspect player history."; return false;
    }
    std::vector<RunResult> records;
    for (fs::directory_iterator it(owner,ec),end; !ec && it!=end; it.increment(ec)) {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) {
            error="Profile loading cancelled."; return false;
        }
        const auto name=it->path().filename().u8string();
        if (!core::ValidDifficultyId(name)) continue;
        if (!ReadDirectory(it->path(),nullptr,records,error,cancelled)) return false;
    }
    if (ec) { error="Cannot enumerate player history: "+ec.message(); return false; }
    if (cancelled && cancelled->load(std::memory_order_relaxed)) {
        error="Profile loading cancelled."; return false;
    }
    auto projected=ProjectPlayerProfile(playerId_,records);
    if (cancelled && cancelled->load(std::memory_order_relaxed)) {
        error="Profile loading cancelled."; return false;
    }
    snapshot=std::move(projected);
    return true;
}

bool RunResultsStore::LoadPlayerSummary(PlayerPerformanceSummary& summary,std::string& error,
                                         const std::atomic<bool>* cancelled) const {
    PlayerProfileSnapshot snapshot;
    if (!LoadPlayerProfile(snapshot,error,cancelled)) return false;
    summary=snapshot.summary;
    return true;
}

std::vector<RunResult> RunResultsStore::Load(const RunKey& key,
                                             std::string& error,
                                             const std::atomic<bool>* cancelled) const {
    std::vector<RunResult> records;
    error.clear();
    if (!core::ValidDifficultyId(playerId_)) { error="Local player unavailable."; return records; }
    if (key.Empty()) return records;
    if (!ReadDirectory(Directory(key),&key,records,error,cancelled)) return {};
    SortRunHistory(records);
    if (cancelled && cancelled->load(std::memory_order_relaxed)) {
        error="Result history read cancelled.";
        return {};
    }
    return records;
}

} // namespace locus::app
