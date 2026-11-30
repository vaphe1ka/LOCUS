#include "app/editor_confirmation.h"
#include "app/app_frame_renderer.h"
#include "app/spectator_timeline.h"
#include "core/utf8.h"
#include "app/app_quit_dialog_layout.h"
#include "app/editor_save_modal_layout.h"
#include "app/play_modal_layout.h"
#include "app/ui_button.h"
#include "app/screen_action_buttons.h"
#include "app/viewport.h"
#ifdef LOCUS_WITH_RMLUI
#include "app/native_menu_ui.h"
#endif

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <iostream>
#include <vector>

namespace locus::app {
namespace {
constexpr int kWindowWidth = 960;
constexpr int kWindowHeight = 540;
constexpr Color kBackground = {21, 23, 33, 255};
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

// Shared virtual hitboxes for the global quit modal. Keeping them outside
// the screen controller means pressing X from any screen is handled alike.
// Geometry shared with the input side via app_quit_dialog_layout.h.

static void DrawQuitConfirmation(Font font, const AppState& state,
                          const locus::core::ChartEditor& editor,
                          const locus::app::EditorUiState& editorUi,
                          const locus::app::SkinUi& skinUi,
                          bool anyEditorDirty) {
    if (!state.quitConfirmation) return;
    // The outer application does not terminate until a second explicit
    // action. Reassure users about unsaved edits before they choose.
    DrawRectangle(0, 0, kWindowWidth, kWindowHeight, Color{7, 11, 19, 220});
    const bool canSave = anyEditorDirty;
    const bool dirtySkin = state.screen == Screen::Skin &&
        (skinUi.dirty || skinUi.editingName ||
         skinUi.editingNumberRow >= 0 || skinUi.editingHex);
    const Rectangle card{177.0f, 146.0f, 606.0f,
                         canSave ? 302.0f : 264.0f};
    DrawRectangleRounded(card, 0.085f, 10, Color{34, 42, 59, 255});
    DrawRectangleRoundedLinesEx(card, 0.085f, 10, 2.0f,
                                Color{214, 183, 127, 255});
    DrawTextLabel(font, "EXIT LOCUS?", {309.0f, 177.0f}, 36.0f,
                  Color{246, 233, 211, 255});
    DrawTextLabel(font, "This will close the game.", {307.0f, 236.0f},
                  21.0f, Color{216, 227, 234, 255});
    if (anyEditorDirty || (state.screen == Screen::Editor &&
        (editor.Dirty() || editorUi.EditingText()))) {
        DrawTextLabel(font, dirtySkin
                          ? "UNSAVED CHART AND SKIN CHANGES WILL BE LOST"
                          : "UNSAVED CHART CHANGES WILL BE LOST",
                      {dirtySkin ? 224.0f : 266.0f, 272.0f}, 17.0f,
                      Color{251, 188, 164, 255});
    } else if (dirtySkin)
        DrawTextLabel(font, "UNSAVED SKIN CHANGES WILL BE LOST",
                      {273.0f, 272.0f}, 17.0f,
                      Color{251, 188, 164, 255});
    DrawUiButton(font, kQuitConfirmButton, "Y / QUIT",
                 MenuButtonStyle({241, 158, 156, 255}));
    DrawUiButton(font, kQuitCancelButton, "N / STAY",
                 MenuButtonStyle({130, 226, 215, 255}));
    if (canSave && !dirtySkin)
        DrawUiButton(font, kEditorQuitSaveButton, "S / SAVE CHARTS + QUIT",
                     MenuButtonStyle({130, 226, 215, 255}));
    else if (canSave && dirtySkin)
        DrawTextLabel(font, "CANCEL QUIT AND SAVE THE SKIN FIRST",
                      {304.0f, 396.0f}, 15.0f,
                      Color{252, 195, 165, 255});
    else
        DrawTextLabel(font, "ESC ALSO CANCELS", {394.0f, 394.0f}, 13.0f,
                      Color{170, 189, 205, 255});
}

static void DrawHomeScreen(Font font, const std::string& message,
                           const HomeMenuUi& homeUi,
                           const HomeBrandAssets& homeBrand, double now) {
    DrawMainMenu(font, message, homeUi, homeBrand, now);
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
                 const locus::core::Chart& demo,
                 const GameplayView& gameplay,
                 PathRibbonWorkspace& ribbon,
                 const locus::app::LocalMusic& localSong,
                 const locus::core::ChartEditor& editor,
                 const locus::app::EditorUiState& editorUi,
                 const EditorRenderClock& editorClock,
                 const std::string& editorStatus, EditorPending editorPending,
                 const locus::app::EditorSetView& editorSetView,
                 const locus::app::EditorComparisonFrame& comparisons,
                 const locus::app::EditorSetRequest* editorSetPending,
                 const std::filesystem::path& editorClosePending,
                 bool anyEditorDirty,
                 const std::string& musicError, double now,
                  const locus::app::SongLibrary& library,
                  const HomeMenuUi& homeUi,
                  const HomeBrandAssets& homeBrand,
                  const locus::app::SongSelectUi& libraryUi,
                  const locus::app::GameSettings& settings,
                  const locus::app::SettingsUi& settingsUi,
                  const locus::app::Skin& draftSkin,
                  const locus::app::SkinUi& skinUi,
                  const std::string& menuStatus,
                  float screenFadeOpacity,
                  const ImageAssetTexture* background,
                  const RunResult* displayedResult,
                  bool historicalResult,
                  NativeMenuUi* nativeMenu) {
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

    // Menus/editor retain their original 960x540 16:9 virtual viewport.
    // Gameplay instead scales its 540x540 playfield to the actual window
    // height, even when the window is not 16:9 (landscape assumption).
    // For portrait windows, width limits the square so no side disappears.
    const auto transform = state.screen == Screen::Play
        ? locus::app::ViewportTransform::Gameplay(GetScreenWidth(), GetScreenHeight())
        : locus::app::ViewportTransform::Menu(GetScreenWidth(), GetScreenHeight());
    const Camera2D camera = transform.Camera();
    BeginMode2D(camera);
    const bool nativeConfirmation =
#ifdef LOCUS_WITH_RMLUI
        nativeMenu && nativeMenu->ShowingConfirmation();
#else
        false;
#endif

    if (state.screen == Screen::Home) {
#ifdef LOCUS_WITH_RMLUI
        if (!nativeMenu || !nativeMenu->HomeAvailable() ||
            !nativeMenu->ShowingHome() || (state.quitConfirmation && !nativeConfirmation))
#endif
            DrawHomeScreen(font, menuStatus, homeUi, homeBrand, now);
    } else if (state.screen == Screen::Online) {
        // Online is available only through the native document. During
        // the transition or a missing document, render a neutral surface.
#ifdef LOCUS_WITH_RMLUI
        if(!nativeMenu||!nativeMenu->ShowingOnline()||(state.quitConfirmation&&!nativeConfirmation))
#endif
            DrawTextEx(font,"ONLINE MAPS",{24,24},20,0.5f,Color{200,205,225,255});
    } else if (state.screen == Screen::Profile) {
#ifdef LOCUS_WITH_RMLUI
        if (!nativeMenu || !nativeMenu->ProfileAvailable() ||
            !nativeMenu->ShowingProfile() || (state.quitConfirmation && !nativeConfirmation))
#endif
            DrawPlayerProfile(font,homeUi.profile);
    } else if (state.screen == Screen::SongSelect) {
#ifdef LOCUS_WITH_RMLUI
        if (!nativeMenu || !nativeMenu->Available() ||
            !nativeMenu->ShowingPlay())
#endif
            locus::app::DrawSongSelectMenu(font, library, libraryUi);
    } else if (state.screen == Screen::Skin) {
#ifdef LOCUS_WITH_RMLUI
        if (!nativeMenu || !nativeMenu->SkinAvailable() ||
            !nativeMenu->ShowingSkin() || (state.quitConfirmation && !nativeConfirmation))
#endif
            locus::app::DrawSkinMenu(font, draftSkin, skinUi);
    } else if (state.screen == Screen::Settings) {
#ifdef LOCUS_WITH_RMLUI
        if (!nativeMenu || !nativeMenu->SettingsAvailable() ||
            !nativeMenu->ShowingSettings() || (state.quitConfirmation && !nativeConfirmation))
#endif
            locus::app::DrawSettingsMenu(font, settings, settingsUi);
    } else if (state.screen == Screen::Listen) {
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
    } else if (state.screen == Screen::Results) {
#ifdef LOCUS_WITH_RMLUI
        if (!nativeMenu || !nativeMenu->ResultsAvailable() ||
            !nativeMenu->ShowingResults() || (state.quitConfirmation && !nativeConfirmation))
#endif
            DrawResultsScreen(font, gameplay, displayedResult, historicalResult);
        if (!historicalResult && gameplay.outro.resultBlackOpacity > 0.0f)
            DrawRectangle(0, 0, kWindowWidth, kWindowHeight,
                          Color{5, 6, 11, static_cast<unsigned char>(
                              std::lround(gameplay.outro.resultBlackOpacity * 255.0f))});
    } else if (state.screen == Screen::Editor) {
        // Display-only: time was sampled once BEFORE the frame, together
        // with the comparison pane snapshots. Rendering cannot resample
        // the decoder between the ruler and the route.
        const bool hasNativeEditorShell =
#ifdef LOCUS_WITH_RMLUI
            nativeMenu && nativeMenu->EditorAvailable() && editorUi.layout.native;
#else
            false;
#endif
        // Custom editor canvases use exactly the native UI's dp-to-window
        // transform. Legacy modal controls below retain their own transform
        // until the modal migration; gameplay is unaffected.
        if (hasNativeEditorShell) {
            EndMode2D();
            BeginMode2D(editorUi.layout.coordinates.Camera());
        }
        locus::app::RenderChartEditor(font, editor, editorUi,
                                     localSong.DisplayName(), localSong.Ready(),
                                     editorClock.playing, editorClock.paused,
                                     editorClock.tick, editorClock.practiceRate,
                                     gameplay.bindings, gameplay.skin,
                                     editorSetView, &comparisons,
                                     editorClock.songSeconds,
                                     hasNativeEditorShell,&ribbon);
        if (editorUi.tab == EditorTab::Set) {
            const auto status = hasNativeEditorShell
                ? editorUi.layout.status : Rectangle{52,472,880,14};
            const auto capacity = static_cast<std::size_t>(std::max(1.0f, status.width / 6.0f));
            if (HasLayoutArea(status)) DrawTextLabel(font, core::utf8::Truncate(
                editorUi.feedback.empty() ? editorStatus : editorUi.feedback, capacity).c_str(),
                {status.x,status.y}, 10, editorUi.feedbackError ? Color{250,165,152,255}
                                                    : Color{162,216,238,255});
        }
        if (hasNativeEditorShell) {
            EndMode2D();
            BeginMode2D(camera);
        }
        // Only the non-native fallback draws editor confirmations here.
        // RmlConfirmation owns layout and hit-testing in the native editor.
        if (!nativeConfirmation && editorSetPending && editorPending == EditorPending::None) {
            DrawRectangleRec(transform.ToVirtualBounds(
                {0,0,static_cast<float>(GetScreenWidth()),static_cast<float>(GetScreenHeight())}),
                Color{10, 13, 21, 225});
            const bool wholeSet =
                editorSetPending->action == locus::app::EditorSetAction::DeleteSongSet;
            const bool deleteDifficulty =
                editorSetPending->action == locus::app::EditorSetAction::DeleteDifficulty;
            const bool gridChoice=editorSetPending->action==locus::app::EditorSetAction::ImportTaiko;
            const auto prompt=EditorConfirmationView(editorSetPending,EditorPending::None,false,{});
            if (editorSetPending->importRunning) {
                DrawTextLabel(font,prompt.heading.c_str(),{295,185},30,Color{217,229,235,255});
                DrawTextLabel(font,prompt.notice.c_str(),{270,255},20,Color{217,229,235,255});
                DrawUiButton(font,kEditorModalCancelButton,"Cancel import",MenuButtonStyle({155,178,216,255}));
            } else if (gridChoice) {
                const auto& options=editorSetPending->taiko;
                const auto& tuning=editorSetPending->tuning;
                const Color text{217,229,235,255};
                const auto style=MenuButtonStyle({130,226,215,255});
                DrawTextLabel(font,prompt.heading.c_str(),{230,36},28,text);
                DrawTextLabel(font,prompt.message.c_str(),{160,77},16,text);
                auto setting=[&](const char* label,Rectangle rect,const std::string& value) {
                    DrawTextLabel(font,label,{230,rect.y+5},18,text);
                    DrawUiButton(font,rect,value.c_str(),style);
                };
                setting("Conversion style",kTaikoStyleButton,prompt.styleLabel);
                setting("Grouping pulse",kTaikoGridButton,prompt.gridLabel);
                if (options.style!=core::TaikoStyle::Classic) {
                    setting("Repeated motifs",kTaikoRepeatButton,prompt.repeatLabel);
                    DrawUiButton(font,kTaikoExpandButton,tuning.expanded?"Hide weights":"Adjust weights",style);
                }
                DrawUiButton(font,kTaikoResetButton,"Reset to defaults",style);
                if (prompt.expanded) {
                    const auto& control=kTaikoControls[tuning.selected];
                    DrawTextLabel(font,control.group,{300,272},16,text);
                    DrawTextLabel(font,control.label,{300,307},18,text);
                    DrawUiButton(font,kTaikoPreviousButton,"<",style);
                    DrawUiButton(font,kTaikoNextButton,">",style);
                    DrawUiButton(font,kTaikoDecreaseButton,"-0.05",style);
                    DrawUiButton(font,kTaikoIncreaseButton,"+0.05",style);
                    const auto value=FormatTaikoValue(options.weights.Value(control.key));
                    DrawTextLabel(font,value.c_str(),{452,350},19,text);
                }
                DrawUiButton(font,kTaikoImportButton,"Import",style);
                DrawUiButton(font,kTaikoCancelButton,"Cancel",MenuButtonStyle({155,178,216,255}));
            } else {
                const char* heading = wholeSet ? "DELETE ENTIRE SONG SET?"
                                    : deleteDifficulty ? "DELETE THIS DIFFICULTY?"
                                    : "UNSAVED CHART CHANGES";
                DrawTextLabel(font, heading, {170.0f, 175.0f}, 29.0f,
                              Color{244, 206, 143, 255});
                DrawTextLabel(font, wholeSet
                              ? "SONG, AUDIO AND ALL CHARTS GO TO TRASH"
                              : deleteDifficulty
                              ? "SELECTED CHART GOES TO RECOVERABLE TRASH"
                              : "THE CURRENT UNSAVED DRAFT WILL BE DISCARDED",
                              {160.0f, 240.0f}, 18.0f,
                              Color{217, 229, 235, 255});
                if (editorSetPending->discardsDraft)
                    DrawTextLabel(font, "WARNING: UNSAVED EDITS WILL BE LOST",
                                  {195.0f, 281.0f}, 18.0f,
                                  Color{239, 161, 146, 255});
                if (editorSetPending->discardsDraft) {
                    DrawUiButton(font, kEditorSaveDraftButton, "S / SAVE FIRST",MenuButtonStyle({130,226,215,255}));
                    DrawUiButton(font, kEditorDiscardDraftButton, "Y / DISCARD",MenuButtonStyle({235,156,156,255}));
                    DrawUiButton(font, kEditorCancelDraftButton, "N / CANCEL",
                                 MenuButtonStyle({155, 178, 216, 255}));
                } else {
                    DrawUiButton(font, kEditorModalConfirmButton, "Y / CONFIRM",
                                 MenuButtonStyle({241, 158, 156, 255}));
                    DrawUiButton(font, kEditorModalCancelButton, "N / CANCEL",
                                 MenuButtonStyle({130, 226, 215, 255}));
                }
            }
        }
        if (!nativeConfirmation && (editorPending != EditorPending::None ||
            !editorClosePending.empty())) {
            const bool closingPane = !editorClosePending.empty();
            DrawRectangleRec(transform.ToVirtualBounds(
                {0,0,static_cast<float>(GetScreenWidth()),static_cast<float>(GetScreenHeight())}),
                Color{10, 13, 21, 218});
            DrawTextLabel(font, "UNSAVED CHART CHANGES", {193.0f, 187.0f},
                          32.0f, Color{245, 216, 165, 255});
            DrawTextLabel(font, closingPane
                          ? "SAVE BEFORE CLOSING THIS CHART?"
                          : "SAVE CHANGED CHARTS BEFORE LEAVING?",
                          {235, 269}, 18, Color{235, 192, 164, 255});
            DrawUiButton(font, kEditorSaveDraftButton, "S / SAVE",
                         MenuButtonStyle({130, 226, 215, 255}));
            DrawUiButton(font, kEditorDiscardDraftButton, "Y / DISCARD",
                         MenuButtonStyle({235, 156, 156, 255}));
            DrawUiButton(font, kEditorCancelDraftButton, "N / CANCEL",
                         MenuButtonStyle({155, 178, 216, 255}));
            DrawTextLabel(font, "FAILED SAVES KEEP ALL UNSAVED DRAFTS OPEN",
                          {249, 399}, 14, Color{192, 203, 223, 255});
            if (editorStatus.find("SAVE FAILED") != std::string::npos ||
                editorStatus.find("FOCUS RESTORE FAILED") != std::string::npos) {
                const std::string notice = core::utf8::Truncate(editorStatus, 95);
                DrawTextLabel(font, notice.c_str(), {145, 431}, 12,
                              Color{250, 165, 152, 255});
            }
        }
    } else {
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
    if (!nativeConfirmation && state.levelExitConfirmation) {
        DrawRectangle(0, 0, kWindowWidth, kWindowHeight,
                      Color{9, 12, 23, 235});
        DrawRectangleRounded({197, 158, 566, 244}, 0.09f, 8,
                             Color{33, 40, 56, 255});
        DrawTextLabel(font, "LEAVE THIS LEVEL?", {276, 184}, 34,
                      Color{249, 217, 163, 255});
        DrawTextLabel(font, "UNFINISHED RUN PROGRESS WILL BE LOST",
                      {250, 254}, 20, Color{248, 180, 174, 255});
        DrawUiButton(font, kLeaveLevelConfirmButton, "Y / LEAVE",
                     MenuButtonStyle({242, 148, 153, 255}));
        DrawUiButton(font, kLeaveLevelCancelButton, "N / STAY",
                     MenuButtonStyle({130, 226, 215, 255}));
        DrawTextLabel(font, "ESC ALSO CANCELS", {383, 386}, 14,
                      Color{192, 207, 229, 255});
    }
    if (!nativeConfirmation) DrawQuitConfirmation(font, state, editor, editorUi, skinUi,
                         anyEditorDirty);
    if (!nativeConfirmation && state.quitConfirmation && anyEditorDirty &&
        editorStatus.find("SAVE FAILED") != std::string::npos) {
        const std::string notice = core::utf8::Truncate(editorStatus, 80);
        DrawTextLabel(font, notice.c_str(), {198, 437}, 11,
                      Color{250, 165, 152, 255});
    }
    EndMode2D();
#ifdef LOCUS_WITH_RMLUI
    // The isolated global context is rendered after the menu and its custom
    // canvases; legacy prompts still suppress native content when necessary.
    if (nativeMenu && (nativeConfirmation || (!state.quitConfirmation &&
        !state.levelExitConfirmation)) &&
        ((state.screen == Screen::SongSelect && nativeMenu->Available() &&
          nativeMenu->ShowingPlay()) ||
         (state.screen == Screen::Home && nativeMenu->HomeAvailable() &&
          nativeMenu->ShowingHome()) ||
         (state.screen == Screen::Online && nativeMenu->OnlineAvailable() && nativeMenu->ShowingOnline()) ||
         (state.screen == Screen::Profile && nativeMenu->ProfileAvailable() &&
          nativeMenu->ShowingProfile()) ||
         (state.screen == Screen::Skin && nativeMenu->SkinAvailable() &&
          nativeMenu->ShowingSkin()) ||
         (state.screen == Screen::Results && nativeMenu->ResultsAvailable() &&
          nativeMenu->ShowingResults()) ||
         (state.screen == Screen::Settings && nativeMenu->SettingsAvailable() &&
          nativeMenu->ShowingSettings()) ||
         (state.screen == Screen::Editor && nativeMenu->EditorAvailable() &&
          nativeMenu->ShowingEditor() && (nativeConfirmation ||
              (!editorSetPending && editorPending == EditorPending::None &&
               editorClosePending.empty())))))
    {
        nativeMenu->Render();
        if (state.screen == Screen::Skin) {
            DrawNativeSkinPreview(font, draftSkin, nativeMenu->SkinPreviewBounds());
            if (skinUi.page == 2)
                DrawNativeSkinColorWheel(draftSkin, skinUi,
                    nativeMenu->SkinColorWheelBounds(),
                    nativeMenu->SkinColorWheelClipBounds());
        }
        if (state.screen == Screen::Home)
            homeBrand.DrawAt(font, nativeMenu->HomeWordmarkBounds());
    }
    if (nativeConfirmation) nativeMenu->RenderConfirmation();
#endif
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
