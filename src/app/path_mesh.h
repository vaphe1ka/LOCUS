#pragma once

#include "app/route_renderer.h"
#include "app/route_preview.h"
#include "core/timed_route.h"

#include <vector>

namespace locus::app {

// A width/opacity sample along the future route, already projected to
// screen coordinates. Adjacent segments share this exact row at their join;
// independent DrawLineEx quads cannot provide that continuity.
struct PathRibbonRow {
    Vector2 center{};
    Vector2 offset{};          // normal * half-width (before outline scale)
    float opacity = 0.0f;
    double tick = 0.0;
    bool startsRun = false;    // true at start and at 180-degree reversals
    float halfWidth = 0.0f;    // before the miter and outline scale
};

// Render-owner scratch, reused across sequential draws and frames.
// Never retain row references after the next Prepare call.
struct PathRibbonWorkspace {
    struct Sample {
        core::GridPoint position{};
        double tick=0.0;
        float halfWidth=0.0f;
        float opacity=0.0f;
    };
    struct CrossingBounds {
        std::size_t index;
        double minX,maxX,minY,maxY;
    };
    struct BridgeGap {
        std::size_t span;
        double center,inner,outer;
        float strength;
    };
    // Independent round-ended visual hints. Never feed their geometry
    // into the joined trajectory ribbon or the judgement route.
    struct OverlapBar {
        Vector2 from,to;
        float width,opacity;
    };
    struct OverlapInterval {
        std::size_t span,other;
        double begin,end,otherBegin,otherEnd;
    };
    struct OverlapEvent {
        std::size_t span,interval;
        double at;
        bool entering;
    };
    std::vector<OverlapBar> overlapBars;
    std::vector<OverlapInterval> overlapIntervals;
    std::vector<OverlapEvent> overlapEvents;
    std::vector<std::size_t> overlapActive,overlapSlots;
    std::vector<CrossingBounds> crossingBounds;
    std::vector<BridgeGap> bridgeGaps;
    std::vector<double> sampleTimes;
    std::vector<Sample> samples;
    std::vector<PathRibbonRow> rows;
};

void PrepareScoredPathRibbon(const RoutePreviewFrame& preview,
    RouteCanvas canvas,const Skin& skin,PathRibbonWorkspace& workspace);

// Raylib's 2D projected Y axis points down. For its quad indices
// (0,1,2 and 0,2,3), vertices must trace the same front-facing outline
// as DrawRectangle/DrawLineEx. Reverse winding makes the GPU cull the
// ENTIRE path even though all mesh positions are mathematically valid.
struct PathRibbonQuad {
    Vector2 vertices[4]{};
};
PathRibbonQuad MakePathRibbonQuad(
    const PathRibbonRow& from, const PathRibbonRow& to, float scale) noexcept;

// Four shared cross-section vertices: outer-left, inner-left,
// inner-right, outer-right. The outer edge has zero alpha, the inner
// edge has coverage-adjusted alpha. Widths are expressed in draw units.
struct PathRibbonCoverageRow {
    Vector2 points[4]{};
    float opacity[4]{};
};

PathRibbonCoverageRow MakePathRibbonCoverageRow(
    const PathRibbonRow& row, float layerScale, float pixelsPerDrawUnit) noexcept;

// Build one continuous tapered ribbon over [playhead, playhead + lookahead].
// Direction changes of up to 135 degrees use mitered joins. Exact 180-degree
// reversals split into two runs at the same point, avoiding an inverted join.
// All route/clock calculations stay outside the renderer and are unmodified.
std::vector<PathRibbonRow> BuildScoredPathRibbon(
    const core::Chart& chart, double fractionalTick,
    RouteCanvas canvas, const Skin& skin);

// Consume one preselected route window shared with turn rendering.
std::vector<PathRibbonRow> BuildScoredPathRibbon(
    const RoutePreviewFrame& preview, RouteCanvas canvas, const Skin& skin);

// PLAY/TEST takes the same exact song timestamp as the judgement clock.
// Editor's beat/tick sampler above remains a placement-grid preview.
std::vector<PathRibbonRow> BuildScoredPathRibbon(
    const core::TimedRoute& route, double songSeconds,
    RouteCanvas canvas, const Skin& skin);

} // namespace locus::app
