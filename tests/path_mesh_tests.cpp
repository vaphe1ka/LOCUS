#include "app/path_mesh.h"
#include "app/visual_style.h"
#include "core/route_view.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <vector>

namespace {

bool Check(bool condition, const char* message) {
    if (!condition) std::cerr << "PATH_MESH_FAIL " << message << '\n';
    return condition;
}

bool Near(double a, double b, double eps = 0.0001) {
    return std::abs(a - b) <= eps;
}

bool Finite(const locus::app::PathRibbonRow& row) {
    return std::isfinite(row.center.x) && std::isfinite(row.center.y) &&
           std::isfinite(row.offset.x) && std::isfinite(row.offset.y) &&
           std::isfinite(row.opacity) && std::isfinite(row.tick);
}

bool CheckRibbon(const std::vector<locus::app::PathRibbonRow>& rows,
                 double start, double end, const locus::app::Skin& skin,
                 int ticksPerBeat, const char* message) {
    if (rows.size() < 2 || !Near(rows.front().tick, start) ||
        !Near(rows.back().tick, end) || !rows.front().startsRun)
        return Check(false, message);
    const double horizon = locus::app::ScoredPreviewTicks(
        skin.lookaheadMs, 120.0, ticksPerBeat);
    const double maxStep = 1.0 /
        std::max(1, locus::app::kScoredPathSlices / ticksPerBeat);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        const double distance = std::hypot(row.offset.x, row.offset.y);
        const double expected = locus::app::ScoredPathWidth(
            row.tick - start, horizon, skin.pathWidth, skin.fadePower) / 2.0;
        if (!Finite(row) ||
            row.tick < start - 1e-7 || row.tick > end + 1e-7 ||
            row.opacity < 0.0f || row.opacity > 1.0f ||
            distance > expected * 2.751 + 1e-5)
            return Check(false, message);
        if (i != 0) {
            const auto& previous = rows[i - 1];
            const double delta = row.tick - previous.tick;
            if (delta < -1e-8 || delta > maxStep + 1e-8)
                return Check(false, message);
            // A new strip starts only at an identical junction position:
            // it cannot jump ahead, split the previous stroke or teleport.
            if (row.startsRun &&
                (!Near(delta, 0.0, 1e-8) ||
                 !Near(row.center.x, previous.center.x) ||
                 !Near(row.center.y, previous.center.y)))
                return Check(false, message);
            // The actual GPU quads use these SAME two row pairs as their
            // shared endpoints; there is no independently rounded segment.
        }
    }
    return Check(true, message);
}

} // namespace

int main() {
    using namespace locus;
    bool ok = true;
    app::Skin skin;
    skin.lookaheadMs = 2000.0f; // 4 beats at 120 BPM for existing mesh fixtures.
    const app::RouteCanvas canvas{
        240.0f, 300.0f, 40.0f, {1.0, 1.0}
    };
    const core::Chart chart = core::MakeDemoChart();

    const app::Skin defaults;
    ok &= Check(defaults.lookaheadMs == 800.0f &&
                Near(app::ScoredPreviewTicks(defaults.lookaheadMs,
                                             chart.bpm, chart.ticksPerBeat), 1.6),
                "800 ms means 1.6 beats at 120 BPM");
    const auto defaultRibbon = app::BuildScoredPathRibbon(
        chart, 1.25, canvas, defaults);
    ok &= Check(!defaultRibbon.empty() &&
                Near(defaultRibbon.back().tick, 2.85),
                "800 ms clips at a fractional tick rather than a whole beat");
    core::Chart faster = chart;
    faster.bpm = 240.0;
    const auto fasterRibbon = app::BuildScoredPathRibbon(
        faster, 1.25, canvas, defaults);
    ok &= Check(!fasterRibbon.empty() &&
                Near(fasterRibbon.back().tick, 4.45),
                "same 800 ms horizon spans twice as many beats at double BPM");
    core::TimedRoute compiledRoute;
    ok &= Check(compiledRoute.Compile(chart, 0.0),
                "compile timed route for shared preview");
    const auto compiledFrame = app::MakeRoutePreview(compiledRoute, 1.25, 800.0f);
    app::RoutePreviewFrame flashlightFrame;
    app::PrepareRoutePreview(compiledRoute,1.25,800.0f,flashlightFrame,
                             core::ModBit(core::PlayMod::Flashlight),1.25);
    ok &= Check(Near(flashlightFrame.horizonSeconds,compiledFrame.horizonSeconds) &&
                flashlightFrame.spans.size()==compiledFrame.spans.size() &&
                flashlightFrame.turnsFarToNear.size()==compiledFrame.turnsFarToNear.size(),
                "Flashlight is screen-space masking, not a route lookahead override");
    const auto preparedRibbon = app::BuildScoredPathRibbon(
        compiledFrame, canvas, defaults);
    const auto compatibilityRibbon = app::BuildScoredPathRibbon(
        compiledRoute, 1.25, canvas, defaults);
    ok &= Check(preparedRibbon.size() == compatibilityRibbon.size() &&
                !preparedRibbon.empty() &&
                Near(preparedRibbon.front().center.x,
                     compatibilityRibbon.front().center.x) &&
                Near(preparedRibbon.back().tick,
                     compatibilityRibbon.back().tick),
                "preselected preview equals standalone ribbon rendering");
    {
        core::Chart terminal=chart;
        terminal.turns={{4,core::Heading::Left}};
        terminal.initialHeading=core::Heading::Right;
        terminal.lengthBeats=5;
        core::TimedRoute terminalRoute;
        ok &= Check(terminalRoute.Compile(terminal,0.0),"compile short terminal U-turn route");
        app::PlayOutroTransition outro;
        outro.Begin(1.975,10.0);
        auto frame=outro.Frame(10.0);
        app::RoutePreviewFrame start, moving, done;
        app::PrepareGameplayRoutePreview(terminalRoute,1.975,800.0f,start,0,1.0,frame);
        ok &= Check(start.turnsFarToNear.size()==1 && Near(start.turnsFarToNear[0].songSeconds,2.0),
                    "early final click retains visible final authored turn");
        frame.departureProgress=0.5f;
        app::PrepareGameplayRoutePreview(terminalRoute,3.0,800.0f,moving,0,1.0,frame);
        const auto before=app::BuildScoredPathRibbon(start,canvas,defaults);
        const auto after=app::BuildScoredPathRibbon(moving,canvas,defaults);
        ok &= Check(!before.empty() && !after.empty() &&
                    Near(before.back().tick,after.back().tick) &&
                    Near(before.back().center.x,after.back().center.x) &&
                    Near(before.back().center.y,after.back().center.y) &&
                    Near(after.front().halfWidth,before.front().halfWidth) &&
                    after.front().opacity<before.front().opacity &&
                    Near(after.back().opacity,0.0),
                    "outro keeps the fixed tip and full marker-side width while alpha fades");
        frame.departureProgress=1.0f;
        app::PrepareGameplayRoutePreview(terminalRoute,4.0,800.0f,done,0,1.0,frame);
        ok &= Check(done.spans.empty() && done.turnsFarToNear.empty() &&
                    !start.spans.empty() && Near(done.marker.x,start.spans.back().to.x) &&
                    Near(done.marker.y,start.spans.back().to.y),
                    "marker reaches exactly the invisible frozen tip");
        app::RoutePreviewFrame live,spectator;
        app::PrepareGameplayRoutePreview(terminalRoute,2.25,800.0f,live,0,1.0,{});
        app::PrepareGameplayRoutePreview(terminalRoute,2.25,800.0f,spectator,0,1.0,{},true);
        ok &= Check(!live.spans.empty() && !spectator.spans.empty() &&
                    Near(live.spans.back().toSeconds,3.05) &&
                    Near(spectator.spans.back().toSeconds,terminalRoute.EndSeconds()),
                    "live preview extends only to horizon while spectator remains clamped");
        app::PlayOutroTransition shortOutro;
        shortOutro.Begin(1.825,11.0);
        app::RoutePreviewFrame shortTail;
        app::PrepareGameplayRoutePreview(terminalRoute,1.825,50.0f,shortTail,0,0.75,shortOutro.Frame(11.0));
        ok &= Check(!shortTail.spans.empty() && shortTail.turnsFarToNear.size()==1 &&
                    Near(shortTail.spans.back().toSeconds,2.05),
                    "minimum lookahead still preserves early final turn with a finite tail");
    }
    const float near = app::ScoredPathOpacity(0.0, 1.6, defaults.fadePower);
    const float far = app::ScoredPathOpacity(1.55, 1.6, defaults.fadePower);
    ok &= Check(Near(app::ScoredTurnSize(near), 1.0) &&
                app::ScoredTurnSize(far) < app::ScoredTurnSize(near) &&
                app::ScoredTurnSize(far) >= 0.4f,
                "future turn indicators brighten and grow toward the player");
    const double playhead = 1.25;
    const auto ribbon = app::BuildScoredPathRibbon(
        chart, playhead, canvas, skin);
    ok &= CheckRibbon(ribbon, playhead, 5.25, skin, chart.ticksPerBeat,
                     "full four-beat preview has connected, finite, bounded rows");
    ok &= Check(ribbon.front().opacity > 0.99f &&
                Near(ribbon.back().opacity, 0.0f) &&
                Near(ribbon.front().center.x,
                     canvas.Position(core::RoutePositionAt(chart, playhead)).x) &&
                Near(ribbon.front().center.y,
                     canvas.Position(core::RoutePositionAt(chart, playhead)).y) &&
                Near(ribbon.back().center.x,
                     canvas.Position(core::RoutePositionAt(chart, 5.25)).x),
                "ribbon starts at moving marker and fades at four-beat horizon");

    int joinedAtNinety = 0;
    for (const auto& row : ribbon)
        if (Near(row.tick, 2.0)) {
            ++joinedAtNinety;
            const double ordinaryHalfWidth = app::ScoredPathWidth(
                row.tick - playhead, locus::app::ScoredPreviewTicks(skin.lookaheadMs, chart.bpm, chart.ticksPerBeat),
                skin.pathWidth, skin.fadePower) / 2.0;
            ok &= Check(!row.startsRun &&
                        Near(std::hypot(row.offset.x, row.offset.y) /
                             ordinaryHalfWidth, std::sqrt(2.0), 0.005),
                        "90-degree corner uses one shared mitered join row");
        }
    ok &= Check(joinedAtNinety == 1,
                "one physical corner has one shared row, not separate line ends");

    // A 135-degree corner is the sharpest mitered authorable turn.
    core::Chart sharp = chart;
    sharp.turns = {{2, core::Heading::UpLeft}};
    const auto sharpRibbon = app::BuildScoredPathRibbon(
        sharp, playhead, canvas, skin);
    int sharpJunctions = 0;
    for (const auto& row : sharpRibbon) {
        if (!Near(row.tick, 2.0)) continue;
        ++sharpJunctions;
        const double base = app::ScoredPathWidth(
            row.tick - playhead, locus::app::ScoredPreviewTicks(skin.lookaheadMs, chart.bpm, chart.ticksPerBeat),
            skin.pathWidth, skin.fadePower) / 2.0;
        ok &= Check(Near(std::hypot(row.offset.x, row.offset.y) / base,
                         1.0 / std::cos(135.0 * 3.141592653589793 /
                                         360.0), 0.008),
                    "135-degree corner is finite and uses bounded shared miter");
    }
    ok &= Check(sharpJunctions == 1,
                "sharp corner does not split or create multiple overlapping tips");

    core::Chart reverse = chart;
    reverse.turns = {{2, core::Heading::Left}, {4, core::Heading::Right}};
    const auto returnRibbon = app::BuildScoredPathRibbon(
        reverse, playhead, canvas, skin);
    ok &= CheckRibbon(returnRibbon, playhead, 5.25, skin,
                     reverse.ticksPerBeat,
                     "reversed path still covers exactly the future four beats");
    int reverseBreaks = 0;
    for (std::size_t i = 1; i < returnRibbon.size(); ++i) {
        const auto& row = returnRibbon[i];
        if (!row.startsRun) continue;
        ++reverseBreaks;
        const auto& before = returnRibbon[i - 1];
        ok &= Check(Near(row.tick, before.tick) &&
                    Near(row.center.x, before.center.x) &&
                    Near(row.center.y, before.center.y) &&
                    Near(row.offset.x, -before.offset.x, 0.0005) &&
                    Near(row.offset.y, -before.offset.y, 0.0005),
                    "180-degree turn splits only the normal, not path position/time");
    }
    ok &= Check(reverseBreaks == 2,
                "two half-turns create exactly two safe ribbon run boundaries");

    // The render layer must remain immune to camera translations: shifting
    // the virtual viewport cannot introduce a different corner normal.
    app::RouteCanvas shifted = canvas;
    shifted.left += 13.25f;
    shifted.top -= 7.5f;
    const auto shiftedRibbon = app::BuildScoredPathRibbon(
        chart, playhead, shifted, skin);
    ok &= Check(shiftedRibbon.size() == ribbon.size(),
                "camera offset does not change the number of future vertices");
    if (shiftedRibbon.size() == ribbon.size()) {
        for (std::size_t i = 0; i < ribbon.size(); ++i) {
            if (!Near(shiftedRibbon[i].center.x - ribbon[i].center.x, 13.25) ||
                !Near(shiftedRibbon[i].center.y - ribbon[i].center.y, -7.5) ||
                !Near(shiftedRibbon[i].offset.x, ribbon[i].offset.x) ||
                !Near(shiftedRibbon[i].offset.y, ribbon[i].offset.y)) {
                ok &= Check(false,
                    "moving fractional camera does not break joined normals");
                break;
            }
        }
    }

    // Dense chart (24 ticks per beat), with all types of change, including
    // overlapping return geometry. No duplicate vanishing micro-segments.
    core::Chart dense = chart;
    dense.ticksPerBeat = 24;
    dense.snapDivision = 24;
    dense.lengthBeats = 240;
    dense.turns = {{24, core::Heading::DownRight},
                   {48, core::Heading::UpLeft},
                   {72, core::Heading::DownRight},
                   {96, core::Heading::UpRight},
                   {120, core::Heading::DownLeft}};
    const auto denseRibbon = app::BuildScoredPathRibbon(
        dense, 22.375, canvas, skin);
    ok &= CheckRibbon(denseRibbon, 22.375, 118.375, skin, 24,
                     "24-tick snap and multiple turn types keep exact continuity");

    core::Chart shortChart = chart;
    shortChart.lengthBeats = 4;
    shortChart.turns.clear();
    const auto ending = app::BuildScoredPathRibbon(
        shortChart, 3.5, canvas, skin);
    ok &= CheckRibbon(ending, 3.5, 4.0, skin, 1,
                     "song-end trims the horizon without drawing past last beat");
    ok &= Check(app::BuildScoredPathRibbon(
                    shortChart, 4.0, canvas, skin).empty() &&
                app::BuildScoredPathRibbon(
                    shortChart, std::numeric_limits<double>::quiet_NaN(),
                    canvas, skin).empty(),
                "empty, invalid or completed playback has no ribbon");

    // REGRESSION: valid mesh geometry is not enough. Wrong GPU-facing
    // winding caused ALL trajectory triangles to be culled while the
    // separately drawn junction dots remained visible on Windows.
    // Raylib's quads use triangles (0,1,2) and (0,2,3). Screen Y is down:
    // both signed areas must be NEGATIVE for the visible front side.
    auto winding = [](Vector2 a, Vector2 b, Vector2 c) {
        return (b.x - a.x) * (c.y - a.y) -
               (b.y - a.y) * (c.x - a.x);
    };
    core::Chart straight = chart;
    straight.turns.clear();
    const core::Heading directions[] = {
        core::Heading::Up, core::Heading::UpRight,
        core::Heading::Right, core::Heading::DownRight,
        core::Heading::Down, core::Heading::DownLeft,
        core::Heading::Left, core::Heading::UpLeft
    };
    for (const auto heading : directions) {
        straight.initialHeading = heading;
        const auto rows = app::BuildScoredPathRibbon(
            straight, 1.25, canvas, skin);
        int visibleQuads = 0;
        for (std::size_t i = 1; i < rows.size(); ++i) {
            if (rows[i].startsRun || rows[i - 1].opacity <= 0.5f ||
                rows[i].opacity <= 0.5f) continue;
            const auto quad = app::MakePathRibbonQuad(
                rows[i - 1], rows[i], 1.0f);
            const float front1 = winding(quad.vertices[0],
                                          quad.vertices[1],
                                          quad.vertices[2]);
            const float front2 = winding(quad.vertices[0],
                                          quad.vertices[2],
                                          quad.vertices[3]);
            if (front1 < -1e-3f && front2 < -1e-3f) ++visibleQuads;
        }
        ok &= Check(visibleQuads > 20,
                    "quad faces the GPU's visible side in all eight headings");
    }
    // The AA bands use the same front-facing winding in all directions.
    // A change in camera zoom must not change the physical feather width.
    for (const auto heading : directions) {
        straight.initialHeading = heading;
        const auto aaRows = app::BuildScoredPathRibbon(
            straight, 1.25, canvas, skin);
        for (float pixelScale : {0.5f, 1.0f, 2.0f}) {
            const auto a = app::MakePathRibbonCoverageRow(aaRows[4], 1.0f, pixelScale);
            const auto b = app::MakePathRibbonCoverageRow(aaRows[5], 1.0f, pixelScale);
            ok &= Check(a.opacity[0] == 0.0f && a.opacity[3] == 0.0f &&
                        Near(a.opacity[1], aaRows[4].opacity) &&
                        Near(std::hypot(a.points[0].x - a.points[1].x,
                                        a.points[0].y - a.points[1].y) * pixelScale,
                             1.0, 0.001),
                        "edge fades over one framebuffer pixel at every zoom");
            for (int band = 0; band < 3; ++band) {
                ok &= Check(winding(a.points[band], a.points[band + 1],
                                    b.points[band + 1]) < 0.0f &&
                            winding(a.points[band], b.points[band + 1],
                                    b.points[band]) < 0.0f,
                            "AA band keeps GPU-facing winding");
            }
        }
    }
    const app::PathRibbonRow narrow{{10.0f, 20.0f}, {0.0f, 0.125f},
                                    1.0f, 0.0, false, 0.125f};
    const auto narrowAA = app::MakePathRibbonCoverageRow(narrow, 1.0f, 1.0f);
    ok &= Check(Near(narrowAA.points[1].y, 20.0) &&
                Near(narrowAA.points[2].y, 20.0) &&
                Near(narrowAA.opacity[1], 0.4) &&
                Near((narrowAA.points[3].y - 20.0) * narrowAA.opacity[1], 0.25),
                "subpixel stroke preserves integrated opacity without opaque core");

    // Winding is preserved for BOTH outline and foreground stroke widths.
    const auto rows = app::BuildScoredPathRibbon(straight, 2.25, canvas, skin);
    for (float scale : {1.0f, 1.8f}) {
        const auto quad = app::MakePathRibbonQuad(
            rows[4], rows[5], scale);
        ok &= Check(winding(quad.vertices[0], quad.vertices[1],
                             quad.vertices[2]) < -1e-3f &&
                    winding(quad.vertices[0], quad.vertices[2],
                             quad.vertices[3]) < -1e-3f,
                    "path outline and foreground both use front-facing winding");
    }


    // The scored renderer uses the exact timestamp instead of the rounded
    // authoring tick. It must share the same vertex at a 500 ms bend.
    core::Chart offGrid;
    offGrid.bpm = 130.0;
    offGrid.start = {0, 0};
    offGrid.firstBeat = 0;
    offGrid.lengthBeats = 16;
    offGrid.initialHeading = core::Heading::Right;
    offGrid.turns = {{1, core::Heading::Up, 500}};
    core::TimedRoute timed;
    app::Skin timedSkin;
    timedSkin.lookaheadMs = 800.0f;
    const bool compiled = timed.Compile(offGrid, 0.0);
    ok &= Check(compiled, "compile off-grid note for scored ribbon");
    if (compiled) {
        const auto timedRows = app::BuildScoredPathRibbon(
            timed, 0.45, canvas, timedSkin);
        const Vector2 target = canvas.Position(timed.PositionAt(0.5));
        int corners = 0;
        for (const auto& row : timedRows) {
            if (!Near(row.tick, 0.5, 1e-8)) continue;
            ++corners;
            ok &= Check(Near(row.center.x, target.x) &&
                        Near(row.center.y, target.y) && !row.startsRun,
                        "scored route uses one joined vertex at exact 500ms");
        }
        ok &= Check(corners == 1 && !timedRows.empty() &&
                    Near(timedRows.front().tick, 0.45) &&
                    Near(timedRows.back().tick, 1.25),
                    "time-based preview spans precisely 800ms");
    }

    // Exercise the exact production workspace with moving camera, skin
    // changes, seeks and a cleared window. Capacity must stabilize.
    app::PathRibbonWorkspace workspace;
    const auto frame=app::MakeRoutePreview(compiledRoute,1.25,800.0f);
    app::PrepareScoredPathRibbon(frame,canvas,defaults,workspace);
    const auto sampleCapacity=workspace.samples.capacity();
    const auto rowCapacity=workspace.rows.capacity();
    bool equivalent=true;
    for(int i=0;i<128;++i) {
        auto moved=canvas;
        moved.left+=i*0.125f;
        auto styled=defaults;
        styled.pathOpacity=(i%2)?0.5f:1.0f;
        styled.fadePower=(i%3)?1.0f:2.0f;
        app::PrepareScoredPathRibbon(frame,moved,styled,workspace);
        const auto expected=app::BuildScoredPathRibbon(frame,moved,styled);
        equivalent &= expected.size()==workspace.rows.size() &&
            workspace.samples.capacity()==sampleCapacity &&
            workspace.rows.capacity()==rowCapacity;
        for(std::size_t j=0;j<expected.size() && j<workspace.rows.size();++j) {
            const auto& a=expected[j]; const auto& b=workspace.rows[j];
            equivalent &= a.tick==b.tick && a.startsRun==b.startsRun &&
                a.center.x==b.center.x && a.center.y==b.center.y &&
                a.offset.x==b.offset.x && a.offset.y==b.offset.y &&
                a.opacity==b.opacity;
        }
    }
    app::PrepareScoredPathRibbon({},canvas,skin,workspace);
    ok &= Check(equivalent && workspace.rows.empty() && workspace.samples.empty() &&
                workspace.samples.capacity()==sampleCapacity &&
                workspace.rows.capacity()==rowCapacity,
                "ribbon workspace reuses buffers, preserves exact rows, clears stale output");

    {
        app::RoutePreviewFrame cross;
        cross.ready=true;
        cross.horizonSeconds=4.0;
        cross.spans={
            {0,1,{-5,0},{5,0},core::Heading::Right},
            {1,1.5,{5,0},{5,-5},core::Heading::Up},
            {1.5,2,{5,-5},{0,-5},core::Heading::Left},
            {2,3,{0,-5},{0,5},core::Heading::Down}
        };
        app::PathRibbonWorkspace bridge;
        app::PrepareScoredPathRibbon(cross,canvas,defaults,bridge);
        ok &= Check(bridge.bridgeGaps.size()==1 &&
                    bridge.bridgeGaps.front().span==3 &&
                    Near(bridge.bridgeGaps.front().center,2.5),
                    "bridge cuts only the farther traversal");
        bool upper=false,lower=false,away=false,corner=false;
        for (const auto& row:bridge.rows) {
            if (Near(row.tick,0.5)) {
                upper=true;
                ok &= Check(Near(row.opacity,app::ScoredPathOpacity(0.5,4.0)),
                            "nearer stroke retains original alpha");
            }
            if (Near(row.tick,2.5)) {
                lower=true;
                ok &= Check(Near(row.opacity,0.0) && row.halfWidth>0,
                            "later stroke gets alpha gap without width change");
            }
            if (Near(row.tick,2.75)) {
                away=true;
                ok &= Check(Near(row.opacity,app::ScoredPathOpacity(2.75,4.0)),
                            "lower stroke recovers away from bridge");
            }
            if (Near(row.tick,2.0)) {
                corner=true;
                ok &= Check(Near(row.opacity,app::ScoredPathOpacity(2.0,4.0)),
                            "ordinary joined corner is unaffected");
            }
        }
        ok &= Check(upper && lower && away && corner,"bridge samples are present");
        auto moved=canvas;
        moved.left+=50.25f;
        moved.top-=20.5f;
        const double gapSize=bridge.bridgeGaps.empty()?0.0:bridge.bridgeGaps.front().outer;
        app::PrepareScoredPathRibbon(cross,moved,defaults,bridge);
        ok &= Check(bridge.bridgeGaps.size()==1 &&
                    Near(bridge.bridgeGaps.front().outer,gapSize),
                    "camera translation does not affect crossing");
        cross.hiddenFadeSeconds=2.0;
        app::PrepareScoredPathRibbon(cross,canvas,defaults,bridge);
        ok &= Check(bridge.bridgeGaps.empty(),"invisible Hidden upper stroke cuts no gap");
        cross.hiddenFadeSeconds=0.0;
        // A 45-degree crossing uses a wider clearance than a right angle.
        cross.spans={
            {0,1,{-5,0},{5,0},core::Heading::Right},
            {1,1.5,{5,0},{5,-5},core::Heading::Up},
            {1.5,3,{5,-5},{-5,5},core::Heading::DownLeft}
        };
        app::PrepareScoredPathRibbon(cross,canvas,defaults,bridge);
        ok &= Check(bridge.bridgeGaps.size()==1 &&
                    bridge.bridgeGaps.front().span==2 &&
                    Near(bridge.bridgeGaps.front().center,2.25),
                    "diagonal crossing also cuts only the later span");
        cross.spans={
            {0,1,{-5,0},{5,0},core::Heading::Right},
            {1,2,{5,0},{-5,0},core::Heading::Left},
            {2,3,{-5,0},{5,0},core::Heading::Right}
        };
        app::PrepareScoredPathRibbon(cross,canvas,defaults,bridge);
        ok &= Check(bridge.bridgeGaps.empty() && bridge.overlapBars.size()==2,
                    "three retraces produce one symmetric pair of round-ended hints");
        const float baseline=canvas.Position({0,0}).y;
        bool straight=true;
        for (const auto& row:bridge.rows) straight &= Near(row.center.y,baseline);
        for (const auto& bar:bridge.overlapBars)
            straight &= Near(bar.from.y,bar.to.y) &&
                bar.width>=defaults.pathWidth*0.39f && bar.width<=2.5f &&
                bar.opacity>0.4f && bar.opacity<=0.62f &&
                bar.from.x>canvas.Position({-5,0}).x &&
                bar.to.x<canvas.Position({5,0}).x;
        const auto symmetric=[&]() {
            if (bridge.overlapBars.size()!=2) return false;
            const auto& a=bridge.overlapBars[0];
            const auto& b=bridge.overlapBars[1];
            return a.from.y>baseline && b.from.y<baseline &&
                Near(a.from.y+b.from.y,2.0*baseline) &&
                Near(a.to.y+b.to.y,2.0*baseline) &&
                Near(a.from.x,b.from.x) && Near(a.to.x,b.to.x) &&
                Near(a.width,b.width) && Near(a.opacity,b.opacity);
        };
        ok &= Check(straight && symmetric(),
                    "real ribbon stays straight; readable hints mirror each other");
        const float initialOffset=bridge.overlapBars.empty()?0.0f:
            bridge.overlapBars.front().from.y-baseline;
        // Approach the next traversal: the hint translates rigidly
        // inwards, rather than bending towards the junction.
        cross.songSeconds=0.7;
        cross.fadeOriginSeconds=0.7;
        cross.spans[0].fromSeconds=0.7;
        cross.spans[0].from={2,0};
        app::PrepareScoredPathRibbon(cross,canvas,defaults,bridge);
        ok &= Check(symmetric() &&
            bridge.overlapBars.front().from.y-baseline<initialOffset &&
            Near(bridge.overlapBars.front().from.y,bridge.overlapBars.front().to.y),
            "approach collapses the rigid hint underneath the main stroke");
        cross.songSeconds=0.0;
        cross.fadeOriginSeconds=0.0;
        cross.spans[0].fromSeconds=0.0;
        cross.spans[0].from={-5,0};
        cross.spans.push_back({3,4,{5,0},{-5,0},core::Heading::Left});
        cross.spans.push_back({4,5,{-5,0},{5,0},core::Heading::Right});
        cross.horizonSeconds=20.0;
        app::PrepareScoredPathRibbon(cross,canvas,defaults,bridge);
        ok &= Check(symmetric(),
                    "many full retraces still share exactly one symmetric pair");
        cross.horizonSeconds=4.0;
        cross.spans={
            {0,1,{-5,0},{5,0},core::Heading::Right},
            {1,2,{5,0},{-8,0},core::Heading::Left}
        };
        app::PrepareScoredPathRibbon(cross,canvas,defaults,bridge);
        ok &= Check(symmetric() &&
            bridge.overlapBars.front().from.x>canvas.Position({-5,0}).x &&
            bridge.overlapBars.front().to.x<canvas.Position({5,0}).x,
            "partial retrace hint stays inside the shared interval");
        const auto beforeMove=bridge.overlapBars;
        app::PrepareScoredPathRibbon(cross,moved,defaults,bridge);
        ok &= Check(beforeMove.size()==2 && bridge.overlapBars.size()==2 &&
            Near(bridge.overlapBars[0].from.x-beforeMove[0].from.x,50.25) &&
            Near(bridge.overlapBars[0].from.y-beforeMove[0].from.y,-20.5) &&
            Near(bridge.overlapBars[1].from.x-beforeMove[1].from.x,50.25) &&
            Near(bridge.overlapBars[1].from.y-beforeMove[1].from.y,-20.5),
            "hint layout follows camera translation without a side change");
        cross.hiddenFadeSeconds=2.0;
        app::PrepareScoredPathRibbon(cross,canvas,defaults,bridge);
        ok &= Check(bridge.overlapBars.empty(),"Hidden does not expose overlap hints");
        cross.hiddenFadeSeconds=0.0;
        cross.outroTail=true;
        app::PrepareScoredPathRibbon(cross,canvas,defaults,bridge);
        ok &= Check(bridge.overlapBars.empty(),"outro does not retain overlap decoration");
        app::PrepareScoredPathRibbon({},canvas,defaults,bridge);
        ok &= Check(bridge.bridgeGaps.empty() && bridge.crossingBounds.empty() &&
                    bridge.overlapBars.empty() && bridge.overlapEvents.empty() &&
                    bridge.overlapIntervals.empty(),
                    "empty preview clears bridge state");
    }

    if (!ok) return 1;
    std::cout << "PATH_MESH_PASS joined=90,135 reverse=180 dense=24 continuous=1\n";
    return 0;
}
