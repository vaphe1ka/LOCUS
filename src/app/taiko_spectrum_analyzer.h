#pragma once
#include "core/taiko_spectrum.h"
#include <cmath>
#include <complex>

namespace locus::app {

// Native-rate Hann-window FFT, one spectrum per 40 ms. Accumulate power
// across channels (not a mono downmix), so opposite stereo phases survive.
// Fixed workspace per track, no allocation or trig inside the frame loop.
class TaikoSpectrumAnalyzer {
public:
    TaikoSpectrumAnalyzer(unsigned rate,unsigned channels) : rate_(rate),channels_(channels) {
        while (size_*25<rate_) size_*=2;
        ring_.resize(size_*channels_);
        scratch_.resize(size_);
        window_.resize(size_);
        roots_.resize(size_/2);
        reversed_.resize(size_);
        power_.resize(size_/2+1);
        previous_.resize(power_.size());
        constexpr double pi=3.14159265358979323846;
        for (std::size_t i=0;i<size_;++i) {
            const auto w=.5-.5*std::cos(2*pi*i/size_);
            window_[i]=w;
            windowSum_+=w;
            windowEnergy_+=w*w;
            if (i<size_/2) roots_[i]=std::polar(1.0,-2*pi*i/size_);
            if (i) reversed_[i]=(reversed_[i/2]/2)+(i%2)*(size_/2);
        }
    }

    void Push(const float* pcm,std::vector<core::TaikoSpectrumFrame>& out) {
        for (unsigned c=0;c<channels_;++c)
            ring_[cursor_*channels_+c]=std::isfinite(pcm[c]) ? std::clamp(pcm[c],-1.f,1.f) : 0.f;
        cursor_=(cursor_+1)%size_;
        ++frames_;
        if (frames_*25>=(emitted_+1)*rate_) Emit(out);
    }
    void Finish(std::vector<core::TaikoSpectrumFrame>& out) {
        if (frames_!=lastFrame_) Emit(out);
    }

private:
    void Emit(std::vector<core::TaikoSpectrumFrame>& out) {
        std::fill(power_.begin(),power_.end(),0.0);
        for (unsigned c=0;c<channels_;++c) {
            for (std::size_t i=0;i<size_;++i)
                scratch_[reversed_[i]]=ring_[((cursor_+i)%size_)*channels_+c]*window_[i];
            for (std::size_t len=2;len<=size_;len*=2) {
                const auto half=len/2,step=size_/len;
                for (std::size_t start=0;start<size_;start+=len)
                    for (std::size_t j=0;j<half;++j) {
                        const auto u=scratch_[start+j];
                        const auto v=scratch_[start+j+half]*roots_[j*step];
                        scratch_[start+j]=u+v;
                        scratch_[start+j+half]=u-v;
                    }
            }
            for (std::size_t k=0;k<power_.size();++k) power_[k]+=std::norm(scratch_[k]);
        }
        std::array<double,6> bands{};
        double total=0,flux=0,fluxScale=0;
        // Skip DC in the texture descriptor; it is not an audible band.
        for (std::size_t k=1;k<power_.size();++k) {
            const double p=power_[k]*(k==size_/2 ? 1.0 : 2.0)/channels_;
            const double hz=static_cast<double>(k)*rate_/size_;
            const auto band=hz<100 ? 0 : hz<250 ? 1 : hz<500 ? 2 : hz<2000 ? 3 : hz<5000 ? 4 : 5;
            bands[band]+=p;
            total+=p;
            const double magnitude=std::log1p(32*std::sqrt(p)/windowSum_);
            flux+=std::max(0.0,magnitude-previous_[k]);
            fluxScale+=magnitude+previous_[k];
            previous_[k]=magnitude;
        }
        const auto byte=[](double value) {
            return static_cast<std::uint8_t>(std::lround(255*std::clamp(value,0.0,1.0)));
        };
        core::TaikoSpectrumFrame frame;
        if (total>0) for (std::size_t b=0;b<bands.size();++b) frame.bands[b]=byte(bands[b]/total);
        std::array<double,12> chroma{};
        for (std::size_t k=1;k+1<power_.size();++k) {
            const double hz=static_cast<double>(k)*rate_/size_;
            if (hz<200 || hz>5000) continue;
            const double left=power_[k-1], center=power_[k], right=power_[k+1];
            if (center<=left || center<=right) continue;
            // Parabolic interpolation in log power reduces FFT-bin pitch bias.
            const double l=std::log(std::max(left,1e-30));
            const double m=std::log(center), r=std::log(std::max(right,1e-30));
            const double offset=std::clamp(.5*(l-r)/(l-2*m+r),-.5,.5);
            const double midi=69+12*std::log2((k+offset)*rate_/size_/440.0);
            const auto note=static_cast<int>(std::floor(midi));
            const double fraction=midi-note;
            const double weight=2*(center-.5*(left+right))/channels_;
            chroma[(note%12+12)%12]+=weight*(1-fraction);
            chroma[((note+1)%12+12)%12]+=weight*fraction;
        }
        if (total>0) for (std::size_t c=0;c<chroma.size();++c)
            frame.chroma[c]=byte(chroma[c]/total);
        frame.level=byte(std::sqrt(total/(size_*windowEnergy_)));
        frame.flux=byte(fluxScale>0 ? flux/fluxScale : 0);
        out.push_back(frame);
        ++emitted_;
        lastFrame_=frames_;
    }

    unsigned rate_,channels_;
    std::size_t size_=16,cursor_=0;
    std::uint64_t frames_=0,emitted_=0,lastFrame_=0;
    double windowSum_=0,windowEnergy_=0;
    std::vector<float> ring_;
    std::vector<double> window_,power_,previous_;
    std::vector<std::complex<double>> scratch_,roots_;
    std::vector<std::size_t> reversed_;
};

} // namespace locus::app
