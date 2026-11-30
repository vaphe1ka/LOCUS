#include "app/taiko_audio.h"
#include "app/pcm_decoder.h"
#include "app/taiko_spectrum_analyzer.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace locus::app {
namespace {
core::TaikoAudio Analyze(PcmDecoder& decoder,std::int64_t throughMs,const std::atomic<bool>* cancelled) {
    const auto rate=decoder.SampleRate(),channels=decoder.Channels();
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
        const auto count=decoder.ReadFrames(pcm.data(),static_cast<std::size_t>(std::min<std::uint64_t>(end-frame,pcm.size()/channels)));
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
    auto decoder=OpenPcmDecoder(bytes,format);
    return decoder ? Analyze(*decoder,throughMs,cancelled) : core::TaikoAudio{};
}
} // namespace locus::app
