#include "app/demo_transport.h"

#include "core/demo_audio.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>

namespace locus::app {

DemoTransport::~DemoTransport() {
    Shutdown();
}

bool DemoTransport::Initialize(const core::Chart& chart) {
    Shutdown();
    bpm_ = chart.bpm;
    durationSeconds_ = chart.lengthBeats * 60.0 / bpm_;

    // Keep the CPU source even when startup has no default output.
    wavData_ = core::MakeDemoClickWav(bpm_, chart.lengthBeats);
    if (wavData_.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        std::cerr << "DEMO_AUDIO_TOO_LARGE\n";
        Shutdown();
        return false;
    }

    if (!RestoreOutput(0.0)) {
        std::cerr<<"DEMO_AUDIO_NO_DEVICE_OR_DECODER\n";
        return false;
    }
    std::cout << "DEMO_AUDIO_READY bpm=" << bpm_
              << " beats=" << chart.lengthBeats << '\n';
    return true;
}

void DemoTransport::SetVolume(float level) {
    if (!std::isfinite(level)) return;
    volume_ = std::clamp(level, 0.0f, 1.0f);
    if (musicLoaded_) SetMusicVolume(music_, volume_);
}

void DemoTransport::SetSpeed(double rate, double now) noexcept {
    clock_.SetRate(rate, now);
    if (musicLoaded_) SetMusicPitch(music_, static_cast<float>(clock_.Rate()));
}

void DemoTransport::Start(double monotonicSeconds) {
    (void)StartAtAudioSeconds(0.0, monotonicSeconds);
}

bool DemoTransport::StartAtAudioSeconds(double audioSeconds,
                                       double monotonicSeconds) {
    if (!musicLoaded_ || !std::isfinite(audioSeconds) ||
        audioSeconds < 0.0 || audioSeconds >= durationSeconds_) return false;
    Stop();
    finished_ = false;
    startPositionSeconds_ = audioSeconds;
    PlayMusicStream(music_);
    PauseMusicStream(music_);
    if (audioSeconds > 0.0)
        SeekMusicStream(music_, static_cast<float>(audioSeconds));
    UpdateMusicStream(music_);
    ResumeMusicStream(music_);
    refill_.Start();
    clock_.Start(monotonicSeconds);
    playing_ = true;
    std::cout << "DEMO_AUDIO_PLAY\n";
    return true;
}

void DemoTransport::Pause(double monotonicSeconds) {
    if (!playing_ || paused_) return;
    refill_.Suspend();
    PauseMusicStream(music_);
    clock_.Pause(monotonicSeconds);
    paused_ = true;
    std::cout << "DEMO_AUDIO_PAUSE\n";
}

void DemoTransport::Resume(double monotonicSeconds) {
    if (!musicLoaded_ || !playing_ || !paused_) return;
    ResumeMusicStream(music_);
    refill_.Start();
    clock_.Resume(monotonicSeconds);
    paused_ = false;
    std::cout << "DEMO_AUDIO_RESUME\n";
}

void DemoTransport::Stop() {
    refill_.Suspend();
    if (musicLoaded_ && playing_) {
        StopMusicStream(music_);
    }
    playing_ = false;
    paused_ = false;
    clock_.Stop();
    startPositionSeconds_ = 0.0;
}

void DemoTransport::Update(double monotonicSeconds) {
    if (!musicLoaded_ || !playing_ || paused_) {
        return;
    }
    if (!refill_.Running()) UpdateMusicStream(music_);
    if (SongSeconds(monotonicSeconds) >= durationSeconds_) {
        Stop();
        finished_ = true;
        std::cout << "DEMO_AUDIO_FINISHED\n";
    }
}

void DemoTransport::ReleaseOutput(double now) {
    if (musicLoaded_ && playing_ && !paused_) Pause(now);
    refill_.Shutdown();
    if (musicLoaded_) UnloadMusicStream(music_);
    musicLoaded_=false;
    music_={};
}

bool DemoTransport::RestoreOutput(double now) {
    if (musicLoaded_ || wavData_.empty()) return true;
    if (!IsAudioDeviceReady()) return false;
    // The CPU WAV and musical clock outlive the replaced device.
    music_=LoadMusicStreamFromMemory(".wav",wavData_.data(),static_cast<int>(wavData_.size()));
    musicLoaded_=IsMusicValid(music_);
    if (!musicLoaded_) { music_={};return false; }
    music_.looping=false;
    SetMusicVolume(music_,volume_);
    SetMusicPitch(music_,static_cast<float>(clock_.Rate()));
    if (playing_ && paused_) {
        const double position=SongSeconds(now);
        if (position>=durationSeconds_) { Stop();finished_=true; }
        else if (StartAtAudioSeconds(position,now)) Pause(now);
    }
    return true;
}

void DemoTransport::Shutdown() {
    Stop();
    refill_.Shutdown();
    if (musicLoaded_) {
        UnloadMusicStream(music_);
        musicLoaded_ = false;
        music_ = Music{};
    }
    // The raylib memory decoder no longer references this buffer.
    wavData_.clear();
    finished_ = false;
}

double DemoTransport::SongSeconds(double monotonicSeconds) const noexcept {
    return finished_ ? durationSeconds_ :
        startPositionSeconds_ + clock_.SecondsAt(monotonicSeconds);
}

double DemoTransport::Beat(double monotonicSeconds) const noexcept {
    return SongSeconds(monotonicSeconds) * bpm_ / 60.0;
}

const char* DemoTransport::Status() const noexcept {
    if (!musicLoaded_) return "Audio unavailable - check output device";
    if (finished_) return "Demo complete - see Results";
    if (paused_) return "PAUSED - SEE SETTINGS FOR CONTROLS";
    if (playing_) return "BUILT-IN DEMO - PRESS YOUR BOUND DIRECTION KEYS";
    return "BUILT-IN CLICK TRACK READY";
}

} // namespace locus::app
