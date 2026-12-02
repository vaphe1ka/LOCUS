#pragma once
#include "core/route.h"
#include "core/taiko_weights.h"
#include "core/input_strain_primitives.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace locus::core::taiko {

// Comfort preference relative to musical rewards and motif inheritance.
// Applied to the complete input/reading cost in every search stage.
inline constexpr double kPlayabilityWeight=TaikoWeights::Default(TaikoWeight::Comfort);

// Musical evidence is a reward, not a compulsory chord or a timing gate.
inline double AccentReward(bool strong,double attack,double median,bool flow) noexcept {
    return (strong ? TaikoWeights::Default(TaikoWeight::StrongHits) : 0.0)+
        (flow ? 0.0 : TaikoWeights::Default(TaikoWeight::AudioAttacks)*std::max(0.0,attack-median));
}

// A modest tie-break between adjacent big hits. The source beat and bar
// phases run from the timing marker, including before time zero. No timing
// is snapped and a metrical position alone never creates an accent.
inline double MetricalAccent(double beat,int meter,double neighbourBeats) noexcept {
    const auto pulse=[](double phase) {return 1.-2.*std::abs(phase-std::round(phase));};
    return pulse(beat)*(.75+.25*pulse(beat/meter))/(1.+neighbourBeats);
}

// All gaps below are seconds. The time constants set continuous cost
// scales, never minimum permissible intervals.
inline double ReadingTransition(unsigned previous,unsigned current,double gap,
                                const TaikoWeights& w=kDefaultTaikoWeights) noexcept {
    if (!previous || !current) return 0.0;
    const unsigned opposite=((previous<<2)|(previous>>2))&15u;
    const double urgency=.125/(gap+.025);
    const bool diagonal=input_strain::Bits(current)==2;
    if (previous==current) return urgency*w.Value(diagonal ? TaikoWeight::DiagonalJacks : TaikoWeight::Jacks);
    if (opposite==current) return urgency*w.Value(diagonal ? TaikoWeight::DiagonalReversals : TaikoWeight::Reversals);
    // Other turns have a smaller perceptual cost; changing chord state
    // or sharing a key can still matter to the input model independently.
    return urgency*((diagonal || input_strain::Bits(previous)==2) ? .35 : .12);
}

inline double ChordContext(double before,double after) noexcept {
    // This is preparation cost, not a second estimate of finger reuse.
    // The actual pressed masks already contribute retrigger and recovery.
    return input_strain::SameFingerImpulse(before)+input_strain::SameFingerImpulse(after);
}

// Local mean gap is a continuous density signal, not a difficulty tier.
// Half-response at the characteristic preparation time; no minimum NPS
// and no saturation breakpoint. The compact beat pulse identifies actual
// metrical candidates without making every offbeat hit a chord candidate.
inline double DenseBeatAccent(double meanGap,double beat,int meter) noexcept {
    if (!(meanGap>0.) || meter<=0) return 0.;
    constexpr double preparationTime=.18;
    const double ratio=meanGap/preparationTime;
    const double squared=ratio*ratio;
    const double density=1./(1.+squared*squared);
    const auto pulse=[](double phase) {
        const double distance=std::min(1.,std::abs(phase-std::round(phase))/.08);
        const double remaining=1.-distance;
        return remaining*remaining*(1.+2.*distance);
    };
    return density*pulse(beat)*(6.5+1.5*pulse(beat/meter));
}

// Diminishing benefit of inferred (not source-authored) accents as recent
// coordination demand builds. This uses the same recovery state as input
// cost, so no additional history, quota or rate-dependent branch is needed.
inline double InferredAccentPenalty(double inferredExcess,double recovered) noexcept {
    return inferredExcess*recovered/(1.+recovered);
}

// A recurring metrical accent is stronger musical evidence than an
// isolated inference. Only the common inferred component receives this
// bonus; authored strong/audio accents already have their own objective.
// Confidence grows continuously with supporting observations and is zero
// for an isolated motif. No density tier or compulsory chord count.
inline double SharedAccentEvidence(double meanInferred,std::size_t occurrences,
                                   double support,double motifWeight) noexcept {
    if (occurrences<2 || !(meanInferred>0.) || !(support>0.) || !(motifWeight>0.))
        return 0.;
    const double confidence=1.-1./static_cast<double>(occurrences);
    return meanInferred*confidence*support*motifWeight;
}

// Absolute deviation above the best distribution possible for this total.
// A single extra press from a musical accent can be perfectly balanced
// even when the number of physical presses is not divisible by four.
inline double ExcessKeyImbalance(const std::array<int,4>& presses) noexcept {
    const int total=presses[0]+presses[1]+presses[2]+presses[3];
    const double mean=total*.25;
    const int remainder=total%4;
    const double unavoidable=.5*remainder*(4-remainder);
    double deviation=0;
    for (int count:presses) deviation+=std::abs(count-mean);
    return deviation-unavoidable;
}

// Short-term coordination in Musical. Only performed gestures contribute.
// A fresh hand can play a single accent at its ordinary cost. Another chord
// or shared-finger retrigger soon afterwards carries the residual demand.
struct CoordinationHistory {
    double load=0;
    double Recovered(double gap) const noexcept { return load*std::exp(-gap/.55); }

    double Add(unsigned previous,unsigned current,double gap) noexcept {
        // Exponential recovery composes across intervening single taps.
        const double recovered=Recovered(gap);
        const double chord=input_strain::Bits(current)==2 ? 1.0 : 0.0;
        const double reused=input_strain::Bits(current&previous);
        const double retrigger=reused*.125/(gap+.125);
        const double demand=chord+retrigger;
        load=recovered+demand;
        return demand*recovered;
    }
};

// Bounded local geometry in constant-speed route units (seconds of travel).
// A nearby segment is evidence of clutter, not a forbidden route shape.
struct ReadingState {
    static constexpr std::size_t historySize=8;
    std::array<Heading,historySize> headings{};
    std::array<std::int64_t,historySize> durations{};
    std::size_t count=0;

    bool operator==(const ReadingState& other) const noexcept {
        return count==other.count && headings==other.headings && durations==other.durations;
    }

    double Add(Heading h,std::int64_t outgoingMs,const TaikoWeights& w=kDefaultTaikoWeights) noexcept {
        const double duration=outgoingMs/1000.0;
        double predictability=0;
        // Discount only an actually repeated heading/rhythm sequence, not
        // the name of the gesture. At least two cycles must be observable.
        for (std::size_t period=2;period<=4;++period) {
            if (count<2*period-1 || headings[period-1]!=h) continue;
            double similarity=1;
            for (std::size_t j=0;j<period-1;++j) {
                if (headings[j]!=headings[j+period]) { similarity=0; break; }
                const auto a=static_cast<double>(durations[j]);
                const auto b=static_cast<double>(durations[j+period]);
                similarity*=std::min(a,b)/std::max(a,b);
            }
            if (outgoingMs>0)
                similarity*=std::min(outgoingMs,durations[period-1])/
                    static_cast<double>(std::max(outgoingMs,durations[period-1]));
            predictability=std::max(predictability,similarity);
        }
        const double transition=count ? ReadingTransition(HeadingArrowMask(headings[0]),
            HeadingArrowMask(h),durations[0]/1000.0,w) : 0;
        double clutter=0;
        if (duration>0) {
            const Point end=Vector(h,duration);
            Point near{};
            double elapsed=0;
            for (std::size_t j=0;j<count;++j) {
                const double length=durations[j]/1000.0;
                const Point far=Sub(near,Vector(headings[j],length));
                elapsed+=length;
                // The immediate incoming segment is handled by transition
                // (including reversal). Avoid counting its joint twice.
                if (j) {
                    const double scale=.045+.15*std::min(duration,length);
                    const auto proximity=[scale](double squared) {
                        return 1.0/(1.0+squared/(scale*scale));
                    };
                    const double crossing=proximity(SegmentDistanceSquared({},end,far,near));
                    const double coverage=(proximity(PointDistanceSquared(Mul(end,.25),far,near))+
                        proximity(PointDistanceSquared(Mul(end,.5),far,near))+
                        proximity(PointDistanceSquared(Mul(end,.75),far,near)))/3.0;
                    // A single corner contact is less obscuring than two
                    // segments sharing their interiors. Older history
                    // recedes smoothly even across pauses.
                    const double memory=1.0/(1.0+elapsed/.6);
                    clutter+=memory*memory*(.25*crossing+.75*coverage);
                }
                near=far;
            }
            for (std::size_t j=historySize-1;j>0;--j) {
                headings[j]=headings[j-1];
                durations[j]=durations[j-1];
            }
            headings[0]=h;
            durations[0]=outgoingMs;
            count=std::min(count+1,historySize);
        }
        // Predictability helps both sources of ambiguity, but cannot erase
        // either. Clutter saturates so it cannot dominate the whole score.
        const double geometry=w.Value(TaikoWeight::Overlap)*clutter/(1.0+clutter);
        return (transition+geometry)*(1.0-.4*predictability);
    }

private:
    struct Point { double x=0,y=0; };
    static Point Vector(Heading h,double duration) noexcept {
        const auto mask=HeadingArrowMask(h);
        const double length=duration*(IsDiagonal(h) ? .7071067811865475 : 1.0);
        return {length*(int(bool(mask&2))-int(bool(mask&8))),
                length*(int(bool(mask&4))-int(bool(mask&1)))};
    }
    static Point Mul(Point a,double s) noexcept { return {a.x*s,a.y*s}; }
    static Point Sub(Point a,Point b) noexcept { return {a.x-b.x,a.y-b.y}; }
    static double Dot(Point a,Point b) noexcept { return a.x*b.x+a.y*b.y; }
    static double Cross(Point a,Point b) noexcept { return a.x*b.y-a.y*b.x; }
    static double PointDistanceSquared(Point p,Point a,Point b) noexcept {
        const Point d=Sub(b,a),ap=Sub(p,a);
        const double norm=Dot(d,d);
        const double t=norm>0 ? std::clamp(Dot(ap,d)/norm,0.0,1.0) : 0.0;
        const Point delta=Sub(ap,Mul(d,t));
        return Dot(delta,delta);
    }
    static double SegmentDistanceSquared(Point a,Point b,Point c,Point d) noexcept {
        const Point ab=Sub(b,a),cd=Sub(d,c),ac=Sub(c,a);
        const double det=Cross(ab,cd);
        if (std::abs(det)>1e-12) {
            const double t=Cross(ac,cd)/det,u=Cross(ac,ab)/det;
            if (t>=0 && t<=1 && u>=0 && u<=1) return 0;
        }
        return std::min({PointDistanceSquared(a,c,d),PointDistanceSquared(b,c,d),
                         PointDistanceSquared(c,a,b),PointDistanceSquared(d,a,b)});
    }
};

} // namespace locus::core::taiko
