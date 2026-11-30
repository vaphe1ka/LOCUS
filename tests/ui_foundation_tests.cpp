#include "app/ui_button.h"
#include "app/ui_theme.h"
#include "app/viewport.h"
#include "app/play_modal_layout.h"
#include "app/screen_flow.h"
#include "app/gameplay_hud.h"
#include "app/results_keyboard_input.h"
#include "app/menu_controller.h"

#include <cmath>
#include <iostream>

using namespace locus::app;

namespace {
bool Check(bool condition, const char* message) {
    if (!condition) std::cerr << "UI_FOUNDATION_FAIL " << message << '\n';
    return condition;
}
bool Near(float lhs, float rhs, float tolerance = 0.015f) {
    return std::abs(lhs - rhs) <= tolerance;
}
}

int main() {
    bool ok = true;
    {
        FrameInput input;
        ok &= Check(SkinFileShortcut(input)==SkinCommand::None,
                    "SKINS has no implicit default file action");
        input.editorOpen = true;
        ok &= Check(SkinFileShortcut(input)==SkinCommand::Load,
                    "SKINS consumes configured Open shortcut");
        input.editorSave = true;
        ok &= Check(SkinFileShortcut(input)==SkinCommand::Save,
                    "SKINS consumes configured Save shortcut");
        input.editorSaveAs = true;
        ok &= Check(SkinFileShortcut(input)==SkinCommand::SaveAs,
                    "SKINS consumes configured Save As before Save");
        SuppressGlobalMenuShortcuts(input);
        ok &= Check(SkinFileShortcut(input)==SkinCommand::None,
                    "focused fields and modal suppression clear skin file shortcuts");
    }
    {
        FrameInput input;
        input.startPressed = true;
        input.openEditorPressed = true;
        input.restartPressed = true;
        input.closeRequested = true;
        const auto keyboard = TakeResultsKeyboard(input);
        ok &= Check(!input.startPressed && !input.openEditorPressed &&
                    !input.restartPressed && input.closeRequested,
                    "RESULTS separates collected commands without swallowing OS close");
        input.openEditorPressed = true; // Native focused EDIT or pointer action.
        ApplyResultsKeyboard(input,keyboard,false,true);
        ok &= Check(input.openEditorPressed && !input.startPressed &&
                    !input.restartPressed,
                    "RESULTS native command wins over other keyboard commands");
        input = {};
        ApplyResultsKeyboard(input,keyboard,false,false);
        ok &= Check(input.openEditorPressed && !input.startPressed &&
                    !input.restartPressed,
                    "RESULTS configured Edit shortcut has one deterministic owner");
        input = {};
        ApplyResultsKeyboard(input,{true,true,false,false},false,false);
        ok &= Check(input.restartPressed && !input.startPressed,
                    "RESULTS accepts configured Retry shortcut");
        input = {};
        ApplyResultsKeyboard(input,{true,true,true,false},true,false);
        ok &= Check(!input.startPressed && !input.restartPressed && !input.openEditorPressed,
                    "historical result never starts or edits a live chart");
        ApplyResultsKeyboard(input,{true,true,true,true},true,false);
        ok &= Check(input.backPressed && !input.startPressed &&
                    !input.restartPressed && !input.openEditorPressed,
                    "historical result preserves configured Back/Home");
    }
    {
        AppState state;
        state.screen = Screen::Play;
        ok &= Check(HideGameplayCursor(state,false,true) &&
                    !HideGameplayCursor(state,true,true) &&
                    !HideGameplayCursor(state,false,false),
                    "cursor hides only during focused unpaused gameplay");
        state.levelExitConfirmation = true;
        ok &= Check(!HideGameplayCursor(state,false,true),"leave confirmation restores cursor");
        state.levelExitConfirmation = false;
        state.quitConfirmation = true;
        ok &= Check(!HideGameplayCursor(state,false,true),"quit confirmation restores cursor");
        state.quitConfirmation = false;
        state.screen = Screen::SongSelect;
        ok &= Check(!HideGameplayCursor(state,false,true),"library restores cursor");
        for (const auto size : {Vector2{1536,960},Vector2{2560,1080},
                                Vector2{900,1200}}) {
            const int w=static_cast<int>(size.x), h=static_cast<int>(size.y);
            const auto transform=ViewportTransform::Gameplay(w,h);
            for (const Rectangle button : {kPlayResumeButton,kPlayRetryButton,kPlayLeaveButton}) {
                const Vector2 mouse{transform.offsetX+(button.x+button.width*0.5f)*transform.scale,
                                    transform.offsetY+(button.y+button.height*0.5f)*transform.scale};
                ok &= Check(PlayButtonHit(button,mouse,w,h) &&
                            mouse.x>=0 && mouse.x<size.x && mouse.y>=0 && mouse.y<size.y,
                            "vertical pause buttons use visible shared hitboxes");
            }
        }
    }
    // Grades must fit entirely outside the route clip, or be hidden.
    for (const auto size : {Vector2{1920,1080},Vector2{2560,1080},
                            Vector2{800,450},Vector2{1280,1024},
                            Vector2{540,540},Vector2{900,1200}}) {
        const auto transform = ViewportTransform::Gameplay(
            static_cast<int>(size.x),static_cast<int>(size.y));
        const auto bounds = transform.ToVirtualBounds({0,0,size.x,size.y});
        const Rectangle field{210,0,540,540};
        const auto l = LayoutGameplayHud(bounds,field);
        const auto fits = [&](Rectangle r) {
            return r.x >= bounds.x-0.01f && r.y >= bounds.y-0.01f &&
                r.x+r.width <= bounds.x+bounds.width+0.01f &&
                r.y+r.height <= bounds.y+bounds.height+0.01f;
        };
        const bool wide = size.x/size.y >= 1.5f;
        ok &= Check(fits(l.combo) && fits(l.accuracy) && fits(l.notice) &&
                    l.combo.y > bounds.y+bounds.height*0.5f &&
                    l.accuracy.y < bounds.y+bounds.height*0.5f &&
                    (wide ? l.grades.width > 0 && fits(l.grades) &&
                        l.grades.x >= field.x+field.width &&
                        l.grades.y >= l.accuracy.y+l.accuracy.height
                          : l.grades.width == 0),
                    "HUD corners remain visible; grades never overlap the world");
    }
    // The skin preview also passes its actual clipping rectangle.
    const auto previewHud = LayoutGameplayHud({605,193,298,248},{641,220,191,200});
    ok &= Check(previewHud.grades.width > 0 && previewHud.grades.x >= 832 &&
                previewHud.grades.x+previewHud.grades.width <= 903,
                "skin preview grades remain outside its actual route clip");
    // Regression: a 100%-DPI fullscreen window must not use 1px/dp.
    ok &= Check(Near(NativeUiDensity(960,540,1),1) &&
                Near(NativeUiDensity(1536,960,1),1.6f) &&
                Near(NativeUiDensity(1920,1200,1),2) &&
                Near(NativeUiDensity(1920,1080,0),2) &&
                Near(NativeUiDensity(2560,1080,1),2) &&
                Near(NativeUiDensity(3840,2160,1),3) &&
                Near(NativeUiDensity(800,450,2),1.125f) &&
                Near(NativeUiDensity(900,1200,2),900.0f/640.0f) &&
                Near(NativeUiDensity(1280,720,1.5f),1.5f) &&
                Near(NativeUiDensity(640,400,3),1),
                "shared UI scale grows on large 100%-DPI windows and respects usable area");
    const auto landscape = NativeUiDensity(1920,1080,1);
    const auto ultrawide = NativeUiDensity(2560,1080,1);
    ok &= Check(Near(landscape,ultrawide) &&
                2560/ultrawide > 1920/landscape &&
                3840/NativeUiDensity(3840,2160,1) > 1920/landscape,
                "larger or wider displays expose actual layout space, not letterboxing");
    const auto native = ViewportTransform::NativeUi(1.5f);
    const auto measured = native.ToVirtualBounds({300,150,900,450});
    const auto cursor = native.ToVirtual({750,375});
    const auto clip = native.Scissor(measured);
    ok &= Check(Near(native.offsetX,0) && Near(native.offsetY,0) &&
                Near(measured.x,200) && Near(measured.y,100) &&
                Near(measured.width,600) && Near(measured.height,300) &&
                Near(cursor.x,500) && Near(cursor.y,250) &&
                clip.x==300 && clip.y==150 && clip.width==900 && clip.height==450,
                "native measured bounds, pointer and render scissor use one origin and scale");
    const auto& theme = ApprovedUiTheme();
    ok &= Check(theme.background.r == 28 && theme.background.g == 33 &&
                theme.softBlue.r == 162 && theme.softBlue.g == 216 &&
                theme.rose.r == 181 && theme.rose.g == 164 &&
                theme.rose.b > theme.rose.r &&
                theme.softBlue.b > theme.softBlue.r &&
                theme.buttonRadiusPx == 14.0f,
                "nightbloom palette and control geometry");
    ok &= Check(UiOpacity(theme.rose, 0.0f).a == 0 &&
                UiOpacity(theme.rose, 1.0f).a == 255 &&
                UiMix(theme.background, theme.foreground, 0.0f).r ==
                    theme.background.r &&
                UiMix(theme.background, theme.foreground, 1.0f).r ==
                    theme.foreground.r,
                "color transforms clamp and match approved theme");
    ok &= Check(Near(UiRoundness({0, 0, 160, 50}, theme.buttonRadiusPx),
                     2.0f * theme.buttonRadiusPx / 50.0f) &&
                UiRoundness({0, 0, 160, 0}, theme.buttonRadiusPx) == 0.0f,
                "pixel radii are independent of screen layout");

    const auto resume=ApprovedButtonStyle(UiButtonVariant::Blue);
    const auto retry=ApprovedButtonStyle(UiButtonVariant::Neutral);
    const auto leave=ApprovedButtonStyle(UiButtonVariant::Quiet);
    ok &= Check(resume.fill.b==theme.softBlue.b && resume.text.r==theme.onAccent.r &&
                retry.fill.r==theme.surface.r && leave.stroke.a>0 &&
                leave.text.r==theme.foreground.r,
                "live pause overlay retains distinct button contrast");

    // Measurement is injected so Unicode clipping is verified headlessly.
    const auto monospaceWidth = [](const std::string& value) {
        return static_cast<float>(locus::core::utf8::Count(value) * 10);
    };
    ok &= Check(UiFitText(u8"абвгд", 40.0f, monospaceWidth) == u8"а..." &&
                UiFitText(u8"абвгд", 40.0f, monospaceWidth,
                          UiTextOverflow::EllipsisAtStart) == u8"...д" &&
                UiFitText("short", 60.0f, monospaceWidth) == "short" &&
                UiFitText("abcdef", 20.0f, monospaceWidth).empty(),
                "menu text fits actual glyph width and preserves UTF-8");
    if (ok) std::cout << "UI_FOUNDATION_PASS viewport pause theme text\n";
    return ok ? 0 : 1;
}
