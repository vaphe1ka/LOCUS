#pragma once
#include <cmath>

namespace locus::core::input_strain {

// Shared physical primitives. Gap arguments are elapsed real seconds.
// Keep these independent of chart geometry and device-specific bindings.
inline int Bits(unsigned mask) noexcept {
    int bits=0;
    for (;mask;mask&=mask-1) ++bits;
    return bits;
}
// Bounded at zero gap, tends to zero during recovery. Infinity is the
// absent-history sentinel and produces no interval pressure.
inline double Pressure(double gap,double reference,double exponent) noexcept {
    return std::pow(reference/(gap+0.04),exponent);
}
// Smooth confidence of recent rhythm evidence. A long pause gradually
// disconnects the neighbouring patterns rather than resetting at one time.
inline double RhythmMemory(double gap) noexcept {
    constexpr double memoryTime=1.5;
    const double ratio=gap/memoryTime;
    const double cube=ratio*ratio*ratio;
    return 1.0/(1.0+cube*cube);
}

// Smooth positive load above a reserve, normalized to zero at rest.
// Reserve and width are response scales, not a minimum required density.
inline double ReserveLoad(double value,double reserve,double width) noexcept {
    const double excess=value-reserve;
    const double origin=std::sqrt(reserve*reserve+width*width)-reserve;
    return .5*(excess+std::sqrt(excess*excess+width*width)-origin);
}

inline double RatingFingerImpulse(double gap) noexcept {
    return 0.75*Pressure(gap,0.20,1.25);
}
inline double RatingCoordinationImpulse(unsigned mask,unsigned previous,double dt) noexcept {
    const int keys=Bits(mask);
    const double speed=Pressure(dt,0.25,0.8);
    double impulse=keys==2?0.25+0.45*speed:0.0;
    if (previous && mask!=previous) impulse+=0.12*speed;
    if (previous && (keys==2 || Bits(previous)==2))
        impulse+=0.55*Pressure(dt,0.20,1.1)*Bits(mask&previous);
    return impulse;
}

// Conversion uses its own established pattern-selection cost scale.
// Rating calibration must not silently retune the Pattern generator.
inline double SameFingerImpulse(double gap) noexcept {
    return 0.65*std::pow(0.125/(gap+0.025),1.2);
}
inline double CoordinationImpulse(unsigned mask,unsigned previous,double dt) noexcept {
    const int keys=Bits(mask);
    double impulse=keys==2 ? 0.85 : 0.0;
    if (previous) {
        const int reused=Bits(mask&previous);
        const bool chord=keys==2 || Bits(previous)==2;
        impulse+=0.08*Bits(mask^previous);
        if (chord && reused>0)
            impulse+=(0.40+0.32*reused)*(0.12/(dt+0.025));
    }
    return impulse;
}

} // namespace locus::core::input_strain
