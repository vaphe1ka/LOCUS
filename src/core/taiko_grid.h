#pragma once
#include <algorithm>
#include <cmath>

namespace locus::core::taiko {
// Identify conventional binary and triplet snaps in source-beat units.
// Prefer the coarsest matching subdivision; integer osu! timestamps can
// differ from the ideal grid by about a millisecond.
inline bool BinarySnap(double ms, double beatMs, double& snappedMs) {
    constexpr int divisions[] = {1,2,3,4,6,8,12,16,24,32};
    const double tolerance = std::min(1.1, beatMs / 64.0);
    for (const int d : divisions) {
        const double step = beatMs / d;
        const double nearest = std::round(ms / step) * step;
        if (std::abs(ms-nearest) <= tolerance) {
            if ((d & (d-1)) != 0) return false;
            snappedMs = nearest;
            return true;
        }
    }
    return false;
}

} // namespace locus::core::taiko
