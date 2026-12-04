#pragma once

#include "app/song_library.h"
#include "app/run_results.h"
#include "app/prepared_pitch_audio.h"
#include "app/online_revision.h"
#include "core/play_mods.h"

#include <string>
#include <future>
#include <memory>
#include <optional>

namespace locus::app::online { class PreparedRevision; }
namespace locus::core { class TurnJudge; struct ReplayTrace; }
namespace locus::app {
class LocalMusic;
struct EncodedMusicSource;
struct PreparedPitchAudio;
class ChartPlayback;
class GameSession;
struct RunResult;

// Non-owning lifetime contract: activeChart is the same object referenced by
// the judge and GameSession. Only its CONTENTS are replaced after validation.
struct LibraryPlaybackContext {
    LocalMusic& song;
    std::wstring& loadedAudioPath;
    core::Chart& activeChart;
    std::string& chartTitle;
    ChartPlayback& playback;
    core::TurnJudge& judge;
    GameSession& session;
    bool& customChart;
};

// Does not mutate the output or source chart on validation failure. This pure
// preparation path also lets headless tests cover invalid song metadata.
bool PrepareLibraryDifficulty(const LibraryChart& selected, double audioDuration,
                              core::LoadedChart& prepared, std::string& error);

// A matching path is reusable only if the audio decoder is actually ready.
// Paths must identify this difficulty's revision, not the logical song folder.
bool RequiresLibraryAudioLoad(const LibraryChart& selected,
                              const std::wstring& loadedAudioPath,
                              bool audioReady);

struct ReplayLaunchValidation {
    const RunResult& result;
    const core::ReplayTrace& trace;
};

// Decode (if required), validate a copy and only THEN replace the current
// chart/audio/session metadata. Failure must preserve every active reference.
bool ActivateLibraryDifficulty(const LibraryChart& selected,
                               const LibraryPlaybackContext& context,
                               double now, std::string& error,
                               const ReplayLaunchValidation* replay = nullptr);

// Local play preparation owns only a compact index record, one chart and
// immutable encoded bytes. Never borrows the live catalog on a worker.
class AsyncLibraryPlay {
public:
    enum class State { Idle, Pending, Activated, Failed };
    ~AsyncLibraryPlay() { Cancel(); }
    bool Request(const LibraryChart& selected,std::uint64_t revision,
                 const LibraryPlaybackContext& context,std::string& error,
                 bool preservePitch=false,std::uint64_t diskEpoch=0,
                 core::ModFlags flags=0,std::uint32_t seed=0);
    // A replay request freezes the result identity and local audio preference.
    // The demo has no installed chart and is represented by a null selection.
    bool RequestReplay(const LibraryChart* selected,const core::Chart& demo,
                       const RunResultsStore& store,const RunResult& result,
                       std::uint64_t revision,const LibraryPlaybackContext& context,
                       std::string& error,bool preservePitch=false,std::uint64_t diskEpoch=0);
    State Poll(const LibraryChart* selected,std::uint64_t revision,
               const LibraryPlaybackContext& context,double now,std::string& error,
               std::uint64_t diskEpoch=0,const RunResult* visibleReplay=nullptr,
               core::ModFlags flags=0,std::uint32_t seed=0);
    void Cancel() noexcept;
    std::filesystem::path OfflineBackground() const;
private:
    struct ReplayRequest {
        RunResultsStore store;
        RunResult result;
        std::optional<core::Chart> demo;
    };
    struct RequestData {
        LibraryChart chart;
        std::uint64_t revision=0,diskEpoch=0;
        std::shared_ptr<const EncodedMusicSource> audio;
        bool pitch=false, decodePitch=false;
        std::shared_ptr<const ReplayRequest> replay;
        core::ModFlags modFlags=0;
        std::uint32_t modSeed=0;
    };
    struct Outcome {
        core::LoadedChart chart;
        std::shared_ptr<const EncodedMusicSource> audio;
        std::unique_ptr<PreparedPitchAudio> pcm;
        std::optional<core::ReplayTrace> replay;
        std::shared_ptr<online::PreparedOfflineChart> offline;
        std::string error;
    };
    std::optional<RequestData> desired_;
    std::shared_ptr<std::atomic<bool>> cancel_;
    std::future<Outcome> worker_;
    // One active extraction and a bounded retirement lane. File removal
    // never runs in Poll on the frame thread, including stale outcomes.
    std::shared_ptr<online::PreparedOfflineChart> activeOffline_,retiredOffline_;
    std::future<void> cleanup_;
    void ServiceOfflineCleanup();
    bool Matches(const LibraryChart* selected,std::uint64_t revision,std::uint64_t diskEpoch,
                 const RunResult* visibleReplay=nullptr) const;
};

// Use only with an owned prepared revision lease. Caller retains the lease
// until all consumers release it and separately authorizes server attempts.
// No local-library identity is synthesized. Decode/validation failure leaves
// the active chart/audio unchanged; the authoritative server duration fixes
// the route bounds, not a desktop decoder's estimate.
struct PreparedOnlineDifficulty {
    core::LoadedChart chart;
    std::wstring path;
    std::string revisionId;
    std::shared_ptr<const EncodedMusicSource> audio;
    std::unique_ptr<PreparedPitchAudio> pcm;
    bool preservePitch=false;
};
std::optional<PreparedOnlineDifficulty> PrepareOnlineDifficulty(
    const online::PreparedRevision& selected,bool preservePitch,std::string& error,
    const std::atomic_bool* cancelled=nullptr,core::ModFlags flags=0,std::uint32_t seed=0);
bool ActivatePreparedOnlineDifficulty(const online::PreparedRevision& selected,
    PreparedOnlineDifficulty prepared,const LibraryPlaybackContext& context,
    double now,std::string& error);
bool ActivateOnlineDifficulty(const online::PreparedRevision& selected,
                              const LibraryPlaybackContext& context,
                              double now,std::string& error);

} // namespace locus::app
