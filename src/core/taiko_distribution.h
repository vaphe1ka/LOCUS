#pragma once
#include "core/route.h"
#include "core/taiko_weights.h"
#include <array>

namespace locus::core::taiko {

// These are observed events, not the name of the phrase generator.
// A note can belong to several events, including across phrase boundaries.
enum class PatternEvent { Diagonal, Jack, Reversal, Trill, Anchor, Stream };
static_assert(static_cast<int>(PatternEvent::Stream)+1==TaikoWeights::rateCount);
constexpr unsigned EventBit(PatternEvent event) noexcept {
    return 1u<<static_cast<unsigned>(event);
}

struct PatternHistory {
    std::array<Heading,3> previous{};
    std::size_t count=0;
    unsigned violations=0;

    unsigned Events(Heading current) const noexcept {
        unsigned mask=IsDiagonal(current) ? EventBit(PatternEvent::Diagonal) : 0;
        if (count) {
            if (current==previous[0]) mask|=EventBit(PatternEvent::Jack);
            if (IsOppositeHeading(previous[0],current)) mask|=EventBit(PatternEvent::Reversal);
        }
        if (count>=3) {
            const auto a=previous[2],b=previous[1],c=previous[0],d=current;
            // Four consecutive headings, so a short ABA opening is not
            // automatically called both a trill and an anchor.
            if (a==c && b==d && a!=b)
                mask|=EventBit(PatternEvent::Trill);
            else if ((a==c && a!=b && a!=d && b!=d) ||
                     (b==d && b!=a && b!=c && a!=c))
                mask|=EventBit(PatternEvent::Anchor);
            if (!IsDiagonal(a) && !IsDiagonal(b) && !IsDiagonal(c) && !IsDiagonal(d) &&
                a!=b && a!=c && a!=d && b!=c && b!=d && c!=d)
                mask|=EventBit(PatternEvent::Stream);
        }
        return mask;
    }
    void Push(Heading h) noexcept {
        previous[2]=previous[1];
        previous[1]=previous[0];
        previous[0]=h;
        count=std::min(count+1,previous.size());
    }
    double Add(Heading h,const TaikoWeights& weights) noexcept {
        const auto mask=Events(h);
        Push(h);
        double cost=0;
        for (int i=0;i<TaikoWeights::rateCount;++i)
            if (mask&(1u<<i)) {
                cost+=weights.EventCost(i);
                violations+=bool(weights.ForbiddenEvents()&(1u<<i));
            }
        return cost;
    }
    bool operator==(const PatternHistory& o) const noexcept {
        return count==o.count && previous==o.previous;
    }
};

inline bool AllowsDiagonal(const TaikoWeights& w,double salience) noexcept {
    const auto rate=w.Value(TaikoWeight::RateDiagonals);
    // Higher occurrence preference can introduce chords without an accent;
    // a forbidden chord cannot be introduced by even a strong source hit.
    return rate>0. && (rate>1. || salience>0.);
}

} // namespace locus::core::taiko
