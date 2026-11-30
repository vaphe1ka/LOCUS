#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace locus::core {

// Linear spectral power shares, compressed RMS and positive log-magnitude
// spectral flux. All fields are quantized to [0,255]. No persisted format.
struct TaikoSpectrumFrame {
    static constexpr int windowMs=40;
    // <100, 100-250, 250-500, 500-2000, 2000-5000, >=5000 Hz.
    std::array<std::uint8_t,6> bands{};
    std::uint8_t level=0,flux=0;
    // Pitch-class power from resolved spectral peaks (C through B).
    // Sum can be less than 255 when pitch evidence is weak.
    std::array<std::uint8_t,12> chroma{};
};
struct TaikoTexture {
    double confidence=0,activity=0,motion=0,bass=0;
};

inline TaikoTexture DescribeTaikoTexture(const std::vector<TaikoSpectrumFrame>& frames,
                                          std::int64_t beginMs,std::int64_t endMs) noexcept {
    if (frames.empty() || endMs<0 || endMs<beginMs) return {};
    const auto begin=static_cast<std::size_t>(std::max<std::int64_t>(0,beginMs)/TaikoSpectrumFrame::windowMs);
    const auto end=std::min(frames.size(),static_cast<std::size_t>(endMs/TaikoSpectrumFrame::windowMs)+1);
    if (begin>=end) return {};
    TaikoTexture result;
    double weight=0,transitionWeight=0;
    for (auto i=begin;i<end;++i) {
        const auto& frame=frames[i];
        const double w=std::min(1.0,frame.level/8.0);
        weight+=w;
        result.activity+=w*frame.flux/255.0;
        result.bass+=w*(frame.bands[0]+frame.bands[1])/255.0;
        if (i>begin) {
            const auto& previous=frames[i-1];
            const double tw=std::min(w,std::min(1.0,previous.level/8.0));
            double distance=0;
            for (std::size_t b=0;b<frame.bands.size();++b)
                distance+=std::abs(int(frame.bands[b])-int(previous.bands[b]));
            result.motion+=tw*distance/510.0;
            transitionWeight+=tw;
        }
    }
    result.confidence=weight/(end-begin);
    if (weight>0) { result.activity/=weight; result.bass/=weight; }
    if (transitionWeight>0) result.motion=std::min(1.0,result.motion/transitionWeight);
    return result;
}

} // namespace locus::core
