#pragma once
#include <algorithm>
#include <array>
#include <cstddef>

namespace locus::core::taiko {

// Compare a possible seam to its immediate neighbours in the source rhythm.
// The ratio is tempo-independent and bounded; a uniform stream is neutral.
inline double PhraseBoundaryEvidence(double before,double gap,double after,bool splitsDoublet) {
    const double local=.5*(before+after);
    return 2.*(gap-local)/std::max(1.,gap+local)-(splitsDoublet ? 2. : 0.);
}

// Candidate budget, not a rule about which patterns are playable.
// Retain one balanced split and one strongest locally supported split.
// The caller compares them with the unsplit phrase using the full objective.
template<class Score>
std::array<std::size_t,2> CompositionCuts(std::size_t size,Score score) {
    constexpr std::size_t minCell=3;
    if (size<2*minCell) return {};
    const auto middle=size/2;
    auto best=middle;
    double bestScore=score(middle);
    for (std::size_t cut=minCell;cut<=size-minCell;++cut) {
        if (cut==middle) continue;
        const double value=score(cut);
        if (value>bestScore) { best=cut; bestScore=value; }
    }
    return {best,best==middle ? 0 : middle};
}

} // namespace locus::core::taiko
