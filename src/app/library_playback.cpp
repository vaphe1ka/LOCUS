#include "app/library_playback.h"
#include "app/online_revision.h"

#include "app/chart_playback.h"
#include "app/game_session.h"
#include "app/local_music.h"
#include "app/pitch_preserving_stream.h"
#include "app/run_results.h"
#include "core/chart_revision.h"
#include "core/chart_json.h"
#include "core/judgement.h"

#include <utility>
#include <chrono>
#include <exception>

namespace locus::app {
namespace {
void CommitDifficulty(core::LoadedChart prepared,const std::wstring& audioPath,
                      LocalMusic* replacement,const LibraryPlaybackContext& context,double now) {
    // Prepare all allocating metadata before transferring decoder ownership.
    std::wstring path=audioPath;
    context.playback.Configure(prepared.route.bpm,prepared.offsetSeconds,
        prepared.route.tempoMap,prepared.route.ticksPerBeat);
    // Stop the previous decoder, never the freshly adopted one.
    context.song.Stop();
    if (replacement) context.song.SwapWith(*replacement);
    context.loadedAudioPath=std::move(path);
    context.activeChart = std::move(prepared.route);
    context.chartTitle = std::move(prepared.title);
    context.playback.SetSpeed(1.0, now);
    context.session.ClearTestOrigin();
    context.judge.SetOffsetSeconds(prepared.offsetSeconds);
    context.customChart = true;
}
}

bool PrepareLibraryDifficulty(const LibraryChart& selected, double audioDuration,
                              core::LoadedChart& prepared, std::string& error) {
    if (selected.audioFile.empty()) {
        error = "Selected difficulty has no audio.";
        return false;
    }
    core::LoadedChart candidate;
    if (!selected.CopyPayload(candidate,error)) return false;
    if (!core::PrepareChartForSong(candidate, audioDuration, error))
        return false;
    prepared = std::move(candidate);
    error.clear();
    return true;
}

bool RequiresLibraryAudioLoad(const LibraryChart& selected,
                              const std::wstring& loadedAudioPath,
                              bool audioReady) {
    return !audioReady || loadedAudioPath != selected.audioFile.wstring();
}

bool ActivateLibraryDifficulty(const LibraryChart& selected,
                               const LibraryPlaybackContext& context,
                               double now, std::string& error,
                               const ReplayLaunchValidation* replay) {
    if (selected.audioFile.empty() || !selected.HasPayload()) {
        error = "Selected difficulty has no validated chart data or audio.";
        return false;
    }
    const std::wstring audioPath = selected.audioFile.wstring();
    const auto prior=RequiresLibraryAudioLoad(
        selected,context.loadedAudioPath,context.song.Ready())
        ? nullptr : context.song.EncodedSource();
    auto source=ReadEncodedMusic(audioPath,error,nullptr,prior);
    if (!source) return false;
    const bool loadAudio=source!=prior;

    // Prepare the decoder independently: failed decoding cannot tear down
    // the previous song or invalidate a preview currently bound to it.
    LocalMusic replacement(context.song.Backend());
    double duration = context.song.DurationSeconds();
    if (loadAudio) {
        replacement.SetVolume(context.song.Volume());
        if (!replacement.LoadPrepared(audioPath,std::move(source))) {
            error = replacement.Error();
            return false;
        }
        duration = replacement.DurationSeconds();
    }

    core::LoadedChart prepared;
    if (!PrepareLibraryDifficulty(selected, duration, prepared, error))
        return false;

    if (replay &&
        (replay->result.songSetId != selected.songSetId ||
         replay->result.difficultyId != prepared.difficultyId ||
         !VerifyRunReplay(replay->result,replay->trace,prepared.route,
                          core::ChartGameplayRevision(prepared),prepared.offsetSeconds))) {
        error = "Replay does not reproduce this difficulty revision.";
        return false;
    }

    // No visible state is changed until both audio and chart are valid.
    // Keep the Chart object's ADDRESS stable for TurnJudge and GameSession.
    CommitDifficulty(std::move(prepared),audioPath,loadAudio?&replacement:nullptr,context,now);
    error.clear();
    return true;
}

bool AsyncLibraryPlay::Matches(const LibraryChart* selected,std::uint64_t revision,
        std::uint64_t diskEpoch,const RunResult* visibleReplay) const {
    if (!desired_ || desired_->revision!=revision || desired_->diskEpoch!=diskEpoch)
        return false;
    if (desired_->replay) {
        const auto& expected=desired_->replay->result;
        if (!visibleReplay || expected.id!=visibleReplay->id ||
            expected.playerId!=visibleReplay->playerId ||
            expected.songSetId!=visibleReplay->songSetId ||
            expected.difficultyId!=visibleReplay->difficultyId ||
            expected.gameplayRevision!=visibleReplay->gameplayRevision) return false;
        if (desired_->replay->demo) return !selected;
    } else if (visibleReplay) return false;
    return selected && selected->file==desired_->chart.file &&
        selected->gameplayRevision==desired_->chart.gameplayRevision;
}

void AsyncLibraryPlay::Cancel() noexcept {
    desired_.reset();
    if (cancel_) cancel_->store(true,std::memory_order_relaxed);
}

bool AsyncLibraryPlay::Request(const LibraryChart& selected,std::uint64_t revision,
        const LibraryPlaybackContext& context,std::string& error,bool preservePitch,std::uint64_t diskEpoch) {
    if (!selected.HasPayload() || selected.audioFile.empty()) {
        error="Selected difficulty has no validated chart data or audio.";
        return false;
    }
    const bool pitch=preservePitch && context.song.Backend().SupportsPitchPreserving();
    if (Matches(&selected,revision,diskEpoch) && desired_->pitch==pitch) { error.clear(); return true; }
    Cancel();
    try {
        desired_=RequestData{selected,revision,diskEpoch,{}};
        if (!RequiresLibraryAudioLoad(selected,context.loadedAudioPath,context.song.Ready()))
            desired_->audio=context.song.EncodedSource();
        desired_->pitch=pitch;
        desired_->decodePitch=pitch && !(desired_->audio && context.song.PitchPrepared());
        error.clear();
        return true;
    } catch (const std::exception& e) { Cancel(); error=e.what(); return false; }
}

bool AsyncLibraryPlay::RequestReplay(const LibraryChart* selected,const core::Chart& demo,
        const RunResultsStore& store,const RunResult& result,std::uint64_t revision,
        const LibraryPlaybackContext& context,std::string& error,bool preservePitch,std::uint64_t diskEpoch) {
    const bool builtIn=result.songSetId=="builtin-demo" &&
        result.difficultyId=="00000000000000000000000000000001";
    if (!result.hasReplay || !ValidRunResult(result) ||
        result.judgementVersion!=core::kJudgementRulesVersion) {
        Cancel();
        error="No compatible saved replay.";
        return false;
    }
    if (!builtIn && (!selected || selected->songSetId!=result.songSetId ||
        selected->metadata.difficultyId!=result.difficultyId ||
        selected->gameplayRevision!=result.gameplayRevision)) {
        Cancel();
        error="The recorded chart revision is not installed.";
        return false;
    }
    const bool pitch=!builtIn && preservePitch && context.song.Backend().SupportsPitchPreserving();
    if (Matches(selected,revision,diskEpoch,&result) && desired_->pitch==pitch) {
        error.clear();
        return true;
    }
    Cancel();
    try {
        if (builtIn) {
            desired_.emplace();
            desired_->revision=revision;
            desired_->diskEpoch=diskEpoch;
        } else if (!Request(*selected,revision,context,error,preservePitch,diskEpoch)) return false;
        desired_->replay=std::make_shared<const ReplayRequest>(ReplayRequest{
            store,result,builtIn?std::optional<core::Chart>(demo):std::nullopt});
        error.clear();
        return true;
    } catch (const std::exception& e) { Cancel(); error=e.what(); return false; }
}

AsyncLibraryPlay::State AsyncLibraryPlay::Poll(const LibraryChart* selected,
        std::uint64_t revision,const LibraryPlaybackContext& context,double now,std::string& error,
        std::uint64_t diskEpoch,const RunResult* visibleReplay) {
    if (!Matches(selected,revision,diskEpoch,visibleReplay)) Cancel();
    if (worker_.valid() && worker_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        const bool current=desired_ && cancel_ && !cancel_->load(std::memory_order_relaxed);
        Outcome outcome;
        try { outcome=worker_.get(); }
        catch (const std::exception& e) { outcome.error=e.what(); }
        catch (...) { outcome.error="Chart preparation failed."; }
        cancel_.reset();
        if (current) {
            const auto path=desired_->chart.audioFile.wstring();
            const bool pitch=desired_->pitch;
            const bool isReplay=static_cast<bool>(desired_->replay);
            const bool builtIn=isReplay && desired_->replay->demo.has_value();
            desired_.reset();
            try {
                if (!outcome.error.empty() || (isReplay && !outcome.replay) ||
                    (!builtIn && !outcome.audio)) {
                    error=outcome.error.empty()?"Cannot prepare song audio.":std::move(outcome.error);
                    return State::Failed;
                }
                if (builtIn) {
                    context.activeChart=std::move(outcome.chart.route);
                    context.chartTitle="BUILT-IN DEMO";
                    context.judge.SetOffsetSeconds(0.0);
                    context.customChart=false;
                    context.session.SetReplay(std::move(*outcome.replay));
                    error.clear();
                    return State::Activated;
                }
                const bool reuse=context.song.Ready() && context.loadedAudioPath==path &&
                    context.song.EncodedSource()==outcome.audio;
                LocalMusic replacement(context.song.Backend());
                if (!reuse) {
                    replacement.SetVolume(context.song.Volume());
                    if (!replacement.LoadPrepared(path,std::move(outcome.audio))) {
                        error=replacement.Error();
                        return State::Failed;
                    }
                }
                const double duration=reuse?context.song.DurationSeconds():replacement.DurationSeconds();
                if (!core::PrepareChartForSong(outcome.chart,duration,error)) return State::Failed;
                auto& target=reuse?context.song:replacement;
                if (pitch && !target.AdoptPreparedPitch(std::move(outcome.pcm),error)) return State::Failed;
                CommitDifficulty(std::move(outcome.chart),path,reuse?nullptr:&replacement,context,now);
                if (isReplay) context.session.SetReplay(std::move(*outcome.replay));
                error.clear();
                return State::Activated;
            } catch (const std::exception& e) { error=e.what(); return State::Failed; }
        }
    }
    if (!desired_) return State::Idle;
    if (!worker_.valid()) {
        try {
            auto stop=std::make_shared<std::atomic<bool>>(false);
            cancel_=stop;
            worker_=std::async(std::launch::async,[request=*desired_,stop] {
                Outcome outcome;
                if (stop->load(std::memory_order_relaxed)) return outcome;
                const bool builtIn=request.replay && request.replay->demo.has_value();
                if (builtIn) outcome.chart.route=*request.replay->demo;
                else if (!request.chart.CopyPayload(outcome.chart,outcome.error)) return outcome;
                if (stop->load(std::memory_order_relaxed)) return outcome;
                if (request.replay) {
                    core::ReplayTrace trace;
                    const auto& replay=*request.replay;
                    if (!replay.store.LoadReplay(replay.result,trace,outcome.error)) return outcome;
                    if (stop->load(std::memory_order_relaxed)) return outcome;
                    if (!VerifyRunReplay(replay.result,trace,outcome.chart.route,
                        core::ChartGameplayRevision(outcome.chart),outcome.chart.offsetSeconds)) {
                        outcome.error="Replay does not reproduce this difficulty revision.";
                        return outcome;
                    }
                    outcome.replay=std::move(trace);
                }
                if (builtIn || stop->load(std::memory_order_relaxed)) return outcome;
                outcome.audio=ReadEncodedMusic(request.chart.audioFile.wstring(),
                    outcome.error,stop.get(),request.audio);
                // A changed file also invalidates previously decoded PCM.
                if (request.pitch && (request.decodePitch || outcome.audio!=request.audio) &&
                    outcome.audio && !stop->load(std::memory_order_relaxed))
                    outcome.pcm=DecodePitchAudio(outcome.audio->bytes,outcome.audio->format.c_str(),outcome.error);
                return outcome;
            });
        } catch (const std::exception& e) { Cancel(); error=e.what(); return State::Failed; }
    }
    return State::Pending;
}

std::optional<PreparedOnlineDifficulty> PrepareOnlineDifficulty(
        const online::PreparedRevision& selected,bool preservePitch,std::string& error,
        const std::atomic_bool* cancelled) {
    PreparedOnlineDifficulty prepared;
    prepared.path=selected.Audio().wstring();
    prepared.revisionId=selected.Identity().revisionId;
    prepared.preservePitch=preservePitch;
    prepared.audio=ReadEncodedMusic(prepared.path,error,cancelled);
    if (!prepared.audio) return {};
    if (preservePitch) {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) return {};
        prepared.pcm=DecodePitchAudio(prepared.audio->bytes,prepared.audio->format.c_str(),error);
        if (!prepared.pcm) return {};
    }
    if (cancelled && cancelled->load(std::memory_order_relaxed)) return {};
    prepared.chart=selected.Chart();
    error.clear();
    return prepared;
}

bool ActivatePreparedOnlineDifficulty(const online::PreparedRevision& selected,
        PreparedOnlineDifficulty prepared,const LibraryPlaybackContext& context,
        double now,std::string& error) {
    if (!prepared.audio || prepared.path!=selected.Audio().wstring() ||
        prepared.revisionId!=selected.Identity().revisionId) {
        error="Prepared audio belongs to another online revision.";
        return false;
    }
    LocalMusic replacement(context.song.Backend());
    replacement.SetVolume(context.song.Volume());
    if (!replacement.LoadPrepared(prepared.path,std::move(prepared.audio))) {
        error=replacement.Error();
        return false;
    }
    if (!online::ValidatePlaybackDuration(selected,replacement.DurationSeconds(),error)) return false;
    if (!core::PrepareChartForSong(prepared.chart,replacement.DurationSeconds(),error)) return false;
    prepared.chart.route.firstBeat=selected.Chart().route.firstBeat;
    prepared.chart.route.lengthBeats=selected.Chart().route.lengthBeats;
    if (prepared.preservePitch && !replacement.AdoptPreparedPitch(std::move(prepared.pcm),error))
        return false;
    CommitDifficulty(std::move(prepared.chart),prepared.path,&replacement,context,now);
    context.session.ClearReplay();
    error.clear();
    return true;
}

bool ActivateOnlineDifficulty(const online::PreparedRevision& selected,
                              const LibraryPlaybackContext& context,double now,std::string& error) {
    auto prepared=PrepareOnlineDifficulty(selected,false,error);
    return prepared && ActivatePreparedOnlineDifficulty(selected,std::move(*prepared),context,now,error);
}

} // namespace locus::app
