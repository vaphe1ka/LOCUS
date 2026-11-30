#include "app/taiko_audio.h"
#include "app/taiko_spectrum_analyzer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>

// Use the same pinned codecs as playback. Private linkage keeps the storage
// library usable without an audio device, window system, or raylib globals.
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

// Reuse the single stb_vorbis implementation compiled in raylib's raudio.c.
#define STB_VORBIS_HEADER_ONLY
#include <stb_vorbis.c>
#undef STB_VORBIS_HEADER_ONLY

namespace locus::app {
namespace {
template<class ReadFrames>
core::TaikoAudio Analyze(unsigned rate,unsigned channels,std::int64_t throughMs,ReadFrames read,const std::atomic<bool>* cancelled) {
    core::TaikoAudio result;
    if (rate<100 || rate>384000 || !channels || channels>8 || throughMs<0) return result;
    const auto end=(static_cast<std::uint64_t>(std::min<std::int64_t>(throughMs,86400000))+40)*rate/1000;
    const double lowAlpha=1-std::exp(-2*3.14159265*220/rate);
    const double highAlpha=1-std::exp(-2*3.14159265*2400/rate);
    std::array<double,8> low{},mid{};
    std::array<double,3> energy{},previous{},background{};
    std::array<float,4096> pcm;
    unsigned binFrames=0;
    TaikoSpectrumAnalyzer spectrum(rate,channels);
    auto finish=[&] {
        double novelty=0;
        std::array<double,3> rises{};
        for (std::size_t b=0;b<energy.size();++b) {
            const auto level=std::sqrt(energy[b]/(binFrames*channels));
            const auto rise=std::max(0.,level-previous[b]);
            rises[b]=rise;
            novelty=std::max(novelty,rise/(.025+background[b]+rise));
            background[b]+=.06*(level-background[b]);
            previous[b]=level;
            energy[b]=0;
        }
        const double brightness=(rises[2]-rises[0])/(.002+rises[0]+rises[1]+rises[2]);
        result.attacks.push_back({static_cast<std::uint8_t>(std::lround(255*novelty)),
                                  static_cast<std::int8_t>(std::lround(127*brightness))});
        binFrames=0;
    };
    std::uint64_t frame=0;
    while (frame<end) {
        if (core::TaikoCancelled(cancelled)) return {};
        const auto count=read(std::min<std::uint64_t>(end-frame,pcm.size()/channels),pcm.data());
        if (!count) break;
        for (std::size_t i=0;i<count;++i,++frame) {
            spectrum.Push(pcm.data()+i*channels,result.spectrum);
            for (unsigned c=0;c<channels;++c) {
                const float sample=pcm[i*channels+c];
                const double x=std::isfinite(sample) ? std::clamp(sample,-1.f,1.f) : 0.f;
                low[c]+=lowAlpha*(x-low[c]);
                mid[c]+=highAlpha*(x-mid[c]);
                const double middle=mid[c]-low[c], high=x-mid[c];
                energy[0]+=low[c]*low[c];
                energy[1]+=middle*middle;
                energy[2]+=high*high;
            }
            ++binFrames;
            if ((frame+1)*100>=static_cast<std::uint64_t>(result.attacks.size()+1)*rate) finish();
        }
    }
    if (binFrames) finish();
    spectrum.Finish(result.spectrum);
    return result;
}
} // namespace

core::TaikoAudio AnalyzeTaikoAudio(std::string_view bytes,core::MusicFileType format,std::int64_t throughMs,const std::atomic<bool>* cancelled) {
    if (core::TaikoCancelled(cancelled)) return {};
    if (format==core::MusicFileType::Wav) {
        drwav wav{};
        if (!drwav_init_memory(&wav,bytes.data(),bytes.size(),nullptr)) return {};
        const auto read=[&](std::uint64_t n,float* out){ return drwav_read_pcm_frames_f32(&wav,n,out); };
        auto result=Analyze(wav.sampleRate,wav.channels,throughMs,read,cancelled);
        drwav_uninit(&wav);
        return result;
    }
    if (format==core::MusicFileType::Mp3) {
        drmp3 mp3{};
        if (!drmp3_init_memory(&mp3,bytes.data(),bytes.size(),nullptr)) return {};
        const auto read=[&](std::uint64_t n,float* out){ return drmp3_read_pcm_frames_f32(&mp3,n,out); };
        auto result=Analyze(mp3.sampleRate,mp3.channels,throughMs,read,cancelled);
        drmp3_uninit(&mp3);
        return result;
    }
    if (format==core::MusicFileType::Ogg) {
        if (bytes.size()>static_cast<std::size_t>(std::numeric_limits<int>::max())) return {};
        std::unique_ptr<stb_vorbis,decltype(&stb_vorbis_close)> ogg(
            stb_vorbis_open_memory(reinterpret_cast<const unsigned char*>(bytes.data()),
                                   static_cast<int>(bytes.size()),nullptr,nullptr),
            &stb_vorbis_close);
        if (!ogg) return {};
        const auto info=stb_vorbis_get_info(ogg.get());
        const auto read=[&](std::uint64_t n,float* out) {
            return stb_vorbis_get_samples_float_interleaved(ogg.get(),info.channels,out,
                static_cast<int>(n*info.channels));
        };
        return Analyze(info.sample_rate,info.channels,throughMs,read,cancelled);
    }
    return {};
}
} // namespace locus::app
