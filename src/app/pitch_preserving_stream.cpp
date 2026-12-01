#include "app/pitch_preserving_stream.h"
#include "app/local_music.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <utility>

namespace locus::app {

PitchPreservingStream::~PitchPreservingStream() { Close(); }

std::unique_ptr<PreparedPitchAudio> PreparePitchAudio(
        std::shared_ptr<const EncodedMusicSource> source,std::string& error) {
    const auto startedAt=std::chrono::steady_clock::now();
    if (!source || source->bytes.empty()) {
        error="Invalid audio source for time stretching";
        return {};
    }
    auto decoder=OpenPcmDecoder(std::string_view(
        reinterpret_cast<const char*>(source->bytes.data()),source->bytes.size()),
        core::DetectMusicFileType(source->format));
    if (!decoder) {
        error="Could not open the source for pitch-preserved playback";
        return {};
    }
    decoder->PrepareSeeking();
    // Reject empty/invalid input and verify the native seek path before
    // making the preparation available to the device owner.
    float first[8]{};
    if (decoder->ReadFrames(first,1)!=1 || !decoder->SeekFrame(0)) {
        error="Cannot decode or seek the pitch-preserved source";
        return {};
    }
    auto prepared=std::make_unique<PreparedPitchAudio>();
    prepared->source=std::move(source);
    prepared->decoder=std::move(decoder);
    prepared->prepareMilliseconds=std::chrono::duration<double,std::milli>(
        std::chrono::steady_clock::now()-startedAt).count();
    error.clear();
    return prepared;
}

bool PitchPreservingStream::Load(std::shared_ptr<const EncodedMusicSource> source,
                                std::string& error) {
    auto pcm=PreparePitchAudio(std::move(source),error);
    return pcm && LoadPrepared(std::move(pcm),error);
}

bool PitchPreservingStream::LoadPrepared(std::unique_ptr<PreparedPitchAudio> pcm,std::string& error) {
    if (!pcm || !pcm->source || !pcm->decoder || !pcm->decoder->SampleRate() ||
        !pcm->decoder->Channels() || pcm->decoder->Channels()>8) {
        error="Invalid prepared PCM decoder";
        return false;
    }
    Close();
    sampleRate_=pcm->decoder->SampleRate();
    inputChannels_=pcm->decoder->Channels();
    channels_=std::min(inputChannels_,2u);
    format_=core::DetectMusicFileType(pcm->source->format);
    processor_.setSampleRate(sampleRate_);
    processor_.setChannels(channels_);
    processor_.setPitch(1.0);
    input_.resize(kInputFrames*inputChannels_);
    output_.resize(kBlockFrames*channels_);
    decoded_=std::move(pcm);
    decodeMilliseconds_=decoded_->prepareMilliseconds;
    if (!RestoreOutput()) {
        error="Could not create pitch-preserving audio output";
        return false;
    }
    error.clear();
    return true;
}

void PitchPreservingStream::Downmix(std::size_t frames) noexcept {
    if (inputChannels_<=2) return;
    // Preserve native mono/stereo exactly. For surround, use a normalized
    // stereo projection with center/rear contribution and the Vorbis front
    // channel ordering (L,C,R for 3/5/6/7/8 channels).
    const bool vorbis=format_==core::MusicFileType::Ogg && inputChannels_!=4;
    const unsigned right=vorbis?2u:1u;
    const float norm=1.0f+0.5f*static_cast<float>(inputChannels_-2);
    for (std::size_t i=0;i<frames;++i) {
        const auto* src=input_.data()+i*inputChannels_;
        float shared=0.0f;
        for (unsigned c=1;c<inputChannels_;++c)
            if (c!=right) shared+=0.5f*src[c];
        const float left=(src[0]+shared)/norm;
        const float r=(src[right]+shared)/norm;
        input_[2*i]=left;
        input_[2*i+1]=r;
    }
}

void PitchPreservingStream::FillBlock() {
    if (!ready_) return;
    unsigned produced=0;
    while (produced<kBlockFrames) {
        produced+=processor_.receiveSamples(
            output_.data()+static_cast<std::size_t>(produced)*channels_,
            kBlockFrames-produced);
        if (produced==kBlockFrames) break;
        if (!flushed_) {
            const auto got=decoded_->decoder->ReadFrames(input_.data(),kInputFrames);
            if (got) {
                Downmix(got);
                processor_.putSamples(input_.data(),static_cast<unsigned>(got));
            } else {
                processor_.flush();
                flushed_=true;
            }
        } else break;
    }
    std::fill(output_.begin()+static_cast<std::size_t>(produced)*channels_,output_.end(),0.0f);
    UpdateAudioStream(stream_,output_.data(),kBlockFrames);
}

void PitchPreservingStream::Prime() {
    // raylib uses two sub-buffers; feed at most two to keep seek latency
    // bounded without pre-rendering the entire song at low tempo.
    for (int i = 0; i < 2 && IsAudioStreamProcessed(stream_); ++i)
        FillBlock();
}

bool PitchPreservingStream::StartAt(double songSeconds, double tempo,
                                    float volume) {
    if (!ready_ || !std::isfinite(songSeconds) || songSeconds<0 ||
        songSeconds>=static_cast<double>(std::numeric_limits<std::uint64_t>::max())/sampleRate_)
        return false;
    Stop();
    processor_.clear();
    processor_.setTempo(std::clamp(tempo, 0.01, 1.5));
    processor_.setPitch(1.0);
    if (!decoded_->decoder->SeekFrame(static_cast<std::uint64_t>(songSeconds*sampleRate_)))
        return false;
    flushed_ = false;
    SetVolume(volume);
    // raylib PlayAudioStream resets BOTH processed flags and its cursor.
    // Priming before Play silently discarded the first two source blocks.
    PlayAudioStream(stream_);
    PauseAudioStream(stream_);
    Prime();
    ResumeAudioStream(stream_);
    playing_=true;
    refill_.Start();
    return true;
}
void PitchPreservingStream::Pause() {
    if (playing_) {
        refill_.Suspend();
        PauseAudioStream(stream_);
    }
}
void PitchPreservingStream::Resume() {
    if (playing_) {
        ResumeAudioStream(stream_);
        refill_.Start();
    }
}
void PitchPreservingStream::Stop() {
    refill_.Suspend();
    if (ready_ && playing_) StopAudioStream(stream_);
    playing_ = false;
}
void PitchPreservingStream::Update() {
    if (!playing_) return;
    // Normal playback is serviced independently of the render frame.
    // Only an unavailable/failed refill worker uses the old frame path.
    if (!refill_.Running()) Prime();
}
void PitchPreservingStream::SetVolume(float volume) {
    if (ready_) SetAudioStreamVolume(stream_, volume);
}
void PitchPreservingStream::ReleaseOutput() noexcept {
    Stop();
    refill_.Shutdown();
    if (ready_) UnloadAudioStream(stream_);
    ready_=false;
    stream_={};
}

bool PitchPreservingStream::RestoreOutput() {
    if (ready_) return true;
    if (!decoded_ || !IsAudioDeviceReady()) return false;
    SetAudioStreamBufferSizeDefault(kBlockFrames);
    stream_=LoadAudioStream(sampleRate_,32,channels_);
    SetAudioStreamBufferSizeDefault(0);
    ready_=IsAudioStreamValid(stream_);
    return ready_;
}

void PitchPreservingStream::Close() noexcept {
    ReleaseOutput();
    decoded_.reset();
    input_.clear();
    output_.clear();
    sampleRate_ = channels_ = inputChannels_ = 0;
    decodeMilliseconds_ = 0.0;
    flushed_ = false;
}
} // namespace locus::app
