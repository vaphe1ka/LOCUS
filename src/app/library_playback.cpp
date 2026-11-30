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
    if (replacement) {
        context.song.SwapWith(*replacement);
        context.loadedAudioPath = audioPath;
    }
    context.activeChart = std::move(prepared.route);
    context.chartTitle = std::move(prepared.title);
    context.playback.Configure(context.activeChart.bpm, prepared.offsetSeconds,
        context.activeChart.tempoMap, context.activeChart.ticksPerBeat);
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
                              bool audioReady) noexcept {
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
    const bool loadAudio = RequiresLibraryAudioLoad(
        selected, context.loadedAudioPath, context.song.Ready());

    // Prepare the decoder independently: failed decoding cannot tear down
    // the previous song or invalidate a preview currently bound to it.
    LocalMusic replacement(context.song.Backend());
    double duration = context.song.DurationSeconds();
    if (loadAudio) {
        replacement.SetVolume(context.song.Volume());
        if (!replacement.LoadFromFile(audioPath)) {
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

bool AsyncLibraryPlay::Matches(const LibraryChart* selected,std::uint64_t revision) const {
    return desired_ && selected && desired_->revision==revision &&
        selected->file==desired_->chart.file &&
        selected->gameplayRevision==desired_->chart.gameplayRevision;
}

void AsyncLibraryPlay::Cancel() noexcept {
    desired_.reset();
    if (cancel_) cancel_->store(true,std::memory_order_relaxed);
}

bool AsyncLibraryPlay::Request(const LibraryChart& selected,std::uint64_t revision,
        const LibraryPlaybackContext& context,std::string& error,bool preservePitch) {
    if (!selected.HasPayload() || selected.audioFile.empty()) {
        error="Selected difficulty has no validated chart data or audio.";
        return false;
    }
    const bool pitch=preservePitch && context.song.Backend().SupportsPitchPreserving();
    if (Matches(&selected,revision) && desired_->pitch==pitch) { error.clear(); return true; }
    Cancel();
    try {
        desired_=RequestData{selected,revision,{}};
        if (!RequiresLibraryAudioLoad(selected,context.loadedAudioPath,context.song.Ready()))
            desired_->audio=context.song.EncodedSource();
        desired_->pitch=pitch;
        desired_->decodePitch=pitch && !(desired_->audio && context.song.PitchPrepared());
        error.clear();
        return true;
    } catch (const std::exception& e) { Cancel(); error=e.what(); return false; }
}

AsyncLibraryPlay::State AsyncLibraryPlay::Poll(const LibraryChart* selected,
        std::uint64_t revision,const LibraryPlaybackContext& context,double now,std::string& error) {
    if (!Matches(selected,revision)) Cancel();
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
            desired_.reset();
            try {
                if (!outcome.error.empty() || !outcome.audio) {
                    error=outcome.error.empty()?"Cannot prepare song audio.":std::move(outcome.error);
                    return State::Failed;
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
                if (!request.chart.CopyPayload(outcome.chart,outcome.error)) return outcome;
                if (stop->load(std::memory_order_relaxed)) return outcome;
                outcome.audio=request.audio?request.audio:
                    ReadEncodedMusic(request.chart.audioFile.wstring(),outcome.error,stop.get());
                if (request.decodePitch && outcome.audio && !stop->load(std::memory_order_relaxed))
                    outcome.pcm=DecodePitchAudio(outcome.audio->bytes,outcome.audio->format.c_str(),outcome.error);
                return outcome;
            });
        } catch (const std::exception& e) { Cancel(); error=e.what(); return State::Failed; }
    }
    return State::Pending;
}

bool ActivateOnlineDifficulty(const online::PreparedRevision& selected,
                              const LibraryPlaybackContext& context,double now,std::string& error) {
    // Never reuse a decoder based only on a path for a remote revision.
    // Audio device calls remain on the device owner thread.
    LocalMusic replacement(context.song.Backend());
    replacement.SetVolume(context.song.Volume());
    const auto path=selected.Audio().wstring();
    if (!replacement.LoadFromFile(path)) {
        error=replacement.Error();
        return false;
    }
    if (!online::ValidatePlaybackDuration(selected,replacement.DurationSeconds(),error)) return false;
    // Check the real decoder range too; a note at the duration boundary
    // must be valid on both the client and the trusted server.
    auto actual=selected.Chart();
    if (!core::PrepareChartForSong(actual,replacement.DurationSeconds(),error)) return false;
    actual.route.firstBeat=selected.Chart().route.firstBeat;
    actual.route.lengthBeats=selected.Chart().route.lengthBeats;
    CommitDifficulty(std::move(actual),path,&replacement,context,now);
    context.session.ClearReplay();
    error.clear();
    return true;
}

} // namespace locus::app
