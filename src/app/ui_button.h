#pragma once

#include "raylib.h"
#include "app/ui_theme.h"
#include "app/ui_text.h"

#include <algorithm>

namespace locus::app {

// Presentation-only button component. Geometry/hitboxes stay with their
// screen layout; all buttons use the same drawing implementation. Skin,
// menu and editor remain distinct presets so no visual behaviour changes.
struct UiButtonStyle {
    Color fill{};
    Color selectedFill{};
    Color stroke{};
    Color selectedStroke{};
    Color text{};
    float roundness = 0.12f;
    int segments = 5;
    float strokeWidth = 1.5f;
    float selectedStrokeWidth = 1.5f;
    float fontSize = 17.0f;
    float fontSpacing = 1.0f;
};

inline UiButtonStyle MenuButtonStyle(Color tint) noexcept {
    const auto& theme = ApprovedUiTheme();
    return {theme.surface, UiMix(theme.surface, tint, 0.28f),
            UiOpacity(tint, 0.67f), tint, theme.foreground,
            0.23f, 10, 1.1f, 1.6f, 17.0f, 1.0f};
}

inline void DrawUiButtonChrome(Rectangle rect, const UiButtonStyle& style,
                               bool selected = false) {
    DrawRectangleRounded(rect, style.roundness, style.segments,
                         selected ? style.selectedFill : style.fill);
    DrawRectangleRoundedLinesEx(rect, style.roundness, style.segments,
                                selected ? style.selectedStrokeWidth
                                         : style.strokeWidth,
                                selected ? style.selectedStroke : style.stroke);
}

inline void DrawUiButton(Font font, Rectangle rect, const char* caption,
                         const UiButtonStyle& style, bool selected = false) {
    DrawUiButtonChrome(rect, style, selected);
    const Vector2 measured = MeasureTextEx(
        font, caption, style.fontSize, style.fontSpacing);
    DrawTextEx(font, caption,
               {rect.x + (rect.width - measured.x) * 0.5f,
                rect.y + (rect.height - measured.y) * 0.5f},
               style.fontSize, style.fontSpacing, style.text);
}


enum class UiButtonVariant { Blue, Neutral, Quiet };

// Specialized raylib pause overlay. RmlUi owns all ordinary menu buttons.
inline UiButtonStyle ApprovedButtonStyle(
    UiButtonVariant variant,
    const UiTheme& theme = ApprovedUiTheme()) noexcept {
    UiButtonStyle style{};
    style.fontSize = theme.fontSize;
    style.fontSpacing = 1.0f;
    style.roundness = 0.25f; // Overridden using actual pixel radius at draw.
    style.segments = 12;
    style.strokeWidth = 1.0f;
    style.selectedStrokeWidth = 1.0f;
    style.text = theme.foreground;
    style.fill = theme.surface;
    style.selectedFill = theme.raised;
    style.stroke = theme.divider;
    style.selectedStroke = theme.softBlue;
    switch (variant) {
        case UiButtonVariant::Blue:
            style.fill = theme.softBlue;
            style.selectedFill = UiMix(theme.softBlue, theme.foreground, 0.22f);
            style.stroke = theme.softBlue;
            style.selectedStroke = style.selectedFill;
            style.text = theme.onAccent;
            break;
        case UiButtonVariant::Neutral:
            break;
        case UiButtonVariant::Quiet:
            // Exit is a real button with a deliberate hit area and clear
            // border, not an almost invisible line of text.
            style.fill = UiMix(theme.background, theme.surface, 0.80f);
            style.selectedFill = UiMix(theme.surface, theme.rose, 0.18f);
            style.stroke = UiOpacity(theme.secondaryText, 0.46f);
            style.selectedStroke = UiOpacity(theme.rose, 0.86f);
            style.text = theme.foreground;
            break;
    }
    return style;
}

// Hover is draw-only; the gameplay pause hitbox never changes.
inline void DrawUiThemedButton(
    Font font,Rectangle bounds,const char* caption,
    UiButtonVariant variant,bool hovered=false,
    const UiTheme& theme=ApprovedUiTheme(),float fontSizeOverride=0.0f) {
    auto style=ApprovedButtonStyle(variant,theme);
    if(fontSizeOverride>0.0f) style.fontSize=fontSizeOverride;
    if(hovered) {
        style.fill=style.selectedFill;
        style.stroke=style.selectedStroke;
    }
    style.roundness=UiRoundness(bounds,theme.buttonRadiusPx);
    DrawUiButtonChrome(bounds,style,false);
    const auto label=UiFitText(font,caption?caption:"",
        std::max(0.0f,bounds.width-20.0f),style.fontSize,style.fontSpacing);
    if(label.empty()) return;
    const auto measured=MeasureTextEx(font,label.c_str(),style.fontSize,style.fontSpacing);
    DrawTextEx(font,label.c_str(),
        {bounds.x+(bounds.width-measured.x)*.5f,bounds.y+(bounds.height-measured.y)*.5f},
        style.fontSize,style.fontSpacing,style.text);
}

} // namespace locus::app
