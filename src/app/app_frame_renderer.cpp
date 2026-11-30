#include "app/app_frame_renderer.h"
#include "app/spectator_timeline.h"
#include "core/utf8.h"
#include "app/play_modal_layout.h"
#include "app/ui_button.h"
#include "app/screen_action_buttons.h"
#include "app/viewport.h"
#include "app/native_menu_ui.h"

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <iostream>
#include <vector>

namespace locus::app {
namespace {
constexpr int kWindowWidth = 960;
constexpr int kWindowHeight = 540;
}

// The installed Windows UI font is read from the OS, not bundled or redistributed.
// A missing/unreadable TTF gracefully falls back to raylib's built-in font.
UiFont LoadUiFont() {
#ifdef _WIN32
    const char* windowsDirectory = std::getenv("WINDIR");
    const std::string fontsDirectory = (windowsDirectory && windowsDirectory[0] != '\0')
                                           ? std::string(windowsDirectory) + "\\Fonts\\"
                                           : "C:\\Windows\\Fonts\\";
    // Include Latin and Cyrillic glyphs for Unicode local track titles.
    // Windows provides these font faces; no third-party fonts are bundled.
    std::vector<int> glyphs;
    glyphs.reserve(95 + 304);
    for (int codepoint = 32; codepoint <= 126; ++codepoint) {
        glyphs.push_back(codepoint);
    }
    for (int codepoint = 0x0400; codepoint <= 0x052F; ++codepoint) {
        glyphs.push_back(codepoint);
    }
    const char* fontFiles[] = {"segoeui.ttf", "arial.ttf"};
    for (const char* filename : fontFiles) {
        const std::string path = fontsDirectory + filename;
        if (!FileExists(path.c_str())) {
            continue;
        }
        Font candidate = LoadFontEx(path.c_str(), 64, glyphs.data(),
                                    static_cast<int>(glyphs.size()));
        // LoadFontEx may return the default font if rasterization fails.
        if (IsFontValid(candidate) &&
            candidate.texture.id != GetFontDefault().texture.id) {
            SetTextureFilter(candidate.texture, TEXTURE_FILTER_BILINEAR);
            std::cout << "UI_FONT_SYSTEM=" << filename << '\n';
            return UiFont{candidate, true};
        }
    }
#endif
    std::cout << "UI_FONT_FALLBACK=raylib-default\n";
    return UiFont{GetFontDefault(), false};
}

static void DrawTextLabel(Font font, const char* message, Vector2 position,
                   float size, Color color) {
    DrawTextEx(font, message, position, size, 1.0f, color);
}

static void DrawLocalMusicScreen(Font font, const locus::app::LocalMusic& song,
                          double now, const std::string& musicError) {
    DrawTextLabel(font, song.DisplayName().c_str(), Vector2{89.0f, 187.0f},
                  25.0f, Color{231, 232, 246, 255});

    const double duration = song.DurationSeconds();
    const double elapsed = std::clamp(song.SongSeconds(now), 0.0, duration);
    DrawRectangle(89, 255, 782, 9, Color{55, 66, 84, 255});
    if (duration > 0.0) {
        DrawRectangle(89, 255,
                      static_cast<int>(782.0 * (elapsed / duration)), 9,
                      Color{121, 223, 213, 255});
    }
    const int currentSeconds = static_cast<int>(elapsed);
    const int totalSeconds = static_cast<int>(duration);
    DrawTextLabel(font,
                  TextFormat("%02d:%02d / %02d:%02d",
                             currentSeconds / 60, currentSeconds % 60,
                             totalSeconds / 60, totalSeconds % 60),
                  Vector2{89.0f, 284.0f}, 22.0f,
                  Color{210, 223, 234, 255});

    const char* status = song.Finished() ? "TRACK COMPLETE"
                         : song.Paused() ? "PAUSED"
                         : song.Playing() ? "PLAYING" : "READY";
    DrawTextLabel(font, status, Vector2{89.0f, 332.0f}, 23.0f,
                  Color{147, 226, 222, 255});
    DrawUiButton(font, kListenPauseButton,
                 song.Paused() ? "RESUME" : "PAUSE",
                 MenuButtonStyle({130, 226, 215, 255}));
    DrawUiButton(font, kListenReplayButton, "REPLAY",
                 MenuButtonStyle({183, 166, 243, 255}));
    DrawUiButton(font, kListenChooseButton, "CHOOSE MUSIC",
                 MenuButtonStyle({237, 219, 163, 255}));
    DrawTextLabel(font,
                  musicError.empty()
                      ? "NO TURN CHART YET - SONG PREVIEW ONLY"
                      : musicError.c_str(),
                  Vector2{89.0f, 485.0f}, 17.0f,
                  musicError.empty() ? Color{173, 183, 207, 255}
                                     : Color{241, 150, 150, 255});
}

void RenderFrame(const AppState& state, bool debugScreens, Font font,
                 const GameplayView& gameplay, PathRibbonWorkspace& ribbon,
                 const LocalMusic& localSong, const core::ChartEditor& editor,
                 const EditorUiState& editorUi, const EditorRenderClock& editorClock,
                 const std::string& editorStatus, const EditorSetView& editorSetView,
                 const EditorComparisonFrame& comparisons,
                 const std::string& musicError, double now,
                 const HomeBrandAssets& homeBrand, const GameSettings& settings,
                 const Skin& draftSkin, const SkinUi& skinUi,
                 float screenFadeOpacity, const ImageAssetTexture* background,
                 bool historicalResult, NativeMenuUi& nativeMenu) {
    BeginDrawing();
    ClearBackground(state.screen == Screen::Play
                        ? gameplay.skin.background
                        : ApprovedUiTheme().background);
    // Static Nightbloom atmosphere belongs to menus, never gameplay.
    if (state.screen == Screen::Home) {
        const float w = static_cast<float>(GetScreenWidth());
        const float h = static_cast<float>(GetScreenHeight());
        DrawRectangleGradientEx({0, 0, w, h},
            {36, 33, 60, 255}, {28, 33, 53, 255},
            {25, 34, 52, 255}, {27, 31, 49, 255});
        DrawCircleGradient({w * 0.45f, h * 0.28f}, h * 0.58f,
            {120, 101, 203, 32}, {120, 101, 203, 0});
        DrawCircleGradient({w * 0.82f, h * 0.87f}, h * 0.55f,
            {116, 187, 218, 20}, {116, 187, 218, 0});
    }
    // Draw in physical pixels before the virtual UI camera: cover fills any
    // aspect ratio without distortion and crops the excess at the edges.
    if (background && background->Ready() &&
        (state.screen == Screen::Play || state.screen == Screen::Results ||
         state.screen == Screen::SongSelect || state.screen == Screen::Editor)) {
        const unsigned char veil = state.screen == Screen::Play ? static_cast<unsigned char>(std::lround(settings.backgroundDim*255.0/100.0))
            : state.screen == Screen::SongSelect ? 132
            : state.screen == Screen::Editor ? 202 : 190;
        background->DrawCover(GetScreenWidth(), GetScreenHeight(), veil);
    }

    // Only custom canvases use a raylib camera. Native menus use the
    // full RmlUi context. Gameplay scales its square to the window height.
    const auto transform = state.screen == Screen::Play
        ? locus::app::ViewportTransform::Gameplay(GetScreenWidth(), GetScreenHeight())
        : locus::app::ViewportTransform::Menu(GetScreenWidth(), GetScreenHeight());
    const Camera2D camera = transform.Camera();
    BeginMode2D(camera);
    const bool nativePage = nativeMenu.ShowingScreen(state.screen);

    if (state.screen == Screen::Listen) {
        DrawLocalMusicScreen(font, localSong, now, musicError);
    } else if (state.screen == Screen::Play) {
        DrawPlayGrid(font,gameplay,now,&ribbon);
        if (gameplay.paused && !state.quitConfirmation &&
            !state.levelExitConfirmation) {
            const auto& theme = ApprovedUiTheme();
            const Rectangle visible = transform.ToVirtualBounds(
                {0.0f,0.0f,static_cast<float>(GetScreenWidth()),
                           static_cast<float>(GetScreenHeight())});
            // Only while paused: a light neutral backdrop and a compact
            // opaque dialog keep route and menu visually distinct.
            DrawRectangleRec(visible, Color{10,12,20,112});
            const Rectangle panel = kPlayPausePanel;
            DrawRectangleRounded(panel,UiRoundness(panel,theme.panelRadiusPx),
                                 12,theme.background);
            DrawRectangleRoundedLinesEx(panel,
                UiRoundness(panel,theme.panelRadiusPx),12,1.0f,theme.divider);
            const auto centered = [&](const char* text, float y, float size,
                                      Color tint) {
                const Vector2 measured = MeasureTextEx(font,text,size,0.7f);
                DrawTextEx(font,text,{panel.x+(panel.width-measured.x)*0.5f,y},
                           size,0.7f,tint);
            };
            centered("Paused",panel.y+19.0f,29.0f,theme.foreground);
            const Vector2 pointer = transform.ToVirtual(GetMousePosition());
            const auto button = [&](Rectangle bounds, const char* caption,
                                    UiButtonVariant variant) {
                // Hover styling only; hitboxes do not move.
                const bool hover = CheckCollisionPointRec(pointer,bounds);
                UiMotionFrame appearance{};
                appearance.hover = hover ? 1.0f : 0.0f;
                DrawUiThemedButton(font,bounds,caption,variant,{},appearance,
                                   theme,19.0f);
            };
            button(kPlayResumeButton,"Resume",UiButtonVariant::Blue);
            button(kPlayRetryButton,"Retry",UiButtonVariant::Neutral);
            button(kPlayLeaveButton,"Leave",UiButtonVariant::Quiet);
            const std::string hint = KeyboardKeyName(
                gameplay.bindings.Key(GameAction::Pause)) + " to resume";
            centered(hint.c_str(),panel.y+244.0f,12.0f,theme.secondaryText);
        }
        if (gameplay.outro.blackOpacity > 0.0f)
            DrawRectangleRec(transform.ToVirtualBounds(
                {0.0f,0.0f,static_cast<float>(GetScreenWidth()),
                           static_cast<float>(GetScreenHeight())}),
                Color{5, 6, 11, static_cast<unsigned char>(
                    std::lround(gameplay.outro.blackOpacity * 255.0f))});
        if (gameplay.spectator && gameplay.spectatorDuration>0.0 && !state.quitConfirmation && !state.levelExitConfirmation) {
            const auto panel=SpectatorTimelineBounds();
            const auto track=SpectatorTimelineTrack();
            const auto fraction=static_cast<float>(std::clamp(gameplay.spectatorSeconds/gameplay.spectatorDuration,0.0,1.0));
            const auto& theme=ApprovedUiTheme();
            DrawRectangleRounded(panel,0.25f,8,Color{24,28,43,235});
            DrawRectangleRec(track,theme.divider);
            DrawRectangleRec({track.x,track.y,track.width*fraction,track.height},theme.softBlue);
            DrawCircleV({track.x+track.width*fraction,track.y+track.height*0.5f},5.0f,theme.softBlue);
            const int current=static_cast<int>(std::max(0.0,gameplay.spectatorSeconds));
            const int total=static_cast<int>(gameplay.spectatorDuration);
            DrawTextEx(font,TextFormat("%02d:%02d / %02d:%02d",current/60,current%60,total/60,total%60),{252,498},11,0.5f,theme.foreground);
            const char* hint="LEFT / RIGHT  5s";
            const auto width=MeasureTextEx(font,hint,11,0.5f).x;
            DrawTextEx(font,hint,{708-width,498},11,0.5f,theme.secondaryText);
        }
    } else if (state.screen == Screen::Editor && nativePage && editorUi.layout.native) {
        // All editor canvas geometry is measured by the native document.
        EndMode2D();
        BeginMode2D(editorUi.layout.coordinates.Camera());
        locus::app::RenderChartEditor(font, editor, editorUi,
                                     localSong.DisplayName(), localSong.Ready(),
                                     editorClock.playing, editorClock.paused,
                                     editorClock.tick, editorClock.practiceRate,
                                     gameplay.bindings, gameplay.skin,
                                     editorSetView, &comparisons,
                                     editorClock.songSeconds,
                                     true,&ribbon);
        if (editorUi.tab == EditorTab::Set) {
            const auto status = editorUi.layout.status;
            const auto capacity = static_cast<std::size_t>(std::max(1.0f, status.width / 6.0f));
            if (HasLayoutArea(status)) DrawTextLabel(font, core::utf8::Truncate(
                editorUi.feedback.empty() ? editorStatus : editorUi.feedback, capacity).c_str(),
                {status.x,status.y}, 10, editorUi.feedbackError ? Color{250,165,152,255}
                                                    : Color{162,216,238,255});
        }
        EndMode2D();
        BeginMode2D(camera);
    } else if (!UsesNativeScreen(state.screen)) {
        const char* screen = ScreenName(state.screen);
        constexpr float kScreenFontSize = 54.0f;
        const Vector2 textSize = MeasureTextEx(font, screen, kScreenFontSize, 1.0f);
        DrawTextLabel(font, screen,
                      Vector2{(static_cast<float>(kWindowWidth) - textSize.x) / 2.0f,
                              static_cast<float>(kWindowHeight) / 2.0f - 38.0f},
                      kScreenFontSize, Color{211, 239, 241, 255});
        DrawTextLabel(font, "Unexpected screen state - return Home or restart LOCUS",
                      Vector2{50.0f, static_cast<float>(kWindowHeight - 112)},
                      22.0f, Color{208, 211, 225, 255});
    }
    // F11 still works; the fullscreen hint no longer floats across menu
    // buttons or the editor. Debug overlays only belong to explicit diagnostics.
    if (debugScreens && state.screen != Screen::Editor &&
        state.screen != Screen::Settings && state.screen != Screen::Play) {
        DrawTextLabel(font, "DEBUG: F1 Home   F2 Play   F3 Editor   F4 Results",
                      Vector2{50.0f, static_cast<float>(kWindowHeight - 65)},
                      22.0f, Color{232, 213, 160, 255});
    }
    EndMode2D();
    // Never draw a stale document while navigation is committed. A newly
    // selected page is synchronized by its presenter on the next frame;
    // keep the transition surface black instead of resurrecting old menus.
    if (nativePage) {
        nativeMenu.Render();
        if (state.screen == Screen::Skin) {
            DrawNativeSkinPreview(font, draftSkin, nativeMenu.SkinPreviewBounds());
            if (skinUi.page == 2)
                DrawNativeSkinColorWheel(draftSkin, skinUi,
                    nativeMenu.SkinColorWheelBounds(),
                    nativeMenu.SkinColorWheelClipBounds());
        }
        if (state.screen == Screen::Home)
            homeBrand.DrawAt(font, nativeMenu.HomeWordmarkBounds());
    } else if (UsesNativeScreen(state.screen)) {
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Color{5, 6, 11, 255});
    }
    // The result reveal must cover the native document as well as artwork.
    if (state.screen == Screen::Results && !historicalResult &&
        gameplay.outro.resultBlackOpacity > 0.0f)
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(),
                      Color{5, 6, 11, static_cast<unsigned char>(
                          std::lround(gameplay.outro.resultBlackOpacity * 255.0f))});
    nativeMenu.RenderConfirmation();
    if (settings.showFps) {
        // Screen-pixel overlay, separate from the gameplay camera.
        const float x = state.screen == Screen::Play
            ? (GetScreenWidth()-100.0f)*0.5f : 8.0f;
        DrawRectangleRounded({x, 8.0f, 100.0f, 30.0f}, 0.18f, 4,
                             Color{17, 22, 33, 224});
        DrawText(TextFormat("FPS %d", GetFPS()), static_cast<int>(x+8), 14, 18,
                 Color{199, 244, 228, 255});
    }
    // Full-window alpha covers every screen including non-16:9 gutters.
    if (screenFadeOpacity > 0.0f) {
        const auto alpha = static_cast<unsigned char>(std::lround(
            std::clamp(screenFadeOpacity, 0.0f, 1.0f) * 255.0f));
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(),
                      Color{5, 6, 11, alpha});
    }
    EndDrawing();
}



} // namespace locus::app
