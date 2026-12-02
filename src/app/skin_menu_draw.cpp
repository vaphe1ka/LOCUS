#include "app/skin_menu.h"
#include "app/gameplay_hud.h"
#include "app/skin_menu_layout.h"
#include "app/skin_preview_session.h"
#include "app/image_asset_texture.h"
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

void DrawNativeSkinPreview(Font font,const Skin& skin,Rectangle bounds,
    const SkinPreviewSession& session,PathRibbonWorkspace& ribbon,double now,
    const ImageAssetTexture* background) {
    if (bounds.width<50.0f || bounds.height<50.0f) return;
    const auto frame=FitWindowPreview(bounds,GetScreenWidth(),GetScreenHeight());
    if (frame.width<=0 || frame.height<=0) return;
    DrawRectangleRec(bounds,Color{13,16,24,255});
    DrawRectangleRec(frame,skin.background);
    if (background && background->Ready())
        background->DrawCover(frame,skin.BackgroundVeil());
    const auto* view=session.View();
    if (!view || !view->timedRoute || !view->routePreview) return;
    // Render a real 540-unit field inside the panel, not a rescaled
    // approximation. Outline AA, bridge clearances, speed and HUD now
    // have exactly the same logical dimensions as the actual game.
    const float scale=std::min(frame.width,frame.height)/kVirtualHeight;
    const ViewportTransform viewport{scale,
        frame.x+(frame.width-kVirtualWidth*scale)*0.5f,
        frame.y+(frame.height-kVirtualHeight*scale)*0.5f};
    BeginMode2D(viewport.Camera());
    const auto hud=session.Hud();
    DrawPlayGridInViewport(font,*view,now,viewport,viewport.ToVirtualBounds(frame),&ribbon,&hud);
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
