#include "app/chart_playback.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace locus::app {

void ChartPlayback::Configure(
    double bpm, double offsetSeconds,
    const std::vector<core::TempoMarker>& map, int ticksPerBeat) {
    std::optional<core::TempoProjection> prepared;
    if (!map.empty()) prepared.emplace(bpm,offsetSeconds,ticksPerBeat,map);
    Stop();
    bpm_ = bpm * ticksPerBeat;
    offsetSeconds_ = offsetSeconds;
    tempoProjection_ = std::move(prepared);
    ticksPerBeat_ = ticksPerBeat;
}

void ChartPlayback::SetSpeed(double fraction,double monotonicSeconds,MusicRateMode mode) {
    if (!std::isfinite(fraction) || fraction < 0.01 || fraction > 1.5) return;
    speed_ = fraction;
    rateMode_=mode;
    clock_.SetRate(fraction, monotonicSeconds);
    audio_.SetSpeed(fraction,monotonicSeconds,mode);
}

void ChartPlayback::Start(double monotonicSeconds) {
    // Preserve normal scored gameplay behavior at song zero / silent preroll.
    StartAtAudioSeconds(std::min(0.0, offsetSeconds_), monotonicSeconds);
}

bool ChartPlayback::StartAtAudioSeconds(double audioSeconds, double monotonicSeconds) {
    if (!audio_.Ready() || !std::isfinite(audioSeconds) ||
        audioSeconds >= audio_.DurationSeconds()) return false;
    Stop();
    visualCursor_.Reset();
    audio_.SetSpeed(speed_,monotonicSeconds,rateMode_);
    startAudioSeconds_ = audioSeconds;
    clock_.Start(monotonicSeconds);
    playing_ = true;
    if (audioSeconds >= 0.0) {
        audio_.StartAt(monotonicSeconds, audioSeconds);
        audioStarted_ = true;
    }
    return true;
}

void ChartPlayback::Pause(double monotonicSeconds) {
    if (!playing_ || paused_) return;
    if (audioStarted_) audio_.Pause(monotonicSeconds);
    clock_.Pause(monotonicSeconds);
    paused_ = true;
}

void ChartPlayback::Resume(double monotonicSeconds) {
    if (!audio_.Ready() || !playing_ || !paused_) return;
    if (audioStarted_) audio_.Resume(monotonicSeconds);
    clock_.Resume(monotonicSeconds);
    paused_ = false;
}

void ChartPlayback::Stop() {
    visualCursor_.Reset();
    if (audioStarted_) audio_.Stop();
    clock_.Stop();
    audioStarted_ = false;
    playing_ = false;
    paused_ = false;
    finished_ = false;
    startAudioSeconds_ = 0.0;
}

double ChartPlayback::AudioSeconds(double monotonicSeconds) const noexcept {
    if (finished_) return audio_.DurationSeconds();
    // The independent chart clock exists only during silent preroll,
    // before sound starts. After that LocalMusic owns the sole song cursor
    // at every rate, including 100%. Switching from a slow device cursor
    // to 100% must not snap to an unrelated parallel clock.
    if (audioStarted_) return audio_.SongSeconds(monotonicSeconds);
    return startAudioSeconds_ + clock_.SecondsAt(monotonicSeconds);
}

double ChartPlayback::Beat(double monotonicSeconds) const noexcept {
    return BeatAtAudioSeconds(AudioSeconds(monotonicSeconds));
}

ChartClockFrame ChartPlayback::Snapshot(double monotonicSeconds) const noexcept {
    ChartClockFrame frame;
    frame.judgeSeconds = AudioSeconds(monotonicSeconds);
    frame.visualSeconds = frame.judgeSeconds;
    frame.practiceRate = speed_;
    frame.playing = playing_;
    frame.paused = paused_;
    frame.finished = finished_;

    // Sample the consumed audio cursor ONCE. A second independent query
    // could cross a decoder-buffer boundary between judge and presentation.
    // Never feed interpolation back to gameplay scoring.
    if (!playing_ || !audioStarted_ || finished_ || std::abs(speed_ - 1.0) <= 0.001) {
        visualCursor_.Reset();
    } else {
        frame.visualSeconds = visualCursor_.Sample(
            frame.judgeSeconds, monotonicSeconds, speed_, paused_);
    }
    return frame;
}

double ChartPlayback::VisualAudioSeconds(double monotonicSeconds) const noexcept {
    return Snapshot(monotonicSeconds).visualSeconds;
}

void ChartPlayback::Update(double monotonicSeconds) {
    if (!audio_.Ready() || !playing_ || paused_) return;
    const double audioTime = AudioSeconds(monotonicSeconds);
    if (audioTime >= audio_.DurationSeconds()) {
        Stop();
        finished_ = true;
        return;
    }
    if (!audioStarted_ && audioTime >= 0.0) {
        // Retain a small frame overshoot at the end of a negative preroll.
        audio_.StartAt(monotonicSeconds, audioTime);
        audioStarted_ = true;
    }
    if (audioStarted_) audio_.Update(monotonicSeconds);
    if (audio_.Finished()) {
        Stop();
        finished_ = true;
    }
}

} // namespace locus::app
