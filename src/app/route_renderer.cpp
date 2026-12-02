#include "app/route_renderer.h"

#include "app/visual_style.h"
#include "app/path_mesh.h"

#include "rlgl.h"
#include "app/reverse_cap.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace locus::app {
namespace {

void DrawSegments(const core::StepView& view, RouteCanvas canvas,
                  Color color, float width) {
    for (int index = 0; index < view.segmentCount; ++index) {
        const auto& segment = view.segments[index];
        DrawLineEx(canvas.Position(segment.from), canvas.Position(segment.to),
                   width, color);
    }
}

// Attach a filled semicircular cap to the ordinary junction dot. The cap
// curves toward the ARRIVING side; its diameter is perpendicular to the
// authored line. Neither the route nor its player marker is displaced.
void DrawReverseCapInternal(Vector2 point, float radius, core::Heading outgoing,
                            Color color, float opacity, bool glow, float capScale) {
    if (radius <= 0.0f || opacity <= 0.0f || capScale <= 0.0f) return;
    const ReverseCapArc arc = ReverseCapForOutgoing(outgoing);
    const float capRadius = radius * capScale;
    if (glow)
        DrawCircleSector(point, capRadius * 1.15f, arc.startDegrees,
                         arc.endDegrees, 24, WithOpacity(color, opacity * 0.22f));
    DrawCircleSector(point, capRadius, arc.startDegrees,
                     arc.endDegrees, 24, WithOpacity(color, opacity));
}

int CurrentBeat(const core::Chart& chart, double beat) {
    return std::clamp(static_cast<int>(std::floor(beat)),
                      chart.firstBeat, chart.lengthBeats - 1);
}

// Draw a continuous joined ribbon, not a collection of independent thick
// line quads. Each adjoining pair of triangles uses the exact SAME row
// vertices and interpolated alpha, eliminating raster seams on moving turns.
void RibbonVertex(Vector2 point, Color tint, float opacity) {
    const Color color = WithOpacity(tint, opacity);
    rlColor4ub(color.r, color.g, color.b, color.a);
    rlVertex2f(point.x, point.y);
}

// All current route canvases use a uniform Camera2D zoom. rlgl exposes
// its actual modelview scale, including native skin-preview transforms.
float RoutePixelsPerDrawUnit() {
    const Matrix matrix = rlGetMatrixModelview();
    const float scale = std::hypot(matrix.m0, matrix.m1);
    return std::isfinite(scale) && scale > 0.0f ? scale : 1.0f;
}

void DrawRibbonLayer(const PathRibbonRow* rows, std::size_t count,
                     Color tint, float scale, float pixelsPerDrawUnit) {
    if (count < 2 || tint.a == 0) return;
    // Match raylib's DrawRectangleGradientEx exactly: same shape texture,
    // front-face vertex order and UV coordinates, with our own taper/alpha.
    // The previous reversed triangles could be back-face culled, making the
    // entire path invisible while the separately drawn turn dots remained.
    const Texture2D shapeTexture = GetShapesTexture();
    const Rectangle uvRect = GetShapesTextureRectangle();
    // Each quad used to span the white atlas rectangle. The rectangle's
    // border can sample adjacent font-atlas texels under bilinear filtering,
    // producing a short transverse seam on otherwise STRAIGHT route strokes.
    // Sample the centre of the solid-white region for every vertex: width,
    // colour and alpha still come entirely from the ribbon geometry.
    const float solidU = (uvRect.x + uvRect.width * 0.5f) /
                         shapeTexture.width;
    const float solidV = (uvRect.y + uvRect.height * 0.5f) /
                         shapeTexture.height;
    rlSetTexture(shapeTexture.id);
    rlBegin(RL_QUADS);
    rlNormal3f(0.0f, 0.0f, 1.0f);
    // Draw far-to-near, as the old renderer did. When a route retraces
    // itself, the part closer to the player should remain visually on top.
    auto toCoverage = MakePathRibbonCoverageRow(
        rows[count - 1], scale, pixelsPerDrawUnit);
    const auto vertex = [&](const PathRibbonCoverageRow& row, int index) {
        rlTexCoord2f(solidU, solidV);
        RibbonVertex(row.points[index], tint, row.opacity[index]);
    };
    for (std::size_t i = count - 1; i > 0; --i) {
        const auto& from = rows[i - 1];
        const auto& to = rows[i];
        const auto fromCoverage = MakePathRibbonCoverageRow(
            from, scale, pixelsPerDrawUnit);
        if (!to.startsRun && (from.opacity > 0.0f || to.opacity > 0.0f)) {
            // Three adjacent quads, same winding and shared vertices as the
            // original ribbon. No overdraw between the core and its fringes.
            rlCheckRenderBatchLimit(12);
            for (int band = 0; band < 3; ++band) {
                vertex(fromCoverage, band);
                vertex(fromCoverage, band + 1);
                vertex(toCoverage, band + 1);
                vertex(toCoverage, band);
            }
        }
        toCoverage = fromCoverage;
    }
    rlEnd();
    rlSetTexture(0);
}

// A separate anti-aliased capsule mesh. The interior and feather share
// vertices; no overlapping circles, no dark outline, no double alpha.
void DrawOverlapBars(const PathRibbonWorkspace& workspace,const Skin& skin,
                     float pixelScale) {
    if (workspace.overlapBars.empty() || skin.trajectory.a==0) return;
    const Texture2D texture=GetShapesTexture();
    const Rectangle uv=GetShapesTextureRectangle();
    const float u=(uv.x+uv.width*0.5f)/texture.width;
    const float v=(uv.y+uv.height*0.5f)/texture.height;
    const auto source=skin.trajectory;
    // Preserve the skin hue while avoiding the near-black result of
    // desaturating and darkening a red trajectory at the same time.
    const float gray=0.2126f*source.r+0.7152f*source.g+0.0722f*source.b;
    const auto muted=[&](unsigned char channel) {
        return static_cast<unsigned char>(0.72f*channel+0.28f*gray);
    };
    const Color tint{muted(source.r),muted(source.g),muted(source.b),source.a};
    constexpr int arcSteps=8;
    constexpr int count=(arcSteps+1)*2;
    constexpr float pi=3.14159265358979323846f;
    rlSetTexture(texture.id);
    rlBegin(RL_TRIANGLES);
    rlNormal3f(0.0f,0.0f,1.0f);
    const auto vertex=[&](Vector2 p,float opacity) {
        rlTexCoord2f(u,v);
        RibbonVertex(p,tint,opacity);
    };
    for (const auto& bar:workspace.overlapBars) {
        const float dx=bar.to.x-bar.from.x,dy=bar.to.y-bar.from.y;
        const float length=std::hypot(dx,dy);
        if (length<=0.0f || bar.width<=0.0f || bar.opacity<=0.0f) continue;
        const Vector2 axis{dx/length,dy/length},normal{-axis.y,axis.x};
        const float radius=bar.width*0.5f;
        const float feather=0.5f/pixelScale;
        const float inner=std::max(0.0f,radius-feather),outer=radius+feather;
        const float opacity=bar.opacity*std::min(1.0f,2.0f*radius/outer);
        std::array<Vector2,count> in{},out{};
        for (int i=0;i<count;++i) {
            const bool tail=i<=arcSteps;
            const int step=tail?i:i-(arcSteps+1);
            const float angle=(tail?-0.5f:0.5f)*pi-pi*step/arcSteps;
            const float ca=std::cos(angle),sa=std::sin(angle);
            const Vector2 radial{axis.x*ca+normal.x*sa,axis.y*ca+normal.y*sa};
            const auto p=tail?bar.from:bar.to;
            in[i]={p.x+radial.x*inner,p.y+radial.y*inner};
            out[i]={p.x+radial.x*outer,p.y+radial.y*outer};
        }
        const Vector2 center{(bar.from.x+bar.to.x)*0.5f,(bar.from.y+bar.to.y)*0.5f};
        for (int i=0;i<count;++i) {
            const int j=(i+1)%count;
            rlCheckRenderBatchLimit(9);
            vertex(center,opacity);vertex(in[i],opacity);vertex(in[j],opacity);
            vertex(in[i],opacity);vertex(out[i],0.0f);vertex(out[j],0.0f);
            vertex(in[i],opacity);vertex(out[j],0.0f);vertex(in[j],opacity);
        }
    }
    rlEnd();
    rlSetTexture(0);
}

void DrawScoredPath(const core::Chart& chart, double beat,
                    RouteCanvas canvas, const Skin& skin) {
    const auto rows = BuildScoredPathRibbon(chart, beat, canvas, skin);
    if (rows.size() < 2) return;
    // As before, outline is behind trajectory, but both layers now have
    // watertight corners and vertex alpha rather than per-slice alpha jumps.
    const float pixelScale = RoutePixelsPerDrawUnit();
    DrawRibbonLayer(rows.data(), rows.size(), skin.outline, skin.outlineScale, pixelScale);
    DrawRibbonLayer(rows.data(), rows.size(), skin.trajectory, 1.0f, pixelScale);
}

void DrawScoredPath(const RoutePreviewFrame& preview,
                    RouteCanvas canvas,const Skin& skin,PathRibbonWorkspace& workspace) {
    PrepareScoredPathRibbon(preview,canvas,skin,workspace);
    const auto& rows=workspace.rows;
    if (rows.size() < 2) return;
    const float pixelScale = RoutePixelsPerDrawUnit();
    // Hints go UNDER both existing route layers, so their inward motion
    // naturally disappears below the real trajectory.
    DrawOverlapBars(workspace,skin,pixelScale);
    DrawRibbonLayer(rows.data(), rows.size(), skin.outline, skin.outlineScale, pixelScale);
    DrawRibbonLayer(rows.data(), rows.size(), skin.trajectory, 1.0f, pixelScale);
}

} // namespace

void DrawSoftRouteLine(Vector2 from, Vector2 to, float width, Color tint) {
    const float dx = to.x - from.x, dy = to.y - from.y;
    const float length = std::hypot(dx, dy);
    if (!std::isfinite(length) || length <= 0.0f ||
        !std::isfinite(width) || width <= 0.0f) return;
    const float half = width * 0.5f;
    const Vector2 offset{-dy / length * half, dx / length * half};
    const PathRibbonRow rows[] = {
        {from, offset, 1.0f, 0.0, true, half},
        {to, offset, 1.0f, 1.0, false, half}
    };
    DrawRibbonLayer(rows, 2, tint, 1.0f, RoutePixelsPerDrawUnit());
}

void DrawReverseCap(Vector2 point, float junctionRadius, core::Heading outgoing,
                    Color color, float opacity, bool glow, float capScale) {
    DrawReverseCapInternal(point, junctionRadius, outgoing,
                           color, opacity, glow, capScale);
}

Vector2 DrawRouteTrajectory(const core::Chart& chart, double fractionalBeat,
                            RouteCanvas canvas, RouteRenderMode mode, const Skin& skin) {
    if (chart.lengthBeats <= chart.firstBeat || !std::isfinite(fractionalBeat))
        return canvas.Point(chart.start);

    const auto& style = kDefaultRouteVisualStyle;
    const double beat = std::clamp(fractionalBeat,
                                  static_cast<double>(chart.firstBeat),
                                  static_cast<double>(chart.lengthBeats));
    const int current = CurrentBeat(chart, beat);
    if (mode == RouteRenderMode::Gameplay) {
        DrawScoredPath(chart, beat, canvas, skin);
        return canvas.Position(core::RoutePositionAt(chart, beat));
    }
    const double progress = std::clamp(beat - current, 0.0, 1.0);
    const float scale = std::clamp(
        canvas.step * chart.ticksPerBeat / 80.0f, 0.4f, 1.0f);
    const float width = style.editorNextStepWidth;

    // Sample the future bar once, without replaying all earlier turns
    // for every line segment. The editor uses this exact route geometry.
    const int lookahead = RouteVisualStyle::lookaheadBeats * chart.ticksPerBeat;
    const int last = current + std::min(
        chart.lengthBeats - 1 - current, lookahead - 1);
    const auto steps = core::SampleRouteWindow(chart, current, last);
    for (int target = last; target > current; --target) {
        const float opacity = TrajectoryOpacity((target - beat) / chart.ticksPerBeat);
        if (opacity <= 0.0f) continue;
        const core::StepView future = core::ViewRouteStep(
            steps[static_cast<std::size_t>(target - current)], 1.0);
        DrawSegments(future, canvas, WithOpacity(style.routeOutline, opacity),
                     width * style.outlineScale * scale);
        DrawSegments(future, canvas, WithOpacity(style.fullTrajectory, opacity),
                     width * scale);
    }

    const core::RouteStep& currentStep = steps.front();
    const core::StepView whole = core::ViewRouteStep(currentStep, progress);
    const core::StepView trace = core::TraceRouteStep(currentStep, progress);

    // The editor intentionally shows both the complete current step and
    // the traced portion, to allow precise note placement.
    DrawSegments(whole, canvas, style.fullTrajectory, 4.0f * scale);
    DrawSegments(trace, canvas, style.combinedTrajectory, 5.5f * scale);
    return canvas.Position(whole.marker);
}

void DrawRouteJunctions(const core::Chart& chart, double fractionalBeat,
                        RouteCanvas canvas, RouteRenderMode mode, const Skin& skin) {
    if (chart.lengthBeats <= chart.firstBeat || !std::isfinite(fractionalBeat))
        return;
    const double beat = std::clamp(fractionalBeat,
                                   static_cast<double>(chart.firstBeat),
                                   static_cast<double>(chart.lengthBeats));
    const int current = CurrentBeat(chart, beat);
    const bool editor = mode == RouteRenderMode::Editor;
    const auto& style = kDefaultRouteVisualStyle;
    if (!editor) {
        // Same full-measure preview envelope as the path. Red turn targets
        // appear early enough to read and vanish once the player reaches
        // them; no completed targets linger behind the avatar.
        const double horizon = ScoredPreviewTicks(
            skin.lookaheadMs, chart.bpm, chart.ticksPerBeat);
        if (horizon <= 0.0) return;
        const int next = static_cast<int>(std::ceil(beat));
        const auto first = std::lower_bound(
            chart.turns.begin(), chart.turns.end(), next,
            [](const core::TurnEvent& e, int index) {
                return e.beat < index;
            });
        const auto last = std::lower_bound(
            first, chart.turns.end(), beat + horizon,
            [](const core::TurnEvent& event, double limit) {
                return event.beat < limit;
            });
        if (first == last) return;
        // One window even if every visible tick contains a turn.
        const int base = std::max(chart.firstBeat, first->beat - 1);
        const int end = (last - 1)->beat;
        const auto steps = core::SampleRouteWindow(chart, base, end);
        // Draw distant turn markers first. A nearer junction must remain
        // legible when the route revisits the exact same world position.
        // The path ribbon already uses this far-to-near layering order.
        for (auto turn = last; turn != first;) {
            --turn;
            const float proximity = ScoredPathOpacity(
                turn->beat - beat, horizon, skin.fadePower);
            const float opacity = proximity * skin.pathOpacity;
            if (opacity <= 0.0005f) continue;
            const core::GridPoint position =
                steps[static_cast<std::size_t>(turn->beat - base)].from;
            const Vector2 point = canvas.Position(position);
            const float radius = std::min(
                skin.junctionRadius, canvas.step * chart.ticksPerBeat * 0.45f)
                * ScoredTurnSize(proximity);
            if (skin.junctionGlow)
                DrawCircleV(point, radius * 1.45f,
                            WithOpacity(skin.junction, opacity * 0.26f));
            const auto outgoing = turn->direction;
            const auto incoming = turn->beat == chart.firstBeat
                ? chart.initialHeading
                : steps[static_cast<std::size_t>(turn->beat - base - 1)].heading;
            if (NeedsReverseCap(incoming, outgoing))
                DrawReverseCap(point, radius, outgoing,
                               skin.junction, opacity, skin.junctionGlow,
                               skin.reverseCapScale);
            DrawCircleV(point, radius, WithOpacity(skin.junction, opacity));
            DrawCircleV(point, radius * 0.35f,
                        WithOpacity(skin.playerCore, opacity));
        }
        return;
    }
    // The editor deduplicates coincident junction DOTS. Render the
    // reverse caps from authored events separately so an older turn at the
    // same world coordinate cannot hide a later 180-degree reversal.
    const int lastVisible = current + std::min(
        chart.lengthBeats - 1 - current,
        RouteVisualStyle::lookaheadBeats * chart.ticksPerBeat);
    const auto begin = std::lower_bound(
        chart.turns.begin(), chart.turns.end(), current,
        [](const core::TurnEvent& event, int tick) { return event.beat < tick; });
    const auto end = std::upper_bound(
        begin, chart.turns.end(), lastVisible,
        [](int tick, const core::TurnEvent& event) { return tick < event.beat; });
    if (begin != end) {
        // Sample the previous step too; reversal depends on the incoming
        // direction, never on the absolute note value alone.
        const int base = std::max(chart.firstBeat, begin->beat - 1);
        const auto steps = core::SampleRouteWindow(chart, base,
                                                   (end - 1)->beat);
        for (auto turn = begin; turn != end; ++turn) {
            const auto& step = steps[static_cast<std::size_t>(turn->beat - base)];
            const auto incoming = turn->beat == chart.firstBeat
                ? chart.initialHeading
                : steps[static_cast<std::size_t>(turn->beat - base - 1)].heading;
            if (!NeedsReverseCap(incoming, step.heading)) continue;
            const float opacity = turn->beat <= current
                ? 1.0f : TrajectoryOpacity(
                    (turn->beat - chart.ticksPerBeat - beat) /
                    chart.ticksPerBeat);
            if (opacity <= 0.0f) continue;
            const Vector2 point = canvas.Position(step.from);
            const float radius = std::min(
                11.0f, canvas.step * chart.ticksPerBeat * 0.39f);
            DrawReverseCap(point, radius, step.heading,
                           style.reachedTurnPoint, opacity, false,
                           skin.reverseCapScale);
        }
    }
    for (const auto& turn : core::PreviewTurnPoints(
             chart, beat, RouteVisualStyle::lookaheadBeats * chart.ticksPerBeat)) {
        const float opacity = turn.beat <= current
            ? 1.0f : TrajectoryOpacity((turn.beat - chart.ticksPerBeat - beat) /
                                        chart.ticksPerBeat);
        if (opacity <= 0.0f) continue;
        const Vector2 point = canvas.Position(turn.position);
        DrawCircleV(point, std::min(11.0f, canvas.step * chart.ticksPerBeat * (editor ? 0.39f : 0.38f)),
                    WithOpacity(style.reachedTurnPoint, opacity));
        DrawCircleV(point, std::min(4.0f, canvas.step * chart.ticksPerBeat * 0.16f),
                    WithOpacity(editor ? Color{255, 225, 228, 255}
                                       : Color{255, 229, 230, 255}, opacity));
    }
}

// PLAY/TEST use absolute song time; the musical grid is editor-only.
Vector2 DrawTimedRouteTrajectory(const RoutePreviewFrame& preview,
    RouteCanvas canvas,const Skin& skin,PathRibbonWorkspace& workspace) {
    if (!preview.ready) return canvas.Position({});
    DrawScoredPath(preview,canvas,skin,workspace);
    return canvas.Position(preview.marker);
}

Vector2 DrawTimedRouteTrajectory(const RoutePreviewFrame& preview,
                                 RouteCanvas canvas,const Skin& skin) {
    PathRibbonWorkspace workspace;
    return DrawTimedRouteTrajectory(preview,canvas,skin,workspace);
}

void DrawTimedRouteJunctions(const RoutePreviewFrame& preview,
                             RouteCanvas canvas, const Skin& skin) {
    if (!preview.ready || preview.horizonSeconds <= 0.0) return;
    // Same-coordinate turns retain their chronological priority: draw the
    // nearest upcoming event LAST, after every farther one.
    for (const auto& turn : preview.turnsFarToNear) {
        const float proximity = ScoredPathOpacity(
            preview.FadeAhead(turn.songSeconds),
            preview.horizonSeconds, skin.fadePower);
        const float opacity = proximity * skin.pathOpacity *
            ModVisibility(preview,preview.FadeAhead(turn.songSeconds));
        if (opacity <= 0.0005f) continue;
        const Vector2 point = canvas.Position(turn.position);
        const float radius = std::min(
            skin.junctionRadius, canvas.step * preview.ticksPerBeat * 0.45f)
            * ScoredTurnSize(proximity);
        if (skin.junctionGlow)
            DrawCircleV(point, radius * 1.45f,
                        WithOpacity(skin.junction, opacity * 0.26f));
        if (NeedsReverseCap(turn.incoming, turn.outgoing))
            DrawReverseCap(point, radius, turn.outgoing,
                           skin.junction, opacity, skin.junctionGlow,
                           skin.reverseCapScale);
        DrawCircleV(point, radius, WithOpacity(skin.junction, opacity));
        DrawCircleV(point, radius * 0.35f,
                    WithOpacity(skin.playerCore, opacity));
    }
}

// Retain stable SKIN/standalone rendering APIs. The actual PLAY and editor
// callsites use one prepared frame for BOTH primitives.
Vector2 DrawTimedRouteTrajectory(const core::TimedRoute& route,
                                 double songSeconds, RouteCanvas canvas,
                                 const Skin& skin) {
    return DrawTimedRouteTrajectory(
        MakeRoutePreview(route, songSeconds, skin.lookaheadMs), canvas, skin);
}

void DrawTimedRouteJunctions(const core::TimedRoute& route,
                             double songSeconds, RouteCanvas canvas,
                             const Skin& skin) {
    DrawTimedRouteJunctions(
        MakeRoutePreview(route, songSeconds, skin.lookaheadMs), canvas, skin);
}

void DrawPlayerHitFlash(Vector2 marker, float markerRadius, HitFlashFrame flash,
                        const Skin& skin) {
    if (flash.intensity <= 0.0f) return;
    const float radius = markerRadius + (4.0f + 17.0f * flash.progress)
        * skin.hitFlashScale;
    // Tiny halo, expanding ring and bright core. All decay within 180 ms.
    DrawCircleV(marker, markerRadius * (1.48f + 0.27f * flash.progress),
                WithOpacity(skin.hitFlash, flash.intensity * 0.36f));
    DrawRing(marker, radius - 1.5f, radius + 1.5f, 0.0f, 360.0f, 40,
             WithOpacity(skin.hitFlash, flash.intensity));
    DrawCircleV(marker, markerRadius * 0.68f,
                WithOpacity(skin.playerCore, flash.intensity * 0.5f));
}

} // namespace locus::app
