#include "app/skin_menu.h"
#include "app/gameplay_hud.h"
#include "app/skin_menu_layout.h"
#include "app/skin_preview_geometry.h"
#include "app/skin_hue_geometry.h"
#include "app/route_renderer.h"
#include "app/visual_style.h"
#include "app/viewport.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace locus::app {
using namespace skin_detail;
namespace {
constexpr Color kText{225, 232, 240, 255};
constexpr Color kMuted{173, 185, 213, 255};
constexpr Color kPanel{33, 39, 61, 255};

void PreviewPath(Font font, const Skin& skin,
                 const ViewportTransform& nativeTransform) {
    const Rectangle area{605.0f, 193.0f, 298.0f, 248.0f};
    const Rectangle frame{641.0f, 220.0f, 191.0f, 200.0f};
    DrawRectangleRounded(area, 0.07f, 6, skin.background);
    DrawRectangleRoundedLinesEx(area, 0.07f, 6, 1.2f, kMuted);

    // The SKIN preview clips like the real gameplay square,
    // including thick outline strokes and partially visible junctions.
    const auto clip = nativeTransform.Scissor(frame);
    BeginScissorMode(clip.x, clip.y, clip.width, clip.height);
    const float worldScale=SkinPreviewWorldScale(frame);
    const Skin scaled=SkinForPreview(skin,worldScale);
    const auto& sampleRoute=SkinPreviewRoute();
    const float step=StepForTimedRoute(skin.baseSpeedPxPerSecond,sampleRoute)*worldScale;
    // Steady rightward travel: the avatar appears ahead of the
    // camera center by the same speed-dependent lag as in PLAY.
    const float lagPx = std::min(
        72.0f, skin.baseSpeedPxPerSecond * skin.cameraLagMs / 1000.0f) *
        worldScale;
    // One exact-time route and the same world-size proportions as PLAY.
    const auto preview = MakeRoutePreview(sampleRoute, 0.0, skin.lookaheadMs);
    const RouteCanvas canvas{687.0f + lagPx, 335.0f, step,
                             preview.marker};
    const Vector2 marker = DrawTimedRouteTrajectory(preview, canvas, scaled);
    DrawTimedRouteJunctions(preview, canvas, scaled);
    const float radius=scaled.playerRadius;
    DrawCircleV(marker, std::max(radius + 3.0f*worldScale, radius * skin.hitFlashScale * 1.5f),
                WithOpacity(skin.hitFlash, 0.32f));
    if (skin.playerGlow)
        DrawCircleV(marker, radius * 1.65f, WithOpacity(skin.player, 0.2f));
    DrawCircleV(marker, radius, skin.player);
    DrawCircleV(marker, radius * 0.33f, skin.playerCore);

    // Show the actual adjustable semicircular end cap on an overlapping
    // right -> left route segment. The same helper draws PLAY and EDITOR.
    const Vector2 turnPoint{784.0f, 385.0f};
    const float proximity = ScoredPathOpacity(0.35,1.0,skin.fadePower);
    const float opacity = proximity * skin.pathOpacity;
    const float junctionRadius = std::min(scaled.junctionRadius,
                                         step*preview.ticksPerBeat*0.45f)
        * ScoredTurnSize(proximity);
    DrawSoftRouteLine({723.0f, turnPoint.y}, turnPoint,
               ScoredPathWidthFromOpacity(proximity,scaled.pathWidth),
               WithOpacity(skin.trajectory, opacity));
    DrawReverseCap(turnPoint, junctionRadius, core::Heading::Left,
                   skin.junction, opacity, skin.junctionGlow,
                   skin.reverseCapScale);
    DrawCircleV(turnPoint, junctionRadius,
                WithOpacity(skin.junction, opacity));
    DrawCircleV(turnPoint, junctionRadius * 0.35f,
                WithOpacity(skin.playerCore, opacity));
    EndScissorMode();

    DrawGameplayFieldEdges(frame,area,skin.fieldBorder);
    // Preview exactly the same HUD layout and palette with illustrative
    // statistics, rather than maintaining a second UI.
    GameplayHudStats sample;
    sample.grades = {42, 6, 1, 2};
    sample.combo = 18;
    HitErrorHistory errors;
    errors.Record({core::Grade::Perfect,0,-0.022},0.0);
    errors.Record({core::Grade::Good,0,0.083},0.2);
    errors.Record({core::Grade::Perfect,0,0.012},0.4);
    DrawGameplayHud(font,LayoutGameplayHud(area,frame),sample,skin,&errors,0.5);
}

void DrawColorPickerWheel(const Skin& skin, const SkinUi& ui) {
    const Vector2 center = SkinColorWheelCenter();
    const Color current = SkinColor(skin, ui.selectedColor);
    SkinHsv hsv = SkinColorToHsv(current);
    if (hsv.s < 0.0001f) hsv.h = ui.pickerHue;
    // Native raylib primitives draw this wheel. No external GUI framework,
    // texture files, or R/G/B/A sliders are needed.
    for (int i = 0; i < 120; ++i) {
        const float startHue = i / 120.0f;
        const float endHue = (i + 1.0f) / 120.0f;
        const Color tint = SkinColorFromHsv({
            (startHue + endHue) * 0.5f, 1.0f, 1.0f
        });
        // raylib DrawRing and the pointer both use cos(angle) for x
        // and sin(angle) for y. Draw the same increasing hue interval.
        DrawRing(center, kWheelInner, kWheelOuter,
                 SkinRingAngleForHue(startHue),
                 SkinRingAngleForHue(endHue), 2, tint);
    }
    const Vector2 marker{
        center.x + 74.0f * std::cos(hsv.h * 2.0f * kPi),
        center.y + 74.0f * std::sin(hsv.h * 2.0f * kPi)
    };
    DrawCircleV(marker, 7.0f, kText);
    DrawCircleV(marker, 4.0f, SkinColorFromHsv({hsv.h, 1.0f, 1.0f}));

    const Rectangle square = SkinColorSquareRect();
    constexpr int kSteps = 24;
    const float dx = square.width / kSteps;
    const float dy = square.height / kSteps;
    for (int y = 0; y < kSteps; ++y) {
        for (int x = 0; x < kSteps; ++x) {
            const float saturation = (x + 0.5f) / kSteps;
            const float value = 1.0f - (y + 0.5f) / kSteps;
            DrawRectangleRec({square.x + x * dx, square.y + y * dy,
                              dx + 0.2f, dy + 0.2f},
                             SkinColorFromHsv({hsv.h, saturation, value}));
        }
    }
    DrawRectangleLinesEx(square, 1.0f, kText);
    const Vector2 selection{square.x + hsv.s * square.width,
                            square.y + (1.0f - hsv.v) * square.height};
    DrawCircleV(selection, 5.0f, kPanel);
    DrawCircleLines(static_cast<int>(selection.x),
                    static_cast<int>(selection.y), 5.0f, kText);
}

} // namespace

void DrawNativeSkinPreview(Font font, const Skin& skin, Rectangle bounds) {
    // Reuse the pre-migration preview instead of rendering an approximate
    // lookalike. Gameplay path width, fade, reverse caps and HUD remain shared.
    if (bounds.width < 50.0f || bounds.height < 50.0f) return;
    constexpr Rectangle designArea{605.0f, 193.0f, 298.0f, 248.0f};
    const float scale = std::min(bounds.width / designArea.width,
                                 bounds.height / designArea.height);
    const ViewportTransform viewport{
        scale,
        bounds.x + (bounds.width - designArea.width * scale) * 0.5f
            - designArea.x * scale,
        bounds.y + (bounds.height - designArea.height * scale) * 0.5f
            - designArea.y * scale
    };
    DrawRectangleRec(bounds, skin.background);
    Camera2D camera{};
    camera.offset = {viewport.offsetX, viewport.offsetY};
    camera.target = {0.0f, 0.0f};
    camera.zoom = viewport.scale;
    BeginMode2D(camera);
    PreviewPath(font, skin, viewport);
    EndMode2D();
}

void DrawNativeSkinColorWheel(const Skin& skin, const SkinUi& ui,
                              Rectangle bounds, Rectangle clipBounds) {
    if (bounds.width < 80.0f || bounds.height < 80.0f ||
        clipBounds.width <= 0.0f || clipBounds.height <= 0.0f) return;
    const float left = std::max(bounds.x, clipBounds.x);
    const float top = std::max(bounds.y, clipBounds.y);
    const float right = std::min(bounds.x + bounds.width,
                                 clipBounds.x + clipBounds.width);
    const float bottom = std::min(bounds.y + bounds.height,
                                  clipBounds.y + clipBounds.height);
    if (right <= left || bottom <= top) return;
    const int x = static_cast<int>(std::floor(left));
    const int y = static_cast<int>(std::floor(top));
    const int w = static_cast<int>(std::ceil(right)) - x;
    const int h = static_cast<int>(std::ceil(bottom)) - y;
    BeginScissorMode(x, y, w, h);
    const auto viewport = SkinColorWheelViewport(bounds);
    Camera2D camera{};
    camera.offset = {viewport.offsetX, viewport.offsetY};
    camera.target = {0.0f, 0.0f};
    camera.zoom = viewport.scale;
    BeginMode2D(camera);
    DrawColorPickerWheel(skin, ui);
    EndMode2D();
    EndScissorMode();
}

} // namespace locus::app
