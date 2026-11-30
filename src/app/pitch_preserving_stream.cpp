#include "app/pitch_preserving_stream.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <utility>

namespace locus::app {

PitchPreservingStream::~PitchPreservingStream() { Close(); }

std::shared_ptr<const PreparedPitchAudio> DecodePitchAudio(
        const std::vector<std::uint8_t>& encoded,const char* extension,std::string& error) {
    const auto startedAt=std::chrono::steady_clock::now();
    if (encoded.empty() || encoded.size()>static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        error="Invalid or oversized audio file for time stretching";
        return {};
    }
    auto pcm=std::make_shared<PreparedPitchAudio>();
    auto& wave=pcm->wave;
    wave=LoadWaveFromMemory(extension,encoded.data(),static_cast<int>(encoded.size()));
    if (!IsWaveValid(wave) || !wave.sampleRate || !wave.channels) {
        error="Could not decode the source for pitch-preserved playback";
        return {};
    }
    const auto channels=std::min(wave.channels,2u);
    const auto rate=wave.sampleRate;
    // Keep the converted float buffer directly; no full-length PCM copy.
    if (wave.sampleSize!=32 || wave.channels!=channels)
        WaveFormat(&wave,static_cast<int>(rate),32,static_cast<int>(channels));
    if (!IsWaveValid(wave) || !wave.data || !wave.frameCount ||
        wave.sampleRate!=rate || wave.sampleSize!=32 || wave.channels!=channels) {
        error="Could not convert source audio to 32-bit float PCM";
        return {};
    }
    pcm->decodeMilliseconds=std::chrono::duration<double,std::milli>(
        std::chrono::steady_clock::now()-startedAt).count();
    error.clear();
    return pcm;
}

bool PitchPreservingStream::Load(const std::vector<std::uint8_t>& encoded,
                                const char* extension,std::string& error) {
    auto pcm=DecodePitchAudio(encoded,extension,error);
    return pcm && LoadPrepared(std::move(pcm),error);
}

bool PitchPreservingStream::LoadPrepared(std::shared_ptr<const PreparedPitchAudio> pcm,std::string& error) {
    if (!pcm || !IsWaveValid(pcm->wave) || pcm->wave.sampleSize!=32 ||
        !pcm->wave.frameCount || !pcm->wave.channels || pcm->wave.channels>2) {
        error="Invalid prepared PCM";
        return false;
    }
    Close();
    sampleRate_=pcm->wave.sampleRate;
    channels_=pcm->wave.channels;
    processor_.setSampleRate(sampleRate_);
    processor_.setChannels(channels_);
    processor_.setPitch(1.0);
    output_.resize(kBlockFrames*channels_);
    // Only device operations remain on the owner thread.
    SetAudioStreamBufferSizeDefault(kBlockFrames);
    stream_=LoadAudioStream(sampleRate_,32,channels_);
    SetAudioStreamBufferSizeDefault(0);
    if (!IsAudioStreamValid(stream_)) {
        error="Could not create pitch-preserving audio output";
        return false;
    }
    decoded_=std::move(pcm);
    decodeMilliseconds_=decoded_->decodeMilliseconds;
    ready_=true;
    error.clear();
    return true;
}

void PitchPreservingStream::FillBlock() {
    if (!ready_) return;
    const std::size_t frameCount = decoded_->wave.frameCount;
    const auto* const samples = static_cast<const float*>(decoded_->wave.data);
    unsigned produced = 0;
    while (produced < kBlockFrames) {
        const unsigned got = processor_.receiveSamples(
            output_.data() + static_cast<std::size_t>(produced) * channels_,
            kBlockFrames - produced);
        produced += got;
        if (produced == kBlockFrames) break;
        if (cursorFrames_ < frameCount) {
            const unsigned put = static_cast<unsigned>(
                std::min<std::size_t>(4096, frameCount - cursorFrames_));
            processor_.putSamples(samples + cursorFrames_ * channels_, put);
            cursorFrames_ += put;
        } else if (!flushed_) {
            processor_.flush();
            flushed_ = true;
        } else {
            break;
        }
    }
    std::fill(output_.begin() + static_cast<std::size_t>(produced) * channels_,
              output_.end(), 0.0f);
    UpdateAudioStream(stream_, output_.data(), kBlockFrames);
}

void PitchPreservingStream::Prime() {
    // raylib uses two sub-buffers; feed at most two to keep seek latency
    // bounded without pre-rendering the entire song at low tempo.
    for (int i = 0; i < 2 && IsAudioStreamProcessed(stream_); ++i)
        FillBlock();
}

void PitchPreservingStream::StartAt(double songSeconds, double tempo,
                                    float volume) {
    if (!ready_) return;
    Stop();
    processor_.clear();
    processor_.setTempo(std::clamp(tempo, 0.01, 1.5));
    processor_.setPitch(1.0);
    cursorFrames_ = std::min<std::size_t>(
        static_cast<std::size_t>(std::max(0.0, songSeconds) * sampleRate_),
        static_cast<std::size_t>(decoded_->wave.frameCount));
    flushed_ = false;
    SetVolume(volume);
    Prime();
    PlayAudioStream(stream_);
    playing_ = true;
}
void PitchPreservingStream::Pause() {
    if (playing_) PauseAudioStream(stream_);
}
void PitchPreservingStream::Resume() {
    if (playing_) ResumeAudioStream(stream_);
}
void PitchPreservingStream::Stop() {
    if (ready_ && playing_) StopAudioStream(stream_);
    playing_ = false;
}
void PitchPreservingStream::Update() {
    if (!playing_) return;
    // No decoding/allocations on the hardware callback thread.
    Prime();
}
void PitchPreservingStream::SetVolume(float volume) {
    if (ready_) SetAudioStreamVolume(stream_, volume);
}
void PitchPreservingStream::Close() noexcept {
    Stop();
    if (ready_) {
        UnloadAudioStream(stream_);
        ready_ = false;
    }
    stream_ = {};
    decoded_.reset();
    output_.clear();
    cursorFrames_ = 0;
    sampleRate_ = channels_ = 0;
    decodeMilliseconds_ = 0.0;
    flushed_ = false;
}
} // namespace locus::app
