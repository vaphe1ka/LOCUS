#pragma once
#include "core/route.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace locus::core::taiko {

// Accent eligibility is intentionally conservative: a musical accent is
// still present in the source rhythm even if played on one physical key.
inline bool AccentEligible(bool strong,bool audio,std::int64_t before,
                           std::int64_t after,bool flow) noexcept {
    const auto gap=std::min(before,after);
    return (strong && gap>=(flow ? 160 : 150)) ||
        (!flow && audio && gap>=180);
}
inline constexpr std::int64_t accentRecoveryMs=300;

// Bounded, translation-invariant local route history. Durations are measured
// in milliseconds; at constant route speed they are proportional to length.
// Unlike the rating, this is a soft authoring preference for clear routes.
struct ReadingState {
    static constexpr std::size_t historySize=4;
    std::array<Heading,historySize> headings{};
    std::array<std::int64_t,historySize> durations{};
    std::size_t count=0;

    bool operator==(const ReadingState& other) const noexcept {
        return count==other.count && headings==other.headings && durations==other.durations;
    }

    double Add(Heading h,std::int64_t duration,bool pendulum) noexcept {
        if (duration<=0 || duration>1000) {
            count=0;
            headings={};
            durations={};
            return 0;
        }
        const Point end=Vector(h,duration);
        double cost=0;
        if (count && IsOppositeHeading(headings[0],h)) {
            const auto overlap=static_cast<double>(std::min(duration,durations[0]));
            cost+=(pendulum ? .35 : 1.6)*overlap/std::max(duration,durations[0]);
        }
        Point near{};
        std::int64_t elapsed=0;
        for (std::size_t j=0;j<count;++j) {
            const Point far=Sub(near,Vector(headings[j],durations[j]));
            elapsed+=durations[j];
            if (elapsed>1200) break;
            if (j) {
                const double tolerance=std::min(35.0,.22*std::min(duration,durations[j]));
                const double distance=SegmentDistance({},end,far,near);
                if (distance<tolerance)
                    cost+=(pendulum ? .20 : 1.1)*(1-distance/tolerance);
            }
            near=far;
        }
        for (std::size_t j=historySize-1;j>0;--j) {
            headings[j]=headings[j-1];
            durations[j]=durations[j-1];
        }
        headings[0]=h;
        durations[0]=duration;
        count=std::min(count+1,historySize);
        return cost;
    }

private:
    struct Point { double x=0,y=0; };
    static Point Vector(Heading h,std::int64_t duration) noexcept {
        const auto mask=HeadingArrowMask(h);
        const double length=duration*(IsDiagonal(h) ? .7071067811865475 : 1.0);
        return {length*(int(bool(mask&2))-int(bool(mask&8))),
                length*(int(bool(mask&4))-int(bool(mask&1)))};
    }
    static Point Sub(Point a,Point b) noexcept { return {a.x-b.x,a.y-b.y}; }
    static double Dot(Point a,Point b) noexcept { return a.x*b.x+a.y*b.y; }
    static double Cross(Point a,Point b) noexcept { return a.x*b.y-a.y*b.x; }
    static double PointDistance(Point p,Point a,Point b) noexcept {
        const Point d=Sub(b,a), ap=Sub(p,a);
        const double t=std::clamp(Dot(ap,d)/Dot(d,d),0.0,1.0);
        return std::hypot(ap.x-t*d.x,ap.y-t*d.y);
    }
    static double SegmentDistance(Point a,Point b,Point c,Point d) noexcept {
        const Point ab=Sub(b,a),cd=Sub(d,c),ac=Sub(c,a);
        const double det=Cross(ab,cd);
        if (std::abs(det)>1e-9) {
            const double t=Cross(ac,cd)/det,u=Cross(ac,ab)/det;
            if (t>=0 && t<=1 && u>=0 && u<=1) return 0;
        }
        return std::min({PointDistance(a,c,d),PointDistance(b,c,d),
                         PointDistance(c,a,b),PointDistance(d,a,b)});
    }
};

} // namespace locus::core::taiko
