#include "app/pcm_decoder.h"
#include <algorithm>
#include <limits>
#include <array>

// Same source versions as raylib's native playback. The dr_* APIs in this
// TU have internal linkage; Vorbis has one shared implementation target.
#define DR_MP3_NO_STDIO
#define DRMP3_API static inline
#define DRMP3_PRIVATE static
#define DR_MP3_IMPLEMENTATION
#include <dr_mp3.h>
#define DR_WAV_NO_STDIO
#define DRWAV_API static inline
#define DRWAV_PRIVATE static
#define DR_WAV_IMPLEMENTATION
#include <dr_wav.h>
#define STB_VORBIS_HEADER_ONLY
#include <stb_vorbis.c>
#undef STB_VORBIS_HEADER_ONLY

namespace locus::app {
namespace {
class WavDecoder final : public PcmDecoder {
public:
    explicit WavDecoder(std::string_view bytes)
        : opened_(drwav_init_memory(&codec_,bytes.data(),bytes.size(),nullptr)!=0) {}
    ~WavDecoder() override { if (opened_) drwav_uninit(&codec_); }
    unsigned SampleRate() const noexcept override { return opened_ ? codec_.sampleRate : 0; }
    unsigned Channels() const noexcept override { return opened_ ? codec_.channels : 0; }
    std::uint64_t TotalFrames() noexcept override { return codec_.totalPCMFrameCount; }
    std::size_t ReadFrames(float* dst,std::size_t frames) noexcept override {
        return opened_ && dst && frames ?
            static_cast<std::size_t>(drwav_read_pcm_frames_f32(&codec_,frames,dst)) : 0;
    }
    bool SeekFrame(std::uint64_t frame) noexcept override {
        return opened_ && frame<=codec_.totalPCMFrameCount &&
            drwav_seek_to_pcm_frame(&codec_,frame)!=0;
    }
private:
    drwav codec_{};
    bool opened_;
};
class Mp3Decoder final : public PcmDecoder {
public:
    explicit Mp3Decoder(std::string_view bytes)
        : opened_(drmp3_init_memory(&codec_,bytes.data(),bytes.size(),nullptr)!=0) {}
    ~Mp3Decoder() override { if (opened_) drmp3_uninit(&codec_); }
    unsigned SampleRate() const noexcept override { return opened_ ? codec_.sampleRate : 0; }
    unsigned Channels() const noexcept override { return opened_ ? codec_.channels : 0; }
    std::uint64_t TotalFrames() noexcept override { return drmp3_get_pcm_frame_count(&codec_); }
    std::size_t ReadFrames(float* dst,std::size_t frames) noexcept override {
        return opened_ && dst && frames ?
            static_cast<std::size_t>(drmp3_read_pcm_frames_f32(&codec_,frames,dst)) : 0;
    }
    bool SeekFrame(std::uint64_t frame) noexcept override {
        return opened_ && drmp3_seek_to_pcm_frame(&codec_,frame)!=0;
    }
    void PrepareSeeking() override {
        if (!opened_ || indexed_) return;
        indexed_=true;
        drmp3_uint32 count=static_cast<drmp3_uint32>(seekPoints_.size());
        if (drmp3_calculate_seek_points(&codec_,&count,seekPoints_.data()) && count)
            drmp3_bind_seek_table(&codec_,count,seekPoints_.data());
        // Calculating the index must not alter the initial decode origin.
        drmp3_seek_to_pcm_frame(&codec_,0);
    }
private:
    drmp3 codec_{};
    std::array<drmp3_seek_point,1024> seekPoints_{};
    bool indexed_=false;
    bool opened_;
};
class VorbisDecoder final : public PcmDecoder {
public:
    explicit VorbisDecoder(std::string_view bytes)
        : codec_(stb_vorbis_open_memory(reinterpret_cast<const unsigned char*>(bytes.data()),
            static_cast<int>(bytes.size()),nullptr,nullptr),&stb_vorbis_close) {
        if (codec_) info_=stb_vorbis_get_info(codec_.get());
    }
    unsigned SampleRate() const noexcept override { return info_.sample_rate; }
    unsigned Channels() const noexcept override { return info_.channels>0 ? static_cast<unsigned>(info_.channels) : 0; }
    std::uint64_t TotalFrames() noexcept override { return stb_vorbis_stream_length_in_samples(codec_.get()); }
    std::size_t ReadFrames(float* dst,std::size_t frames) noexcept override {
        const auto channels=Channels();
        if (!codec_ || !channels || !dst || !frames) return 0;
        frames=std::min(frames,static_cast<std::size_t>(std::numeric_limits<int>::max())/channels);
        const auto got=stb_vorbis_get_samples_float_interleaved(codec_.get(),info_.channels,dst,
            static_cast<int>(frames*channels));
        return got>0 ? static_cast<std::size_t>(got) : 0;
    }
    bool SeekFrame(std::uint64_t frame) noexcept override {
        return codec_ && frame<=std::numeric_limits<unsigned int>::max() &&
            stb_vorbis_seek(codec_.get(),static_cast<unsigned int>(frame))!=0;
    }
private:
    std::unique_ptr<stb_vorbis,decltype(&stb_vorbis_close)> codec_;
    stb_vorbis_info info_{};
};
} // namespace

std::unique_ptr<PcmDecoder> OpenPcmDecoder(std::string_view bytes,core::MusicFileType format) {
    if (bytes.empty()) return {};
    std::unique_ptr<PcmDecoder> decoder;
    switch (format) {
        case core::MusicFileType::Wav: decoder=std::make_unique<WavDecoder>(bytes); break;
        case core::MusicFileType::Mp3: decoder=std::make_unique<Mp3Decoder>(bytes); break;
        case core::MusicFileType::Ogg:
            if (bytes.size()>static_cast<std::size_t>(std::numeric_limits<int>::max())) return {};
            decoder=std::make_unique<VorbisDecoder>(bytes); break;
        default: return {};
    }
    if (decoder->SampleRate()<100 || decoder->SampleRate()>384000 ||
        !decoder->Channels() || decoder->Channels()>8) return {};
    return decoder;
}
} // namespace locus::app
