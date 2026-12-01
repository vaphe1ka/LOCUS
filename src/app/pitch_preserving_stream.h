#pragma once

#include "raylib.h"
#include "app/prepared_pitch_audio.h"
#include "app/audio_refill_worker.h"
#include <soundtouch/SoundTouch.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <memory>
#include <vector>

namespace locus::app {

// Pitch-preserved transport using the same native-rate CPU decoder as
// waveform analysis. Decode only bounded blocks on demand; seek the codec
// instead of retaining a full-song Wave.
class PitchPreservingStream {
public:
    PitchPreservingStream() = default;
    PitchPreservingStream(const PitchPreservingStream&) = delete;
    PitchPreservingStream& operator=(const PitchPreservingStream&) = delete;
    ~PitchPreservingStream();

    bool Load(std::shared_ptr<const EncodedMusicSource> source,std::string& error);
    bool LoadPrepared(std::unique_ptr<PreparedPitchAudio> pcm,std::string& error);
    bool StartAt(double songSeconds, double tempo, float volume);
    void Pause();
    void Resume();
    void Stop();
    void Update();
    void SetVolume(float volume);
    void Close() noexcept;
    void ReleaseOutput() noexcept;
    bool RestoreOutput();
    bool Ready() const noexcept { return ready_; }
    bool Playing() const noexcept { return playing_; }
    // Fixed application-owned PCM scratch only (excludes codec/DSP state).
    std::size_t DecodedPcmBytes() const noexcept {
        return (input_.capacity()+output_.capacity())*sizeof(float);
    }
    double DecodeMilliseconds() const noexcept { return decodeMilliseconds_; }
private:
    static constexpr unsigned kBlockFrames = 2048;
    static constexpr unsigned kInputFrames = 2048;
    void Downmix(std::size_t frames) noexcept;
    void FillBlock();
    void Prime();

    soundtouch::SoundTouch processor_;
    AudioStream stream_{};
    std::unique_ptr<PreparedPitchAudio> decoded_;
    std::vector<float> input_,output_;
    unsigned inputChannels_=0;
    core::MusicFileType format_=core::MusicFileType::Unsupported;
    unsigned sampleRate_ = 0;
    unsigned channels_ = 0;
    double decodeMilliseconds_ = 0.0;
    bool flushed_ = false;
    bool ready_ = false;
    bool playing_ = false;
    AudioRefillWorker refill_{[this]{Prime();}};
};
} // namespace locus::app
