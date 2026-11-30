#pragma once

#include <algorithm>
#include <array>
#include <utility>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace locus::core {

struct AudioPeak {
    float minimum=0,maximum=0;
    double sumSquares=0;
    std::uint64_t sampleCount=0;

    float Rms() const noexcept {
        return sampleCount ? static_cast<float>(std::sqrt(sumSquares/sampleCount)) : 0.0f;
    }
};
inline AudioPeak MergeAudioPeaks(AudioPeak a,AudioPeak b) noexcept {
    return {std::min(a.minimum,b.minimum),std::max(a.maximum,b.maximum),
            a.sumSquares+b.sumSquares,a.sampleCount+b.sampleCount};
}

// Peak and mean-square envelope at 200 Hz with power-of-two reduction levels. A view
// queries exact base-bin coverage in O(log n), independently of track length.
class AudioWaveform {
public:
    static constexpr int kBinsPerSecond=200;
    template<class Sample>
    static AudioWaveform Build(std::uint32_t frames,unsigned rate,
                               unsigned channels,Sample sample) {
        if (!frames || !rate || !channels) return {};
        const auto count=(std::uint64_t(frames)*kBinsPerSecond+rate-1)/rate;
        if (count>kMaxBins) return {};
        std::vector<AudioPeak> bins(static_cast<std::size_t>(count));
        for (std::uint32_t i=0;i<frames;++i) {
            auto& bin=bins[static_cast<std::size_t>(std::uint64_t(i)*kBinsPerSecond/rate)];
            for (unsigned c=0;c<channels;++c) Accumulate(bin,sample(i,c));
        }
        return Finish(std::move(bins),frames,rate);
    }

    // Reader supplies at most requested frames of interleaved PCM; the
    // duration is measured from the actual decoded frames, not metadata.
    template<class ReadFrames>
    static AudioWaveform BuildStreaming(unsigned rate,unsigned channels,ReadFrames read) {
        std::array<float,4096> pcm;
        if (!rate || !channels || channels>pcm.size()) return {};
        const auto capacity=pcm.size()/channels;
        std::vector<AudioPeak> bins;
        std::uint64_t frames=0;
        const auto maxFrames=std::uint64_t(kMaxBins)*rate/kBinsPerSecond;
        for (;;) {
            const auto count=read(pcm.data(),capacity);
            if (!count) break;
            if (count>capacity || count>maxFrames-frames) return {};
            const auto last=(frames+count-1)*kBinsPerSecond/rate;
            if (last>=kMaxBins) return {};
            if (bins.size()<=last) bins.resize(static_cast<std::size_t>(last+1));
            for (std::size_t i=0;i<count;++i) {
                auto& bin=bins[static_cast<std::size_t>((frames+i)*kBinsPerSecond/rate)];
                for (unsigned c=0;c<channels;++c) Accumulate(bin,pcm[i*channels+c]);
            }
            frames+=count;
        }
        if (!frames) return {};
        bins.resize(static_cast<std::size_t>((frames*kBinsPerSecond+rate-1)/rate));
        return Finish(std::move(bins),frames,rate);
    }
    bool Empty() const noexcept { return levels_.empty(); }
    double Duration() const noexcept { return duration_; }
    AudioPeak Range(double from,double to) const noexcept {
        if (Empty() || !std::isfinite(from) || !std::isfinite(to) ||
            to<=from || to<=0 || from>=duration_) return {};
        const auto count=levels_[0].size();
        auto lo=static_cast<std::size_t>(std::floor(std::max(0.0,from)*kBinsPerSecond));
        const auto hi=std::min(count,static_cast<std::size_t>(
            std::ceil(std::min(duration_,to)*kBinsPerSecond)));
        AudioPeak peak;
        while (lo<hi) {
            std::size_t level=0,span=1;
            while (level+1<levels_.size() && span<=(hi-lo)/2 &&
                   lo%(span*2)==0) { span*=2; ++level; }
            peak=MergeAudioPeaks(peak,levels_[level][lo/span]);
            lo+=span;
        }
        return peak;
    }
private:
    static constexpr std::size_t kMaxBins=10000000;
    static void Accumulate(AudioPeak& bin,float v) noexcept {
        if (!std::isfinite(v)) return;
        const float amplitude=std::clamp(v,-1.0f,1.0f);
        bin.minimum=std::min(bin.minimum,amplitude);
        bin.maximum=std::max(bin.maximum,amplitude);
        bin.sumSquares+=static_cast<double>(amplitude)*amplitude;
        ++bin.sampleCount;
    }
    static AudioWaveform Finish(std::vector<AudioPeak> bins,std::uint64_t frames,unsigned rate) {
        AudioWaveform out;
        out.duration_=static_cast<double>(frames)/rate;
        out.levels_.push_back(std::move(bins));
        while (out.levels_.back().size()>1) {
            const auto& previous=out.levels_.back();
            std::vector<AudioPeak> next((previous.size()+1)/2);
            for (std::size_t i=0;i<next.size();++i) {
                next[i]=previous[i*2];
                if (i*2+1<previous.size())
                    next[i]=MergeAudioPeaks(next[i],previous[i*2+1]);
            }
            out.levels_.push_back(std::move(next));
        }
        return out;
    }
    double duration_=0;
    std::vector<std::vector<AudioPeak>> levels_;
};

} // namespace locus::core
