#include "app/gameplay_ui.h"
#include "app/gameplay_hud.h"
#include "app/path_mesh.h"

#include "app/visual_style.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace locus::app {
namespace {
// Opaque inverse-circle mask in the same logical screen space as the
// actual player marker. No render target, stencil state or per-frame heap
// allocation is needed; the outer polygon covers even ultrawide viewports.
void DrawFlashlightMask(Vector2 center, Rectangle visible) {
    constexpr float radius = 72.0f; // 144 / 540 of the playfield diameter.
    constexpr std::size_t segments = 128;
    static const auto unitCircle = [] {
        std::array<Vector2,segments+1> points{};
        for (std::size_t i=0;i<segments;++i) {
            const double angle = 6.283185307179586 * i / segments;
            points[i] = {static_cast<float>(std::cos(angle)),
                         static_cast<float>(std::sin(angle))};
        }
        points.back() = points.front();
        return points;
    }();
    const float dx = std::max(std::abs(center.x-visible.x),
                              std::abs(center.x-visible.x-visible.width));
    const float dy = std::max(std::abs(center.y-visible.y),
                              std::abs(center.y-visible.y-visible.height));
    const float outer = std::max(radius+1.0f,std::hypot(dx,dy)*1.01f+2.0f);
    std::array<Vector2,2*(segments+1)> strip{};
    for (std::size_t i=0;i<=segments;++i) {
        const auto p = unitCircle[i];
        strip[2*i] = {center.x+p.x*outer,center.y+p.y*outer};
        strip[2*i+1] = {center.x+p.x*radius,center.y+p.y*radius};
    }
    DrawTriangleStrip(strip.data(),static_cast<int>(strip.size()),BLACK);
}
} // namespace

void DrawPlayGrid(Font font,const GameplayView& gameplay,double now,
                  PathRibbonWorkspace* ribbon) {
    // Both route and marker use the SAME camera transform. The follower
    // only uses the player's current position and is updated by
    // PlayPresentation, not during rendering. Freeze during the outro.
    const double displaySeconds = gameplay.outro.active
        ? OutroRouteSeconds(gameplay.outro,gameplay.skin.baseSpeedPxPerSecond,
                            gameplay.practiceSpeed) : gameplay.songSeconds;
    // A normal PLAY frame borrows the immutable compiled route. The fallback
    // is for separately rendered transition frames that have no controller.
    core::TimedRoute transientRoute;
    const core::TimedRoute* route = gameplay.timedRoute;
    if (!route) {
        if (transientRoute.Compile(gameplay.chart, gameplay.offsetSeconds))
            route = &transientRoute;
    }
    if (!route) return;
    RoutePreviewFrame standalone;
    if (!gameplay.routePreview)
        PrepareRoutePreview(*route, gameplay.outro.active
            ? std::min(displaySeconds,route->EndSeconds()) : displaySeconds,
            gameplay.skin.lookaheadMs,
                            standalone,gameplay.judge.Mods(),gameplay.practiceSpeed);
    const RoutePreviewFrame& preview = gameplay.routePreview
        ? *gameplay.routePreview : standalone;
    const float step = StepForTimedRoute(
        gameplay.skin.baseSpeedPxPerSecond, *route, gameplay.practiceSpeed);
    GameplayCamera camera(preview.marker, step);
    if (gameplay.hasCameraAnchor) camera.world = gameplay.cameraAnchor;
    const auto canvas = camera.Canvas();

    // Scissor coordinates are physical pixels while all world points remain
    // projected into the virtual 960x540 resolution.
    // Gameplay uses the actual window height, not the 16:9 letterboxed
    // UI fitting scale. For any landscape window, the square reaches both
    // top and bottom pixel edges; portrait windows are width-limited.
    const auto transform = locus::app::ViewportTransform::Gameplay(
        GetScreenWidth(), GetScreenHeight());
    const auto clip = transform.Scissor(kGameplayWorldViewport);
    BeginScissorMode(clip.x, clip.y, clip.width, clip.height);

    // PLAY and editor TEST: the camera gently trails player motion,
    // including turns. No predictive aiming, past trail, grid or debug UI.
    PathRibbonWorkspace standaloneRibbon;
    Vector2 marker=DrawTimedRouteTrajectory(preview,canvas,gameplay.skin,
        ribbon?*ribbon:standaloneRibbon);
    locus::app::DrawTimedRouteJunctions(
        preview, canvas, gameplay.skin);
    // A single extension is legal only beyond the authored endpoint.
    // Before then the ordinary ribbon and marker follow the real route.
    const float pastEnd=gameplay.outro.active ? OutroPastEndPx(gameplay.outro,
        route->EndSeconds(),gameplay.skin.baseSpeedPxPerSecond,
        gameplay.practiceSpeed) : 0.0f;
    if (pastEnd>0.0f) {
        Vector2 direction{};
        constexpr float d = 0.70710678f;
        using Heading = locus::core::Heading;
        switch (gameplay.outro.outgoing) {
            case Heading::Right: direction = {1.0f, 0.0f}; break;
            case Heading::Left: direction = {-1.0f, 0.0f}; break;
            case Heading::Up: direction = {0.0f, -1.0f}; break;
            case Heading::Down: direction = {0.0f, 1.0f}; break;
            case Heading::UpRight: direction = {d, -d}; break;
            case Heading::DownRight: direction = {d, d}; break;
            case Heading::DownLeft: direction = {-d, d}; break;
            case Heading::UpLeft: direction = {-d, -d}; break;
        }
        DrawSoftRouteLine(marker,
                   {marker.x + direction.x * (pastEnd+900.0f),
                    marker.y + direction.y * (pastEnd+900.0f)},
                   std::max(1.0f, gameplay.skin.pathWidth * 0.7f),
                   locus::app::WithOpacity(gameplay.skin.trajectory, 0.65f));
        marker.x += direction.x * pastEnd;
        marker.y += direction.y * pastEnd;
    }
    const float markerRadius = gameplay.skin.playerRadius;
    if (gameplay.skin.playerGlow)
        DrawCircleV(marker, markerRadius * 1.65f,
                    locus::app::WithOpacity(gameplay.skin.player, 0.22f));
    DrawCircleV(marker, markerRadius, gameplay.skin.player);
    DrawCircleV(marker, markerRadius * 0.33f, gameplay.skin.playerCore);
    if (gameplay.showHitFlash) {
        locus::app::DrawPlayerHitFlash(
            marker, markerRadius, gameplay.hitFlash.Sample(now), gameplay.skin);
    }
    EndScissorMode();

    // The world camera and its square remain unchanged. Anchor the HUD
    // to the full visible window, including narrow and portrait layouts.
    const Rectangle visible = transform.ToVirtualBounds(
        {0.0f,0.0f,static_cast<float>(GetScreenWidth()),
                   static_cast<float>(GetScreenHeight())});
    DrawGameplayFieldEdges(kGameplayWorldViewport,visible,gameplay.skin.fieldBorder);
    // Composite after the world, background and field edges, but before HUD
    // and pause dialogs. The hole follows the marker, not the lagging camera.
    if (core::HasMod(gameplay.judge.Mods(),core::PlayMod::Flashlight))
        DrawFlashlightMask(marker,visible);
    const auto layout = LayoutGameplayHud(visible,kGameplayWorldViewport);
    DrawGameplayHud(font,layout,MakeGameplayHudStats(gameplay.judge,gameplay.practiceSpeed,
                                                     gameplay.watchingReplay),
                    gameplay.skin,&gameplay.hitFlash.Errors(),now);
    if (now < gameplay.adjustmentNoticeUntil)
        DrawGameplayNotice(font,layout,gameplay.adjustmentNotice,gameplay.skin);
}

} // namespace locus::app
