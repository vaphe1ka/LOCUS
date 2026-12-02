#include "app/path_mesh.h"

#include "app/visual_style.h"

#include <algorithm>
#include <cmath>
#include <vector>
#include <utility>

namespace locus::app {
namespace {

using PathSample=PathRibbonWorkspace::Sample;

struct Direction {
    double x = 1.0;
    double y = 0.0;
};

Direction UnitDirection(core::GridPoint a, core::GridPoint b) {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double len = std::hypot(dx, dy);
    return len > 1e-12 ? Direction{dx / len, dy / len} : Direction{};
}

Direction Normal(Direction direction) {
    return {-direction.y, direction.x};
}

double Dot(Direction a, Direction b) {
    return a.x * b.x + a.y * b.y;
}

double Cross(Direction a,Direction b) {
    return a.x*b.y-a.y*b.x;
}

// Share the existing visible-window broad phase for bridges and local
// collinear separation. The lane budget is in draw units, not chart units.
double LaneSpacing(RouteCanvas canvas,const Skin& skin,int ticksPerBeat) {
    return std::min(0.75*skin.pathWidth*std::max(1.0f,skin.outlineScale),
                    0.075*canvas.step*std::max(1,ticksPerBeat));
}

double SmoothUnit(double value) {
    const double t=std::clamp(value,0.0,1.0);
    return t*t*(3.0-2.0*t);
}

// A bridge is an alpha cut in the farther traversal. Collinear intervals
// instead produce render-only lane envelopes anchored to real endpoints.
void PrepareBridgeGaps(const RoutePreviewFrame& preview,RouteCanvas canvas,
                       const Skin& skin,PathRibbonWorkspace& workspace) {
    auto& bounds=workspace.crossingBounds;
    auto& gaps=workspace.bridgeGaps;
    const auto& spans=preview.spans;
    if (spans.size()<2 || skin.pathOpacity<=0.0f) return;
    auto& lanes=workspace.overlapLanes;
    const double spacing=LaneSpacing(canvas,skin,preview.ticksPerBeat);
    bounds.reserve(spans.size());
    for (std::size_t i=0;i<spans.size();++i) {
        const auto& s=spans[i];
        bounds.push_back({i,std::min(s.from.x,s.to.x),std::max(s.from.x,s.to.x),
            std::min(s.from.y,s.to.y),std::max(s.from.y,s.to.y)});
    }
    // Sweep the longer axis of the current window to reject disjoint
    // spans before the exact intersection calculation.
    double minX=bounds.front().minX,maxX=bounds.front().maxX;
    double minY=bounds.front().minY,maxY=bounds.front().maxY;
    for (const auto& a:bounds) {
        minX=std::min(minX,a.minX); maxX=std::max(maxX,a.maxX);
        minY=std::min(minY,a.minY); maxY=std::max(maxY,a.maxY);
    }
    const bool xAxis=maxX-minX>=maxY-minY;
    const auto low=[xAxis](const auto& a){return xAxis?a.minX:a.minY;};
    const auto high=[xAxis](const auto& a){return xAxis?a.maxX:a.maxY;};
    std::sort(bounds.begin(),bounds.end(),[&](const auto& a,const auto& b){
        return low(a)<low(b);
    });
    const auto proximity=[&](double at){
        return ScoredPathOpacity(preview.FadeAhead(at),preview.horizonSeconds,skin.fadePower);
    };
    const auto width=[&](double at){
        const float p=preview.outroTail?ScoredPathOpacity(preview.WidthAhead(at),
            preview.horizonSeconds,skin.fadePower):proximity(at);
        return ScoredPathWidthFromOpacity(p,skin.pathWidth)*std::max(1.0f,skin.outlineScale);
    };
    for (std::size_t i=0;i<bounds.size();++i) {
        const auto& a=bounds[i];
        for (std::size_t j=i+1;j<bounds.size() && low(bounds[j])<=high(a);++j) {
            const auto& b=bounds[j];
            if (a.maxX<b.minX || b.maxX<a.minX || a.maxY<b.minY || b.maxY<a.minY)
                continue;
            const auto overIndex=std::min(a.index,b.index);
            const auto underIndex=std::max(a.index,b.index);
            const auto& over=spans[overIndex];
            const auto& under=spans[underIndex];
            const Direction r{over.to.x-over.from.x,over.to.y-over.from.y};
            const Direction s{under.to.x-under.from.x,under.to.y-under.from.y};
            const double rLen=std::hypot(r.x,r.y),sLen=std::hypot(s.x,s.y);
            if (rLen<=1e-10 || sLen<=1e-10) continue;
            const double det=Cross(r,s),sine=std::abs(det)/(rLen*sLen);
            if (sine<1e-6) {
                if (preview.outroTail || spacing<=0.0) continue;
                // Parallel but displaced lines are not retraces. The
                // tolerance only absorbs accumulated floating point error.
                const Direction delta{over.from.x-under.from.x,over.from.y-under.from.y};
                if (std::abs(Cross(delta,s))/sLen>1e-6 ||
                    std::abs(Cross({over.to.x-under.from.x,over.to.y-under.from.y},s))/sLen>1e-6)
                    continue;
                const double a=Dot(delta,s)/(sLen*sLen);
                const double b=a+Dot(r,s)/(sLen*sLen);
                const double lo=std::max(0.0,std::min(a,b));
                const double hi=std::min(1.0,std::max(a,b));
                const double duration=under.toSeconds-under.fromSeconds;
                if (hi-lo<=1e-9 || duration<=0.0 ||
                    over.toSeconds<=over.fromSeconds) continue;
                const auto earlierAt=[&](double v) {
                    return over.fromSeconds+(over.toSeconds-over.fromSeconds)*
                        std::clamp((v-a)/(b-a),0.0,1.0);
                };
                // Long, gentle transitions keep short overlaps almost
                // unshifted, without a hard length threshold or a pop as
                // the live playhead clips the earlier interval.
                const double feather=8.0*spacing/(sLen*canvas.step)*duration;
                lanes.push_back({underIndex,under.fromSeconds+duration*lo,
                    under.fromSeconds+duration*hi,feather,earlierAt(lo),earlierAt(hi)});
                continue;
            }
            if (underIndex-overIndex<2) continue;
            const Direction d{under.from.x-over.from.x,under.from.y-over.from.y};
            const double u=Cross(d,s)/det,v=Cross(d,r)/det;
            if (u<=0.0 || u>=1.0 || v<=0.0 || v>=1.0) continue;
            const double overTime=over.fromSeconds+(over.toSeconds-over.fromSeconds)*u;
            const double duration=under.toSeconds-under.fromSeconds;
            if (duration<=0.0) continue;
            const double underTime=under.fromSeconds+duration*v;
            const float p=proximity(overTime)*skin.pathOpacity*
                ModVisibility(preview,preview.FadeAhead(overTime));
            if (p<=0.0005f || proximity(underTime)<=0.0005f) continue;
            // Width and crossing angle determine clearance, with a small
            // feather. Fade near endpoints instead of cutting real turns.
            const double cosine=std::abs(Dot(r,s)/(rLen*sLen));
            const double innerPx=(width(overTime)*0.5+width(underTime)*0.5*cosine+2.0)/sine;
            const double outerPx=innerPx+2.0;
            const double rPx=rLen*canvas.step,sPx=sLen*canvas.step;
            const double endpoint=std::min({u*rPx,(1.0-u)*rPx,v*sPx,(1.0-v)*sPx});
            const float strength=static_cast<float>(std::clamp(endpoint/outerPx,0.0,1.0))*
                std::min(1.0f,p*2.0f);
            if (strength<=0.0005f) continue;
            const double outer=std::min(outerPx/sPx,std::min(v,1.0-v))*duration;
            const double inner=outer*innerPx/outerPx;
            if (outer<=inner) continue;
            gaps.push_back({underIndex,underTime,inner,outer,strength});
        }
    }
    std::sort(lanes.begin(),lanes.end(),[](const auto& a,const auto& b){
        return a.span<b.span || (a.span==b.span && a.begin<b.begin);
    });
    std::sort(gaps.begin(),gaps.end(),[](const auto& a,const auto& b){
        return a.span<b.span || (a.span==b.span && a.center<b.center);
    });
}

float BridgeVisibility(const PathRibbonWorkspace::BridgeGap& gap,double at) {
    const double d=std::abs(at-gap.center);
    if (d>=gap.outer) return 1.0f;
    const double t=std::clamp((d-gap.inner)/(gap.outer-gap.inner),0.0,1.0);
    return 1.0f-gap.strength*static_cast<float>(1.0-t);
}

PathRibbonRow MakeRow(const PathSample& sample, RouteCanvas canvas,
                      Direction normal, double miter, bool startsRun) {
    return {
        canvas.Position(sample.position),
        {static_cast<float>(normal.x * sample.halfWidth * miter),
         static_cast<float>(normal.y * sample.halfWidth * miter)},
        sample.opacity, sample.tick, startsRun, sample.halfWidth
    };
}

void MakeRows(const std::vector<PathSample>& samples,
              RouteCanvas canvas,std::vector<PathRibbonRow>& rows) {
    rows.clear();
    if (samples.size() < 2) return;
    // At most two rows per sample (reverse/bevel), no growth mid-build.
    rows.reserve(samples.size()*2);
    constexpr double kReverseDot = -0.9999;
    constexpr double kMiterLimit = 2.75; // Covers a 135-degree turn (2.613).
    Direction next=UnitDirection(samples[0].position,samples[1].position);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const Direction previous=next;
        if (i>0 && i+1<samples.size())
            next=UnitDirection(samples[i].position,samples[i+1].position);
        const Direction prevNormal = Normal(previous);
        const Direction nextNormal = Normal(next);

        if (i == 0 || i + 1 == samples.size()) {
            rows.push_back(MakeRow(samples[i], canvas,
                                   i == 0 ? nextNormal : prevNormal,
                                   1.0, i == 0));
            continue;
        }

        const double alignment = Dot(previous, next);
        if (alignment < kReverseDot) {
            // A 180-degree U-turn cannot form a finite miter. End the
            // preceding strip and start another at the identical junction,
            // retaining the user-authored overlapping trajectory.
            rows.push_back(MakeRow(samples[i], canvas, prevNormal, 1.0, false));
            rows.push_back(MakeRow(samples[i], canvas, nextNormal, 1.0, true));
            continue;
        }

        // Both sides of each joined corner use the same transformed normal.
        // This eliminates the independent-quad cracks of DrawLineEx.
        const Direction sum{prevNormal.x + nextNormal.x,
                            prevNormal.y + nextNormal.y};
        const double length = std::hypot(sum.x, sum.y);
        const Direction bisector{sum.x / length, sum.y / length};
        const double cosine = Dot(bisector, nextNormal);
        const double miter = 1.0 / cosine;
        if (!std::isfinite(miter) || miter > kMiterLimit) {
            // Unexpected extremely acute geometry: bevel instead of a
            // potentially unbounded spike; the intermediate rows still
            // meet at the exact same path junction.
            rows.push_back(MakeRow(samples[i], canvas, prevNormal, 1.0, false));
            rows.push_back(MakeRow(samples[i], canvas, nextNormal, 1.0, false));
        } else {
            rows.push_back(MakeRow(samples[i], canvas, bisector, miter, false));
        }
    }
}

} // namespace

std::vector<PathRibbonRow> BuildScoredPathRibbon(
    const core::Chart& chart, double fractionalTick,
    RouteCanvas canvas, const Skin& skin) {
    std::vector<PathRibbonRow> rows;
    if (chart.lengthBeats <= chart.firstBeat ||
        !std::isfinite(fractionalTick) ||
        !std::isfinite(canvas.step) || canvas.step <= 0.0f ||
        !std::isfinite(skin.lookaheadMs) || skin.lookaheadMs <= 0.0f)
        return rows;

    const double tick = std::clamp(
        fractionalTick, static_cast<double>(chart.firstBeat),
        static_cast<double>(chart.lengthBeats));
    const double horizon = ScoredPreviewTicks(
        skin.lookaheadMs, chart.bpm, chart.ticksPerBeat);
    const double lastTime = std::min(
        static_cast<double>(chart.lengthBeats), tick + horizon);
    if (!std::isfinite(horizon) || horizon <= 0.0 || lastTime <= tick)
        return rows;

    const int first = static_cast<int>(std::floor(tick));
    const int last = std::min(chart.lengthBeats - 1,
                              static_cast<int>(std::ceil(lastTime)) - 1);
    if (first > last) return rows;

    const auto steps = core::SampleRouteWindow(chart, first, last);
    const int slices = std::max(1, kScoredPathSlices / chart.ticksPerBeat);
    std::vector<PathSample> samples;
    samples.reserve(static_cast<std::size_t>(last - first + 1) *
                    static_cast<std::size_t>(slices) + 1);
    for (int target = first; target <= last; ++target) {
        const double begin = std::max(tick, static_cast<double>(target));
        const double end = std::min(lastTime, static_cast<double>(target + 1));
        if (end <= begin) continue;
        const auto& step = steps[static_cast<std::size_t>(target - first)];
        for (int part = 0; part <= slices; ++part) {
            const double time = begin + (end - begin) * part / slices;
            // Consecutive ticks must use ONE shared vertex. Ignore tiny
            // duplicate times near floating-point boundaries as well.
            if (!samples.empty() && time - samples.back().tick <= 1e-10)
                continue;
            const double progress = time - target;
            const core::GridPoint point{
                step.from.x + (step.to.x - step.from.x) * progress,
                step.from.y + (step.to.y - step.from.y) * progress};
            const double ahead = time - tick;
            const float proximity=ScoredPathOpacity(ahead,horizon,skin.fadePower);
            const float opacity=proximity*skin.pathOpacity;
            const float halfWidth=ScoredPathWidthFromOpacity(proximity,skin.pathWidth)*0.5f;
            samples.push_back({point, time, halfWidth, opacity});
        }
    }
    MakeRows(samples,canvas,rows);
    return rows;
}

// Gameplay-only sampling: authored exact times are the segment boundaries.
// The renderer never rounds a song timestamp back onto the editing grid.
void PrepareScoredPathRibbon(const RoutePreviewFrame& preview,
        RouteCanvas canvas,const Skin& skin,PathRibbonWorkspace& workspace) {
    auto& samples=workspace.samples;
    samples.clear();
    workspace.rows.clear();
    workspace.crossingBounds.clear();
    workspace.bridgeGaps.clear();
    workspace.overlapLanes.clear();
    workspace.sampleTimes.clear();
    if (!preview.ready || !std::isfinite(canvas.step) ||
        canvas.step <= 0.0f || !std::isfinite(preview.horizonSeconds) ||
        preview.horizonSeconds <= 0.0) return;
    const double horizon=preview.horizonSeconds;
    const auto& spans=preview.spans;
    if (spans.empty()) return;
    samples.reserve(spans.size()*2+33);
    PrepareBridgeGaps(preview,canvas,skin,workspace);
    const auto& gaps=workspace.bridgeGaps;
    const auto& lanes=workspace.overlapLanes;
    const double spacing=LaneSpacing(canvas,skin,preview.ticksPerBeat);
    std::size_t gapEnd=0,laneEnd=0;
    for (std::size_t index=0;index<spans.size();++index) {
        const auto& span=spans[index];
        const double duration=span.toSeconds-span.fromSeconds;
        if (duration<=0.0) continue;
        const int slices=std::max(1,static_cast<int>(
            std::ceil(duration*kScoredPathSlices/horizon)));
        const auto gapBegin=gapEnd;
        while (gapEnd<gaps.size() && gaps[gapEnd].span==index) ++gapEnd;
        const auto laneBegin=laneEnd;
        while (laneEnd<lanes.size() && lanes[laneEnd].span==index) ++laneEnd;
        Direction axis=UnitDirection(span.from,span.to);
        // Canonical side, independent of heading: a U-turn must not
        // change which side a retrace occupies.
        if (axis.x < -1e-8 || (std::abs(axis.x)<=1e-8 && axis.y<0.0))
            axis={-axis.x,-axis.y};
        const Direction normal=Normal(axis);
        const auto sampleAt=[&](double at) {
            const double fraction=std::clamp((at-span.fromSeconds)/duration,0.0,1.0);
            if (!samples.empty() && at-samples.back().tick<=1e-10) return;
            core::GridPoint position{
                span.from.x + (span.to.x - span.from.x) * fraction,
                span.from.y + (span.to.y - span.from.y) * fraction};
            const double ahead = preview.FadeAhead(at);
            const float proximity=ScoredPathOpacity(ahead,horizon,skin.fadePower);
            float bridge=1.0f;
            for (auto k=gapBegin;k<gapEnd;++k)
                bridge=std::min(bridge,BridgeVisibility(gaps[k],at));
            double depth=0.0;
            for (auto k=laneBegin;k<laneEnd && depth<3.0;++k) {
                const auto& lane=lanes[k];
                if (at<=lane.begin || at>=lane.end) continue;
                const double envelope=SmoothUnit(std::min(at-lane.begin,lane.end-at)/lane.feather);
                const double f=(at-lane.begin)/(lane.end-lane.begin);
                const double earlier=lane.earlierBegin+(lane.earlierEnd-lane.earlierBegin)*f;
                const double earlierAhead=preview.FadeAhead(earlier);
                const double visibility=ScoredPathOpacity(earlierAhead,horizon,skin.fadePower)*
                    skin.pathOpacity*ModVisibility(preview,earlierAhead);
                depth+=envelope*SmoothUnit(visibility*2.0);
            }
            // One canonical centerline plus two secondary target lanes.
            // Further coincident traversals fade into the outer lane,
            // rather than adding unbounded width or brightness.
            const double shift=spacing*std::min(2.0,depth)/canvas.step;
            position.x+=normal.x*shift;
            position.y+=normal.y*shift;
            const float secondary=static_cast<float>(SmoothUnit(depth));
            const float excess=static_cast<float>(SmoothUnit(depth-2.0));
            const float opacity=proximity*skin.pathOpacity*ModVisibility(preview,ahead)*bridge*
                (1.0f-0.18f*secondary)*(1.0f-excess);
            // The outro fades the fixed tail without shrinking the stroke
            // at the moving marker. Ordinary preview taper remains intact.
            const float widthProximity=preview.outroTail ? ScoredPathOpacity(
                preview.WidthAhead(at),horizon,skin.fadePower) : proximity;
            const float halfWidth=ScoredPathWidthFromOpacity(widthProximity,skin.pathWidth)*0.5f*
                (1.0f-0.25f*secondary);
            samples.push_back({position, at, halfWidth, opacity});
        };
        if (gapBegin==gapEnd && laneBegin==laneEnd) {
            for (int part=0;part<=slices;++part)
                sampleAt(span.fromSeconds+duration*static_cast<double>(part)/slices);
        } else {
            // Insert precise gap and feather samples, independent of the
            // normal ribbon sampling interval.
            auto& times=workspace.sampleTimes;
            times.clear();
            for (int part=0;part<=slices;++part)
                times.push_back(span.fromSeconds+duration*static_cast<double>(part)/slices);
            for (auto k=gapBegin;k<gapEnd;++k) {
                const auto& g=gaps[k];
                for (const double t:{g.center-g.outer,g.center-g.inner,g.center,
                                    g.center+g.inner,g.center+g.outer})
                    times.push_back(std::clamp(t,span.fromSeconds,span.toSeconds));
            }
            // Sample both overlap shoulders and their midpoint even
            // when the ordinary time-based tessellation is very sparse.
            for (auto k=laneBegin;k<laneEnd;++k) {
                const auto& lane=lanes[k];
                const double shoulder=std::min(lane.feather,(lane.end-lane.begin)*0.5);
                times.push_back(lane.begin);
                times.push_back(lane.end);
                times.push_back(lane.begin+(lane.end-lane.begin)*0.5);
                for (int part=1;part<=4;++part) {
                    const double d=shoulder*part/4.0;
                    times.push_back(lane.begin+d);
                    times.push_back(lane.end-d);
                }
            }
            std::sort(times.begin(),times.end());
            for (const auto at:times) sampleAt(at);
        }
    }
    MakeRows(samples,canvas,workspace.rows);
}

std::vector<PathRibbonRow> BuildScoredPathRibbon(
    const RoutePreviewFrame& preview,RouteCanvas canvas,const Skin& skin) {
    PathRibbonWorkspace workspace;
    PrepareScoredPathRibbon(preview,canvas,skin,workspace);
    return std::move(workspace.rows);
}

std::vector<PathRibbonRow> BuildScoredPathRibbon(
    const core::TimedRoute& route, double songSeconds,
    RouteCanvas canvas, const Skin& skin) {
    return BuildScoredPathRibbon(
        MakeRoutePreview(route, songSeconds, skin.lookaheadMs), canvas, skin);
}

PathRibbonCoverageRow MakePathRibbonCoverageRow(
    const PathRibbonRow& row, float layerScale, float pixelsPerDrawUnit) noexcept {
    PathRibbonCoverageRow result{};
    for (auto& point : result.points) point = row.center;
    if (row.halfWidth <= 0.0f ||
        !std::isfinite(layerScale) || layerScale <= 0.0f ||
        !std::isfinite(pixelsPerDrawUnit) || pixelsPerDrawUnit <= 0.0f)
        return result;

    // The one-framebuffer-pixel transition straddles the nominal edge.
    // Offset along the original miter, not its normalized direction:
    // both adjacent segments then share exactly the same feather vertices.
    const float halfPixel = 0.5f / pixelsPerDrawUnit;
    const float halfWidth = row.halfWidth * layerScale;
    const float inner = std::max(0.0f, halfWidth - halfPixel);
    const float outer = halfWidth + halfPixel;
    const float factors[4] = {-outer, -inner, inner, outer};
    for (int i = 0; i < 4; ++i) {
        const float factor = factors[i] / row.halfWidth;
        result.points[i] = {row.center.x + row.offset.x * factor,
                            row.center.y + row.offset.y * factor};
    }
    // Below one physical pixel the opaque interior collapses to the
    // centerline. Preserve the integrated coverage of the narrow stroke
    // instead of making it look artificially wider/brighter.
    const float coverage = std::min(1.0f, 2.0f * halfWidth / outer);
    result.opacity[1] = result.opacity[2] = row.opacity * coverage;
    return result;
}

PathRibbonQuad MakePathRibbonQuad(
    const PathRibbonRow& from, const PathRibbonRow& to, float scale) noexcept {
    const Vector2 fromLeft{
        from.center.x - from.offset.x * scale,
        from.center.y - from.offset.y * scale};
    const Vector2 fromRight{
        from.center.x + from.offset.x * scale,
        from.center.y + from.offset.y * scale};
    const Vector2 toRight{
        to.center.x + to.offset.x * scale,
        to.center.y + to.offset.y * scale};
    const Vector2 toLeft{
        to.center.x - to.offset.x * scale,
        to.center.y - to.offset.y * scale};
    // In raylib's screen coordinates this is clockwise. In GL's
    // Y-up projection it is front-facing (counter-clockwise).
    return {{fromLeft, fromRight, toRight, toLeft}};
}

} // namespace locus::app
