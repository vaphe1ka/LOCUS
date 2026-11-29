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
