#pragma once

#include "core/song_clock.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace locus::app {
class PitchPreservingStream;
struct PreparedPitchAudio;
enum class MusicRateMode { PreservePitch, FollowPitch };

// Device and decoder boundary: tests provide in-memory sound output while
// application controllers continue using the real LocalMusic API.
class MusicOutputStream {
public:
    virtual ~MusicOutputStream() = default;
    virtual double DurationSeconds() const = 0;
    virtual double PlayedSeconds() const = 0;
    virtual bool Playing() const = 0;
    virtual void SetVolume(float) = 0;
    virtual void SetPitch(float) = 0;
    virtual void Play() = 0;
    virtual void Seek(float) = 0;
    // The production backend primes after play/seek as one serialized
    // operation; injected backends retain their simple Play/Seek contract.
    virtual void StartAt(float seconds) {
        Play();
        if (seconds>0.0f) Seek(seconds);
    }
    virtual void Pause() = 0;
    virtual void Resume() = 0;
    virtual void Stop() = 0;
    virtual void Update() = 0;
};

class MusicOutputBackend {
public:
    virtual ~MusicOutputBackend() = default;
    virtual bool Ready() const = 0;
    virtual std::unique_ptr<MusicOutputStream> Open(
        const char* format, const std::uint8_t* bytes, int count) = 0;
    virtual bool SupportsPitchPreserving() const noexcept { return true; }
    virtual bool HasConsumedAudioCursor() const noexcept { return true; }
};

// Immutable encoded source shared by the streaming output and CPU analysis.
// Keeping format and bytes together prevents mismatched snapshots.
struct EncodedMusicSource {
    std::vector<std::uint8_t> bytes;
    std::string format;
};

// Disk-only preparation: safe on a worker; no device/decoder calls.
// An exact match to prior returns the same immutable object without a
// second encoded-track allocation. Changed bytes produce a new source.
std::shared_ptr<const EncodedMusicSource> ReadEncodedMusic(
    const std::wstring& path,std::string& error,const std::atomic<bool>* cancelled=nullptr,
    const std::shared_ptr<const EncodedMusicSource>& prior={});

// Plays a user-selected local WAV/MP3/OGG without inventing a chart.
// Borrows the raylib audio device from AudioDevice and never closes it.
class LocalMusic {
public:
    LocalMusic() noexcept;
    explicit LocalMusic(MusicOutputBackend& backend) noexcept;
    LocalMusic(const LocalMusic&) = delete;
    LocalMusic& operator=(const LocalMusic&) = delete;
    ~LocalMusic();

    // On failure, the previous loaded song remains usable.
    bool LoadFromFile(const std::wstring& path);
    // Owner-thread decoder adoption; the source is immutable and already read.
    bool LoadPrepared(const std::wstring& path,std::shared_ptr<const EncodedMusicSource> source);
    bool PitchPrepared() const noexcept;
    bool AdoptPreparedPitch(std::unique_ptr<PreparedPitchAudio> pcm,std::string& error);
    void Start(double monotonicSeconds);
    // Play from a real WAV/MP3 position; the visual clock follows that position.
    void StartAt(double monotonicSeconds, double audioSeconds);
    void Pause(double monotonicSeconds);
    void Resume(double monotonicSeconds);
    void Stop();
    void Update(double monotonicSeconds);
    void SetSpeed(double fraction,double monotonicSeconds,
                  MusicRateMode mode=MusicRateMode::PreservePitch);
    void SetVolume(float level);
    void Shutdown();
    // Device reset is not a source change. Keep immutable bytes, CPU
    // preparation and logical position; destroy all device-owned buffers.
    void ReleaseOutput(double now);
    bool RestoreOutput(double now);

    bool Ready() const noexcept { return ready_; }
    bool Playing() const noexcept { return playing_; }
    bool Paused() const noexcept { return paused_; }
    bool Finished() const noexcept { return finished_; }
    double Speed() const noexcept { return speed_; }
    MusicRateMode RateMode() const noexcept { return rateMode_; }
    float Volume() const noexcept { return volume_; }
    // Commit a fully decoded and validated replacement without losing the old
    // song on failure. Stop playback before swapping.
    void SwapWith(LocalMusic& other) noexcept;
    MusicOutputBackend& Backend() const noexcept { return *backend_; }
    double DurationSeconds() const noexcept { return durationSeconds_; }
    double SongSeconds(double monotonicSeconds) const noexcept;
    const std::string& DisplayName() const noexcept { return displayName_; }
    const std::string& Error() const noexcept { return error_; }
    // Take on the UI thread. A worker retains the immutable bytes without
    // copying the compressed track or borrowing the LocalMusic object.
    std::uint64_t SourceRevision() const noexcept { return sourceRevision_; }
    std::shared_ptr<const EncodedMusicSource> EncodedSource() const noexcept { return source_; }

private:
    core::SongClock clock_;
    std::uint64_t sourceRevision_=0;
    // The memory stream borrows source_->bytes until stream destruction.
    std::shared_ptr<const EncodedMusicSource> source_;
    // Seekable bounded PCM/DSP transport for non-native preserved pitch.
    std::unique_ptr<PitchPreservingStream> stretch_;
    bool activeStretch_ = false;
    std::unique_ptr<MusicOutputStream> stream_;
    MusicOutputBackend* backend_ = nullptr;
    std::string displayName_;
    std::string error_;
    double durationSeconds_ = 0.0;
    double startPositionSeconds_ = 0.0;
    double pausedPositionSeconds_ = 0.0;
    double speed_ = 1.0;
    MusicRateMode rateMode_=MusicRateMode::PreservePitch;
    float volume_ = 0.7f;
    bool ready_ = false;
    bool playing_ = false;
    bool paused_ = false;
    bool finished_ = false;
};

} // namespace locus::app
