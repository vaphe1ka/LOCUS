#include "app/editor_session.h"
#include "app/chart_playability.h"
#include "app/editor_waveform.h"
#include <chrono>
#include "core/tempo_map.h"

#include "app/chart_playback.h"
#include "app/chart_editor_layout.h"
#include "app/game_session.h"
#include "app/local_music.h"
#include "core/judgement.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace locus::app {

EditorRenderClock ProjectEditorRenderClock(const core::ChartEditor& editor,
    const EditorUiState& ui,const ChartClockFrame& audio) noexcept {
    EditorRenderClock frame;
    frame.playing=audio.playing;
    frame.paused=audio.paused;
    frame.practiceRate=audio.practiceRate;
    const bool exactFocus=std::isfinite(ui.focusSongSeconds);
    frame.songSeconds=audio.playing ? audio.visualSeconds :
        exactFocus ? ui.focusSongSeconds :
        editor.AudioSecondsAtBeat(editor.SelectedBeat());
    // Changing the focused difficulty projects its local ruler into exact
    // shared song time, without rounding it to a different authored tick.
    const auto& data=editor.Data();
    frame.tick=audio.playing || exactFocus
        ? core::TempoBeatAtSeconds(data.route,data.offsetSeconds,frame.songSeconds)*
          data.route.ticksPerBeat
        : static_cast<double>(editor.SelectedBeat());
    return frame;
}

EditorRenderClock EditorSession::SampleRenderClock(double now) const noexcept {
    return ProjectEditorRenderClock(editor_,ui_,playback_.Snapshot(now));
}

bool PrepareEditorTest(core::LoadedChart source, double audioSeconds,
                       double durationSeconds, EditorTestPlan& plan,
                       std::string& error) {
    core::LoadedChart checked=std::move(source);
    if (!ValidatePlayableRoute(checked.route,error) ||
        !core::PrepareChartForSong(checked, durationSeconds, error))
        return false;
    if (!std::isfinite(audioSeconds) || audioSeconds >= durationSeconds) {
        error = "SELECT A POSITION BEFORE SONG END";
        return false;
    }
    const double exactBeat = core::TempoBeatAtSeconds(
        checked.route, checked.offsetSeconds, audioSeconds) *
        checked.route.ticksPerBeat;
    if (!std::isfinite(exactBeat)) {
        error = "SELECTED POSITION IS INVALID";
        return false;
    }
    const int firstScored = std::clamp(
        static_cast<int>(std::ceil(exactBeat - 1e-6)),
        checked.route.firstBeat, checked.route.lengthBeats);
    plan = {std::move(checked), audioSeconds, exactBeat, firstScored};
    error.clear();
    return true;
}

EditorUiAction EditorSession::ApplyControls(const EditorControls& input,
                                            double now) {
    if (input.seekSongTimeMs) {
        SeekSongTime(*input.seekSongTimeMs);
        return {};
    }
    const int beforeBeat = editor_.SelectedBeat();
    const int beforeTicks = editor_.Data().route.ticksPerBeat;
    EditorControls controls = input;
    // The shared transport may have been configured by another difficulty
    // with a different tick resolution. Project its SONG SECONDS into the
    // currently focused chart's own grid instead of calling playback_.Beat().
    const double songSeconds = playback_.Playing()
        ? playback_.AudioSeconds(now) : ui_.focusSongSeconds;
    controls.timelineViewBeat = std::isfinite(songSeconds)
        ? core::TempoBeatAtSeconds(editor_.Data().route,
            editor_.Data().offsetSeconds, songSeconds) *
            editor_.Data().route.ticksPerBeat
        : static_cast<double>(beforeBeat);
    editor_.SetRejectReversals(true);
    editor_.ClearReversalRejection();
    const EditorUiAction action = ApplyEditorControls(editor_, ui_, controls);
    if (editor_.ReversalRejected()) {
        ui_.feedback="EDIT BLOCKED - 180-DEGREE REVERSALS ARE NOT ALLOWED";
        ui_.feedbackError=true;
    }

    if (editor_.Data().route.ticksPerBeat != beforeTicks) {
        // Snap resolution is a coordinate change, not an authored time edit.
        // Keep the existing preview origin on the same musical beat.
        const double songBeat = static_cast<double>(previewBeat_) / beforeTicks;
        previewBeat_ = std::clamp(
            static_cast<int>(std::llround(
                songBeat * editor_.Data().route.ticksPerBeat)),
            editor_.Data().route.firstBeat,
            editor_.Data().route.lengthBeats - 1);
    }
    if (input.speedPercent >= 1 && input.speedPercent <= 150) {
        ui_.previewRatePercent = input.speedPercent;
        playback_.SetSpeed(input.speedPercent / 100.0, now);
        status_ = "PREVIEW SPEED " + std::to_string(input.speedPercent) + "%";
    }
    const bool selectionChanged = editor_.SelectedBeat() != beforeBeat;
    // Explicit navigation/seek ends the temporary exact-time focus anchor.
    // Otherwise pressing Copy or editing an already-selected note would
    // spuriously jump the stopped viewport to a rounded chart tick.
    if (selectionChanged ||
        (input.mouseClick &&
         (detail::Hit(detail::OverviewBounds(ui_), input.mouse) ||
          detail::Hit(detail::TimelineBounds(ui_), input.mouse))) ||
        (ui_.draggingSongOverview && (input.mouseHeld || input.mouseReleased)))
        ui_.focusSongSeconds = std::numeric_limits<double>::quiet_NaN();
    if (selectionChanged) previewBeat_ = editor_.SelectedBeat();
    if ((action.changedChart || selectionChanged) &&
        (playback_.Playing() || playback_.Finished())) {
        playback_.Stop();
        status_ = "PREVIEW STOPPED - SPACE PLAYS FROM SELECTED BEAT";
    }
    if (action.previewStop) {
        if (playback_.Playing() || playback_.Finished()) {
            playback_.Stop();
            metronome_.Reset();
            // Restore the exact origin of the preview, not a rounded tick.
            SetCursorTime(previewStartSeconds_);
            status_="PREVIEW STOPPED";
        }
    } else if (action.previewRestart) {
        StartPreview(previewBeat_, now);
    } else if (action.previewToggle) {
        if (!playback_.Playing()) StartPreview(editor_.SelectedBeat(), now);
        else if (playback_.Paused()) playback_.Resume(now);
        else playback_.Pause(now);
    }
    return action;
}

void EditorSession::SetCursorTime(double seconds) {
    editor_.SelectBeat(detail::SongOverviewTick(editor_,seconds));
    ui_.focusSongSeconds=seconds;
    ui_.pendingExactPlacementTimeMs.reset();
    ui_.rangeFirst=ui_.rangeLast=-1;
    ui_.draggingTimeline=false;
    ui_.draggingSongOverview=false;
    previewBeat_=editor_.SelectedBeat();
}

bool EditorSession::SeekSongTime(long long ms) {
    const double seconds=static_cast<double>(ms)/1000.0;
    const auto& chart=editor_.Data().route;
    const double earliest=std::min(0.0,editor_.AudioSecondsAtBeat(chart.firstBeat));
    if (!editor_.HasSongDuration() || seconds<earliest ||
        seconds>editor_.SongDurationSeconds()) {
        ui_.feedback="TIME OUTSIDE SONG"; ui_.feedbackError=true;
        return false;
    }
    playback_.Stop();
    metronome_.Reset();
    SetCursorTime(seconds);
    ui_.feedback.clear(); ui_.feedbackError=false;
    status_="PREVIEW POSITION "+std::to_string(ms)+" MS";
    return true;
}

void EditorSession::StartPreview(int beat, double now) {
    metronome_.Reset();
    if (!music_.Ready() || audioPath_.empty()) {
        status_ = "NO SONG - CLICK LOAD SONG / PRESS O";
        return;
    }
    // Preserve negative-time visual preroll for positive song offsets.
    // Space immediately after changing difficulty starts from the precise
    // shared cursor, not its rounded projection onto a different tick grid.
    const double songTime = std::isfinite(ui_.focusSongSeconds) &&
                            beat == editor_.SelectedBeat()
        ? ui_.focusSongSeconds : editor_.AudioSecondsAtBeat(beat);
    if (!std::isfinite(songTime) ||
        songTime >= music_.DurationSeconds()) {
        status_ = "PREVIEW FAILED: SELECTED BEAT / OFFSET IS AFTER SONG END";
        return;
    }
    playback_.Configure(editor_.Data().route.bpm,
                        editor_.Data().offsetSeconds,
                        editor_.Data().route.tempoMap,
                        editor_.Data().route.ticksPerBeat);
    playback_.SetSpeed(ui_.previewRatePercent / 100.0, now);
    if (!playback_.StartAtAudioSeconds(songTime, now)) {
        status_ = "PREVIEW FAILED: COULD NOT START AUDIO";
        return;
    }
    previewStartSeconds_=songTime;
    ui_.focusSongSeconds = std::numeric_limits<double>::quiet_NaN();
    previewBeat_ = beat;
    status_ = "PREVIEW FROM BEAT " + std::to_string(beat) +
              " / SONG " + std::to_string(songTime) +
              "S - SPACE PAUSE / R RESTART";
}

bool EditorSession::TestMatches(std::uint64_t workspaceRevision) const noexcept {
    if (!testRequest_ || playback_.Playing()) return false;
    const auto& request=*testRequest_;
    const double focus=ui_.focusSongSeconds;
    return request.sourceRevision==music_.SourceRevision() &&
        request.routeRevision==editor_.RouteRevision() &&
        request.workspaceRevision==workspaceRevision &&
        request.selectedBeat==editor_.SelectedBeat() &&
        request.rate==ui_.previewRatePercent && request.audioPath==audioPath_ &&
        (request.focus==focus || (std::isnan(request.focus) && std::isnan(focus)));
}

void EditorSession::CancelTest() noexcept {
    testRequest_.reset();
    if (testCancel_) testCancel_->store(true,std::memory_order_relaxed);
}

bool EditorSession::RequestTest(double now,std::uint64_t workspaceRevision,std::string& error) {
    if (testJob_.valid()) {
        if (TestMatches(workspaceRevision)) { error.clear(); return true; }
        CancelTest();
        error="Previous TEST preparation is draining; retry.";
        status_="TEST FAILED: "+error;
        return false;
    }
    const double position=playback_.Playing()?playback_.AudioSeconds(now):
        std::isfinite(ui_.focusSongSeconds)?ui_.focusSongSeconds:
        editor_.AudioSecondsAtBeat(editor_.SelectedBeat());
    if (audioPath_.empty() || !music_.Ready()) {
        status_="TEST NEEDS AUDIO - CLICK LOAD SONG";
        error="TEST needs audio.";
        return false;
    }
    playback_.Stop();
    try {
        auto chart=editor_.Data();
        auto source=music_.EncodedSource();
        const double duration=music_.DurationSeconds();
        const int rate=ui_.previewRatePercent;
        const bool preparePitch=rate!=100 && music_.Backend().SupportsPitchPreserving() &&
            !music_.PitchPrepared();
        testRequest_=TestRequest{music_.SourceRevision(),editor_.RouteRevision(),workspaceRevision,
            editor_.SelectedBeat(),rate,ui_.focusSongSeconds,audioPath_};
        auto stop=std::make_shared<std::atomic_bool>(false);
        testCancel_=stop;
        testJob_=std::async(std::launch::async,
            [chart=std::move(chart),source=std::move(source),duration,position,preparePitch,stop]() mutable {
                TestOutcome outcome;
                if (stop->load(std::memory_order_relaxed)) return outcome;
                if (!PrepareEditorTest(std::move(chart),position,duration,outcome.plan,outcome.error))
                    return outcome;
                if (stop->load(std::memory_order_relaxed)) return outcome;
                if (preparePitch) {
                    outcome.pitch=PreparePitchAudio(std::move(source),outcome.error);
                    if (!outcome.pitch) return outcome;
                }
                outcome.valid=!stop->load(std::memory_order_relaxed);
                return outcome;
            });
        status_="PREPARING TEST...";
        error.clear();
        return true;
    } catch (const std::exception& e) {
        CancelTest();
        error=e.what();
        status_="TEST FAILED: "+error;
        return false;
    }
}

bool EditorSession::PollTest(bool allow,EditorTestTarget target,double now,
                            std::uint64_t workspaceRevision,std::string& error) {
    if (!testJob_.valid()) return false;
    if (!allow || !TestMatches(workspaceRevision)) {
        CancelTest();
        if (status_=="PREPARING TEST...") status_="TEST CANCELLED";
    }
    if (testJob_.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return false;
    const auto request=std::move(testRequest_);
    testRequest_.reset();
    TestOutcome outcome;
    try { outcome=testJob_.get(); }
    catch (const std::exception& e) { outcome.error=e.what(); }
    catch (...) { outcome.error="TEST preparation failed."; }
    testCancel_.reset();
    if (!request) return false;
    if (!outcome.valid) {
        error=outcome.error.empty()?"TEST preparation failed.":std::move(outcome.error);
        status_="TEST FAILED: "+error;
        return false;
    }
    try {
        if (outcome.pitch && !music_.AdoptPreparedPitch(std::move(outcome.pitch),error)) {
            status_="TEST FAILED: "+error;
            return false;
        }
        auto& plan=outcome.plan;
        // Configure the prepared transport before publishing the borrowed
        // chart object; a cancelled or invalid plan never reaches the judge.
        playback_.Configure(plan.chart.route.bpm,plan.chart.offsetSeconds,
                            plan.chart.route.tempoMap,plan.chart.route.ticksPerBeat);
        target.activeChart=std::move(plan.chart.route);
        target.title=std::move(plan.chart.title);
        target.judge.SetOffsetSeconds(plan.chart.offsetSeconds);
        playback_.SetSpeed(request->rate/100.0,now);
        target.gameSession.SetTestOrigin({plan.audioSeconds,plan.firstScoredBeat});
        target.customChart=true;
        status_="TEST FROM BEAT "+std::to_string(plan.exactBeat)+" - R RETRIES FROM HERE";
        error.clear();
        return true;
    } catch (const std::exception& e) {
        error=e.what();
        status_="TEST FAILED: "+error;
        return false;
    }
}

void EditorSession::StopPreviewForTempoChange() {
    metronome_.Reset();
    if (!playback_.Playing() && !playback_.Finished()) return;
    playback_.Stop();
    ui_.focusSongSeconds = std::numeric_limits<double>::quiet_NaN();
    previewBeat_ = editor_.SelectedBeat();
    status_ = "PREVIEW STOPPED - TEMPO MAP CHANGED";
}

core::MetronomeClick EditorSession::UpdateMetronome(double now) noexcept {
    if (!ui_.metronomeEnabled || !playback_.Playing() || playback_.Finished()) {
        metronome_.Reset(); return core::MetronomeClick::None;
    }
    if (playback_.Paused()) return core::MetronomeClick::None;
    const auto& data=editor_.Data();
    return metronome_.Update(data.route,data.offsetSeconds,
                             playback_.AudioSeconds(now),playback_.Speed());
}

EditorSession::~EditorSession() {
    CancelTest();
    if (testJob_.valid()) try { (void)testJob_.get(); } catch (...) {}
    if (waveformCancel_) waveformCancel_->store(true,std::memory_order_relaxed);
    if (waveformJob_.valid()) try { (void)waveformJob_.get(); } catch (...) {}
}

void EditorSession::UpdateWaveform() {
    const auto revision=music_.SourceRevision();
    if (waveformRevision_!=revision) waveform_.reset();
    if (waveformCancel_ && jobRevision_!=revision)
        waveformCancel_->store(true,std::memory_order_relaxed);
    if (waveformJob_.valid() &&
        waveformJob_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        try {
            auto result=waveformJob_.get();
            if (jobRevision_==revision) waveform_=std::move(result);
        } catch (...) {
            // Waveform is optional: playback and chart editing remain usable.
        }
        waveformCancel_.reset();
    }
    if (waveformRevision_!=revision && !waveformJob_.valid()) {
        waveformRevision_=revision;
        auto source=music_.EncodedSource();
        if (music_.Ready() && source && !source->bytes.empty() && !audioPath_.empty()) {
            jobRevision_=revision;
            try {
                auto cancelled=std::make_shared<std::atomic<bool>>(false);
                waveformJob_=std::async(std::launch::async,
                    [source=std::move(source),cancelled] {
                        return DecodeEditorWaveform(source->bytes,source->format,cancelled.get());
                    });
                waveformCancel_=std::move(cancelled);
            } catch (...) {}
        }
    }
    ui_.waveform=waveform_;
}

void EditorSession::UpdatePreview(double now) {
    if (!playback_.Playing()) return;
    playback_.Update(now);
    if (playback_.Finished()) {
        ui_.focusSongSeconds = std::numeric_limits<double>::quiet_NaN();
        status_ = "PREVIEW FINISHED - SELECT BEAT OR R TO RESTART";
    } else if (!playback_.Paused()) {
        ui_.focusSongSeconds = std::numeric_limits<double>::quiet_NaN();
        const double beatNow = core::TempoBeatAtSeconds(
            editor_.Data().route, editor_.Data().offsetSeconds,
            playback_.AudioSeconds(now)) * editor_.Data().route.ticksPerBeat;
        const int lastBeat = editor_.Data().route.lengthBeats - 1;
        if (beatNow >= editor_.Data().route.lengthBeats) {
            playback_.Stop();
            editor_.SelectBeat(lastBeat);
            status_ = "PREVIEW REACHED CHART END - SELECT ANOTHER BEAT";
        } else {
            const int beat = std::clamp(
                static_cast<int>(std::floor(beatNow)),
                editor_.Data().route.firstBeat, lastBeat);
            editor_.SelectBeat(beat);
        }
    }
}

} // namespace locus::app
