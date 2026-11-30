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
inline double SameFingerImpulse(double gap) noexcept {
    return 0.75*Pressure(gap,0.20,1.25);
}
inline double CoordinationImpulse(unsigned mask,unsigned previous,double dt) noexcept {
    const int keys=Bits(mask);
    const double speed=Pressure(dt,0.25,0.8);
    double impulse=keys==2?0.25+0.45*speed:0.0;
    if (previous && mask!=previous) impulse+=0.12*speed;
    if (previous && (keys==2 || Bits(previous)==2))
        impulse+=0.55*Pressure(dt,0.20,1.1)*Bits(mask&previous);
    return impulse;
}

} // namespace locus::core::input_strain
