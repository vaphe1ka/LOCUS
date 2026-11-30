#pragma once

#include "app/screen_flow.h"
#include "app/gameplay_ui.h"
#include "app/path_mesh.h"
#include "app/image_asset_texture.h"
#include "app/chart_editor_ui.h"
#include "app/editor_set_controller.h"
#include "app/editor_comparison.h"
#include "app/local_music.h"
#include "app/home_brand_assets.h"
#include "app/game_settings.h"
#include "app/skin_menu.h"
#include "core/chart_editor.h"
#include "raylib.h"

#include <string>

namespace locus::app {

class NativeMenuUi;

// Application UI font, owned only when loaded from the user's OS.
struct UiFont {
    Font value{};
    bool owned = false;
};
UiFont LoadUiFont();

// One editor transport state used by all comparison panes, song-time
// readout and beat ruler. Prepared before entering the renderer.
struct EditorRenderClock {
    double songSeconds = 0.0;
    double tick = 0.0;
    double practiceRate = 1.0;
    bool playing = false;
    bool paused = false;
};

// Purely presentational frame: no app state, song library or editor mutation.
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
                 bool historicalResult, NativeMenuUi& nativeMenu);

} // namespace locus::app
