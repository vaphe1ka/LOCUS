#include "app/skin_menu.h"
#include "app/skin_menu_layout.h"
#include "app/skin_hue_geometry.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace locus::app {
using namespace skin_detail;
namespace {

void ChangeColorPointer(Vector2 mouse, Skin& skin, SkinUi& ui) {
    if (ui.draggingColor == 0) return;
    Color& color = SkinColor(skin, ui.selectedColor);
    SkinHsv hsv = SkinColorToHsv(color);
    if (hsv.s < 0.0001f) hsv.h = ui.pickerHue;
    if (ui.draggingColor == 1) {
        ui.pickerHue = SkinHueFromPointer(mouse, SkinColorWheelCenter());
        hsv.h = ui.pickerHue;
        if (hsv.s < 0.0001f) hsv.s = 0.8f;
        if (hsv.v < 0.001f) hsv.v = 1.0f;
    } else {
        const Rectangle square = SkinColorSquareRect();
        hsv.s = std::clamp((mouse.x - square.x) / square.width, 0.0f, 1.0f);
        hsv.v = 1.0f - std::clamp((mouse.y - square.y) / square.height,
                                 0.0f, 1.0f);
        hsv.h = ui.pickerHue;
    }
    const Color chosen = SkinColorFromHsv(hsv, color.a);
    if (chosen.r != color.r || chosen.g != color.g || chosen.b != color.b) {
        color = chosen;
        ui.dirty = true;
    }
    ui.notice = "PREVIEW UPDATED - SAVE TO APPLY / HEX SUPPORTS ALPHA";
    ui.noticeError = false;
}

bool InWheelRing(Vector2 p) {
    const auto center = SkinColorWheelCenter();
    const float dist = std::hypot(p.x - center.x, p.y - center.y);
    return dist >= kWheelInner && dist <= kWheelOuter;
}

} // namespace

ViewportTransform SkinColorWheelViewport(Rectangle bounds) noexcept {
    constexpr float diameter = 2.0f * kWheelOuter;
    const float scale = bounds.width > 0.0f && bounds.height > 0.0f
        ? std::min(bounds.width, bounds.height) / diameter : 0.0f;
    const Vector2 center = SkinColorWheelCenter();
    return {scale, bounds.x + bounds.width * 0.5f - center.x * scale,
                   bounds.y + bounds.height * 0.5f - center.y * scale};
}

void BeginSkinColorDrag(Vector2 logicalMouse, Skin& skin, SkinUi& ui) {
    ui.draggingColor = 0;
    if (ui.page != 2) return;
    if (InWheelRing(logicalMouse)) ui.draggingColor = 1;
    else if (CheckCollisionPointRec(logicalMouse, SkinColorSquareRect())) ui.draggingColor = 2;
    ChangeColorPointer(logicalMouse, skin, ui);
}
void UpdateSkinColorDrag(Vector2 logicalMouse, Skin& skin, SkinUi& ui) {
    if (ui.draggingColor != 0) ChangeColorPointer(logicalMouse, skin, ui);
}

Rectangle SkinColorSquareRect() { return {388, 274, 82, 82}; }
Vector2 SkinColorWheelCenter() { return {429, 315}; }
} // namespace locus::app
