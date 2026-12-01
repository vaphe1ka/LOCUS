#include "app/local_music.h"
#include "raylib.h"
#include "app/pitch_preserving_stream.h"
#include "app/audio_refill_worker.h"

#include "core/music_file.h"
#include "app/local_file_io.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace locus::app {

namespace {
class RaylibOutputStream final : public MusicOutputStream {
public:
    explicit RaylibOutputStream(Music music)
        :music_(music),refill_([this]{UpdateMusicStream(music_);}) {
        music_.looping = false;
    }
    ~RaylibOutputStream() override {
        refill_.Shutdown();
        UnloadMusicStream(music_);
    }
    double DurationSeconds() const override {
        return static_cast<double>(GetMusicTimeLength(music_));
    }
    double PlayedSeconds() const override {
        return static_cast<double>(GetMusicTimePlayed(music_));
    }
    bool Playing() const override { return IsMusicStreamPlaying(music_); }
    void SetVolume(float v) override { SetMusicVolume(music_, v); }
    void SetPitch(float p) override { SetMusicPitch(music_, p); }
    void Play() override { StartAt(0.0f); }
    void StartAt(float at) override {
        refill_.Suspend();
        PlayMusicStream(music_);
        PauseMusicStream(music_);
        if (at>0.0f) SeekMusicStream(music_,at);
        UpdateMusicStream(music_);
        ResumeMusicStream(music_);
        refill_.Start();
    }
    void Seek(float at) override {
        const bool wasRunning=refill_.Running();
        refill_.Suspend();
        SeekMusicStream(music_,at);
        if (wasRunning) refill_.Start();
    }
    void Pause() override {
        refill_.Suspend();
        PauseMusicStream(music_);
    }
    void Resume() override {
        ResumeMusicStream(music_);
        refill_.Start();
    }
    void Stop() override {
        refill_.Suspend();
        StopMusicStream(music_);
    }
    void Update() override {
        if (!refill_.Running()) UpdateMusicStream(music_);
    }
private:
    Music music_{};
    AudioRefillWorker refill_;
};
class RaylibOutputBackend final : public MusicOutputBackend {
public:
    bool Ready() const override { return IsAudioDeviceReady(); }
    std::unique_ptr<MusicOutputStream> Open(
        const char* fmt, const std::uint8_t* bytes, int count) override {
        Music music = LoadMusicStreamFromMemory(fmt, bytes, count);
        if (!IsMusicValid(music)) return {};
        return std::make_unique<RaylibOutputStream>(music);
    }
};
MusicOutputBackend& DefaultOutputBackend() {
    static RaylibOutputBackend backend;
    return backend;
}
} // namespace

// Out-of-line construction keeps unique_ptr<PitchPreservingStream>'s
// exception-unwind destructor in a TU with a complete definition (MSVC).
LocalMusic::LocalMusic() noexcept : backend_(&DefaultOutputBackend()) {}
LocalMusic::LocalMusic(MusicOutputBackend& backend) noexcept : backend_(&backend) {}

LocalMusic::~LocalMusic() {
    Shutdown();
}

void LocalMusic::SwapWith(LocalMusic& other) noexcept {
    using std::swap;
    ++sourceRevision_; ++other.sourceRevision_;
    swap(clock_, other.clock_);
    swap(source_, other.source_);
    swap(stretch_, other.stretch_);
    swap(activeStretch_, other.activeStretch_);
    swap(stream_, other.stream_);
    swap(backend_, other.backend_);
    swap(displayName_, other.displayName_);
    swap(error_, other.error_);
    swap(durationSeconds_, other.durationSeconds_);
    swap(startPositionSeconds_, other.startPositionSeconds_);
    swap(pausedPositionSeconds_, other.pausedPositionSeconds_);
    swap(speed_, other.speed_);
    swap(rateMode_,other.rateMode_);
    swap(volume_, other.volume_);
    swap(ready_, other.ready_);
    swap(playing_, other.playing_);
    swap(paused_, other.paused_);
    swap(finished_, other.finished_);
}

std::shared_ptr<const EncodedMusicSource> ReadEncodedMusic(
        const std::wstring& path,std::string& error,const std::atomic<bool>* cancelled,
        const std::shared_ptr<const EncodedMusicSource>& prior) {
    const auto type=core::DetectMusicFileType(path);
    if (type==core::MusicFileType::Unsupported) {
        error="Unsupported audio format. Choose WAV, MP3 or OGG Vorbis.";
        return {};
    }
    try {
        auto source=std::make_shared<EncodedMusicSource>();
        source->format=core::MusicFileExtension(type);
        const auto* candidate=prior && prior->format==source->format ? &prior->bytes : nullptr;
        if (!ReadLocalFileBytes(path,source->bytes,error,256U*1024U*1024U,cancelled,candidate))
            return {};
        error.clear();
        if (candidate && source->bytes.empty()) return prior;
        return source;
    } catch (const std::bad_alloc&) {
        error="Not enough memory to load that song.";
        return {};
    }
}

bool LocalMusic::LoadFromFile(const std::wstring& path) {
    if (!backend_->Ready()) {
        error_="No audio output device is ready. Check Windows sound settings.";
        return false;
    }
    auto source=ReadEncodedMusic(path,error_);
    return source && LoadPrepared(path,std::move(source));
}

bool LocalMusic::LoadPrepared(const std::wstring& path,std::shared_ptr<const EncodedMusicSource> source) {
    if (!backend_->Ready()) {
        error_="No audio output device is ready. Check Windows sound settings.";
        return false;
    }
    if (!source || source->bytes.empty() ||
        source->bytes.size()>static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        error_="Invalid prepared audio source.";
        return false;
    }
    const auto type=core::DetectMusicFileType(path);
    if (type==core::MusicFileType::Unsupported || source->format!=core::MusicFileExtension(type)) {
        error_="Prepared audio format does not match the file.";
        return false;
    }
    auto name=DisplayLocalFileName(path);
    auto candidate = backend_->Open(
        source->format.c_str(),source->bytes.data(),static_cast<int>(source->bytes.size()));
    if (!candidate) {
        error_ = "Audio decoder could not open this file. Try a different WAV, MP3 or OGG Vorbis file.";
        return false;
    }
    const double length = candidate->DurationSeconds();
    if (!std::isfinite(length) || length <= 0.0) {
        error_ = "This audio file has no valid playback duration.";
        return false;
    }
    candidate->SetVolume(volume_);
    candidate->SetPitch(1.0f);

    // Adopt the immutable source only after the candidate is validated.
    // Shutdown releases the old stream before releasing its backing bytes.
    Shutdown();
    source_=std::move(source);
    stream_ = std::move(candidate);
    durationSeconds_ = length;
    displayName_ = std::move(name);
    ready_ = true;
    error_.clear();
    std::cout << "LOCAL_MUSIC_READY duration=" << durationSeconds_ << "s\n";
    return true;
}

bool LocalMusic::PitchPrepared() const noexcept {
    return stretch_ && stretch_->Ready();
}

bool LocalMusic::AdoptPreparedPitch(std::unique_ptr<PreparedPitchAudio> pcm,std::string& error) {
    if (PitchPrepared()) { error.clear(); return true; }
    if (!ready_ || !backend_->SupportsPitchPreserving() || !pcm || pcm->source!=source_) {
        error="Pitch-preserving output is unavailable or belongs to another audio source.";
        return false;
    }
    auto candidate=std::make_unique<PitchPreservingStream>();
    if (!candidate->LoadPrepared(std::move(pcm),error)) return false;
    stretch_=std::move(candidate);
    return true;
}

void LocalMusic::Start(double monotonicSeconds) {
    StartAt(monotonicSeconds, 0.0);
}

void LocalMusic::StartAt(double monotonicSeconds, double audioSeconds) {
    if (!ready_ || !std::isfinite(audioSeconds) ||
        audioSeconds < 0.0 || audioSeconds >= durationSeconds_) return;
    Stop();
    finished_ = false;
    startPositionSeconds_ = audioSeconds;
    activeStretch_ = false;
    if (rateMode_==MusicRateMode::PreservePitch &&
        std::abs(speed_-1.0)>0.001 && backend_->SupportsPitchPreserving()) {
        if (!stretch_) stretch_ = std::make_unique<PitchPreservingStream>();
        if (!stretch_->Ready()) {
            std::string error;
            if (!stretch_->Load(source_,error)) {
                std::cerr << "LOCAL_MUSIC_STRETCH_UNAVAILABLE: " << error << '\n';
            } else {
                // One diagnostic per decode, not one per seek or retry.
                std::cout << "LOCAL_MUSIC_STRETCH_READY prepare_ms="
                          << stretch_->DecodeMilliseconds()
                          << " pcm_scratch_bytes="
                          << stretch_->DecodedPcmBytes() << '\n';
            }
        }
        if (stretch_->Ready())
            activeStretch_=stretch_->StartAt(audioSeconds,speed_,volume_);
    }
    if (!activeStretch_) {
        // Normal-speed playback uses raylib's existing streaming decoder.
        // A decode failure in the optional DSP path falls back to audio,
        // rather than silently dropping preview sound.
        stream_->SetPitch(static_cast<float>(speed_));
        stream_->StartAt(static_cast<float>(audioSeconds));
    }
    clock_.Start(monotonicSeconds);
    playing_ = true;
}

void LocalMusic::Pause(double monotonicSeconds) {
    if (!playing_ || paused_) return;
    // Freeze the authoritative cursor before pausing the driver; its
    // reported position can change while queued output drains or resets.
    pausedPositionSeconds_=SongSeconds(monotonicSeconds);
    if (activeStretch_) stretch_->Pause();
    else stream_->Pause();
    clock_.Pause(monotonicSeconds);
    paused_ = true;
}

void LocalMusic::Resume(double monotonicSeconds) {
    if (!ready_ || !playing_ || !paused_) return;
    if (activeStretch_) stretch_->Resume();
    else stream_->Resume();
    // Anchor the fallback clock to the actual position at pause rather
    // than to the obsolete wall-clock estimate of a lagging decoder.
    startPositionSeconds_=pausedPositionSeconds_;
    clock_.Start(monotonicSeconds);
    paused_ = false;
}

void LocalMusic::SetVolume(float level) {
    if (!std::isfinite(level)) return;
    volume_ = std::clamp(level, 0.0f, 1.0f);
    if (ready_) stream_->SetVolume(volume_);
    if (stretch_ && stretch_->Ready()) stretch_->SetVolume(volume_);
}

void LocalMusic::SetSpeed(double fraction,double monotonicSeconds,MusicRateMode mode) {
    if (!std::isfinite(fraction) || fraction < 0.01 || fraction > 1.5 ||
        (std::abs(fraction-speed_)<0.000001 && rateMode_==mode)) return;
    const bool wasPlaying = playing_, wasPaused = paused_;
    const double position = wasPlaying
        ? std::clamp(SongSeconds(monotonicSeconds), 0.0, durationSeconds_)
        : 0.0;
    if (wasPlaying) Stop();
    speed_ = fraction;
    rateMode_=mode;
    clock_.SetRate(fraction, monotonicSeconds);
    if (wasPlaying) {
        if (!ready_) {
            playing_=paused_=true;
            pausedPositionSeconds_=position;
            return;
        }
        if (position < durationSeconds_) {
            StartAt(monotonicSeconds, position);
            if (wasPaused) Pause(monotonicSeconds);
        } else {
            // A rate change can land exactly at EOF before Update sees it.
            // Never reset the live chart cursor to zero in that case.
            finished_=true;
        }
    }
}

void LocalMusic::Stop() {
    if (stretch_ && stretch_->Playing()) stretch_->Stop();
    if (ready_ && playing_ && !activeStretch_) stream_->Stop();
    activeStretch_ = false;
    playing_ = false;
    paused_ = false;
    clock_.Stop();
    startPositionSeconds_ = 0.0;
}

void LocalMusic::Update(double monotonicSeconds) {
    if (!ready_ || !playing_ || paused_) return;
    if (activeStretch_) stretch_->Update();
    else stream_->Update();
    if ((!activeStretch_ && !stream_->Playing()) ||
        SongSeconds(monotonicSeconds) >= durationSeconds_) {
        Stop();
        finished_ = true;
    }
}

void LocalMusic::ReleaseOutput(double now) {
    if (ready_ && playing_ && !paused_) Pause(now);
    if (stretch_) stretch_->ReleaseOutput();
    stream_.reset();
    activeStretch_=false;
    ready_=false;
}

bool LocalMusic::RestoreOutput(double now) {
    if (!source_ || ready_) return true;
    if (!backend_->Ready()) return false;
    auto stream=backend_->Open(source_->format.c_str(),source_->bytes.data(),
        static_cast<int>(source_->bytes.size()));
    if (!stream || !std::isfinite(stream->DurationSeconds()) ||
        std::abs(stream->DurationSeconds()-durationSeconds_)>0.001) {
        error_="Cannot recreate music output.";
        return false;
    }
    stream->SetVolume(volume_);
    stream->SetPitch(static_cast<float>(speed_));
    if (stretch_ && !stretch_->RestoreOutput()) {
        error_="Cannot recreate pitch-preserved music output.";
        return false;
    }
    const bool resumePaused=playing_ && paused_;
    const double position=pausedPositionSeconds_;
    stream_=std::move(stream);
    ready_=true;
    if (resumePaused) {
        if (position>=durationSeconds_) { Stop(); finished_=true; }
        else {
            // StartAt/prime uses the existing CPU decoder; no disk read or
            // MP3 seek-index rebuild. Keep the logical pause until resumed.
            StartAt(now,position);
            Pause(now);
            pausedPositionSeconds_=position;
        }
    }
    error_.clear();
    return true;
}

void LocalMusic::Shutdown() {
    ++sourceRevision_;
    Stop();
    stretch_.reset();
    if (ready_) {
        stream_.reset();
        ready_ = false;
    }
    stream_.reset();
    source_.reset();
    displayName_.clear();
    durationSeconds_ = 0.0;
    finished_ = false;
}

double LocalMusic::SongSeconds(double monotonicSeconds) const noexcept {
    if (finished_) return durationSeconds_;
    if (paused_) return pausedPositionSeconds_;
    // The raylib stream's consumed PCM frame position is the source of truth
    // for slowed authoring playback. A second synthetic rate clock drifts
    // ahead when audio output stalls, making authored turns seem late.
    if (ready_ && playing_ && std::abs(speed_ - 1.0) > 0.001 &&
        backend_->HasConsumedAudioCursor()) {
        // The SoundTouch output is written at fixed hardware sample rate;
        // its chart-time advances at the requested musical tempo.
        if (activeStretch_)
            return std::clamp(startPositionSeconds_ +
                clock_.SecondsAt(monotonicSeconds), 0.0, durationSeconds_);
        const double cursor = stream_->PlayedSeconds();
        if (std::isfinite(cursor) &&
            cursor >= startPositionSeconds_ - 0.05 &&
            cursor <= durationSeconds_ + 0.05)
            return std::clamp(cursor, 0.0, durationSeconds_);
    }
    // Keep the monotonic clock for normal-speed scoring and for the brief
    // period before a seek has populated raylib's streaming buffers.
    return startPositionSeconds_ + clock_.SecondsAt(monotonicSeconds);
}

} // namespace locus::app
