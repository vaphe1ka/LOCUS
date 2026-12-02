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

void DrawPlayGridInViewport(Font font,const GameplayView& gameplay,double now,
    const ViewportTransform& transform,Rectangle visible,PathRibbonWorkspace* ribbon,
    const GameplayHudStats* hudOverride) {
    // Both route and marker use the SAME camera transform. The follower
    // only uses the player's current position and is updated by
    // PlayPresentation, not during rendering. Settle at the final click during the outro.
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
        PrepareGameplayRoutePreview(*route,gameplay.songSeconds,gameplay.skin.lookaheadMs,
            standalone,gameplay.judge.Mods(),gameplay.practiceSpeed,gameplay.outro,gameplay.spectator);
    const RoutePreviewFrame& preview = gameplay.routePreview
        ? *gameplay.routePreview : standalone;
    const float step = StepForTimedRoute(
        gameplay.skin.baseSpeedPxPerSecond, *route, gameplay.practiceSpeed);
    GameplayCamera camera(gameplay.outro.active?OutroCameraTarget(*route,gameplay.outro):preview.marker,step);
    if (gameplay.hasCameraAnchor) camera.world = gameplay.cameraAnchor;
    const auto canvas = camera.Canvas();

    // Scissor coordinates are physical pixels while all world points remain
    // projected into the virtual 960x540 resolution.
    // Gameplay uses the actual window height, not the 16:9 letterboxed
    // UI fitting scale. For any landscape window, the square reaches both
    // top and bottom pixel edges; portrait windows are width-limited.
    const auto clip = transform.Scissor(kGameplayWorldViewport);
    BeginScissorMode(clip.x, clip.y, clip.width, clip.height);

    // PLAY and editor TEST: the camera gently trails player motion,
    // including turns. No predictive aiming, past trail, grid or debug UI.
    PathRibbonWorkspace standaloneRibbon;
    const Vector2 marker=DrawTimedRouteTrajectory(preview,canvas,gameplay.skin,
        ribbon?*ribbon:standaloneRibbon);
    locus::app::DrawTimedRouteJunctions(
        preview, canvas, gameplay.skin);
    const float visibility=!preview.markerVisible ? 0.0f : gameplay.outro.active
        ? (gameplay.outro.departureProgress>=1.0f?0.0f:ScoredPathOpacity(
            preview.FadeAhead(preview.songSeconds),preview.horizonSeconds,gameplay.skin.fadePower))
        : 1.0f;
    const float markerRadius=gameplay.skin.playerRadius;
    if (visibility>0.0f) {
        if (gameplay.skin.playerGlow)
            DrawCircleV(marker,markerRadius*1.65f,WithOpacity(gameplay.skin.player,0.22f*visibility));
        DrawCircleV(marker,markerRadius,WithOpacity(gameplay.skin.player,visibility));
        DrawCircleV(marker,markerRadius*0.33f,WithOpacity(gameplay.skin.playerCore,visibility));
        if (gameplay.showHitFlash) {
            auto flash=gameplay.hitFlash.Sample(now);
            flash.intensity*=visibility;
            DrawPlayerHitFlash(marker,markerRadius,flash,gameplay.skin);
        }
    }
    EndScissorMode();

    // The world camera and its square remain unchanged. Anchor the HUD
    // to the full visible window, including narrow and portrait layouts.
    DrawGameplayFieldEdges(kGameplayWorldViewport,visible,gameplay.skin.fieldBorder);
    // Composite after the world, background and field edges, but before HUD
    // and pause dialogs. The hole follows the marker, not the lagging camera.
    if (core::HasMod(gameplay.judge.Mods(),core::PlayMod::Flashlight)) {
        if (preview.markerVisible) DrawFlashlightMask(marker,visible);
        else DrawRectangleRec(visible,BLACK);
    }
    const auto layout = LayoutGameplayHud(visible,kGameplayWorldViewport);
    DrawGameplayHud(font,layout,hudOverride?*hudOverride:
                    MakeGameplayHudStats(gameplay.judge,gameplay.practiceSpeed,gameplay.watchingReplay),
                    gameplay.skin,&gameplay.hitFlash.Errors(),now);
    if (now < gameplay.adjustmentNoticeUntil)
        DrawGameplayNotice(font,layout,gameplay.adjustmentNotice,gameplay.skin);
}

void DrawPlayGrid(Font font,const GameplayView& gameplay,double now,
                  PathRibbonWorkspace* ribbon) {
    const auto transform=ViewportTransform::Gameplay(GetScreenWidth(),GetScreenHeight());
    const auto visible=transform.ToVirtualBounds({0.0f,0.0f,
        static_cast<float>(GetScreenWidth()),static_cast<float>(GetScreenHeight())});
    DrawPlayGridInViewport(font,gameplay,now,transform,visible,ribbon);
}
} // namespace locus::app
