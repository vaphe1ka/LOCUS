#pragma once

#include <optional>

namespace locus::app {

constexpr int kSmokeFrames = 60;

enum class Screen {
    Home, Play, Editor, Results, Listen, SongSelect, Skin, Settings, Profile, Online
};

// HOME and song selection are one menu-media domain. Gameplay and
// Results can suspend that media; tools and settings have their own media.
inline constexpr bool UsesMenuMedia(Screen screen) noexcept {
    return screen==Screen::Home || screen==Screen::SongSelect;
}

// The only raylib-only screens are the gameplay canvas and Listen transport.
inline constexpr bool UsesNativeScreen(Screen screen) noexcept {
    switch (screen) {
        case Screen::Home: case Screen::SongSelect: case Screen::Settings:
        case Screen::Editor: case Screen::Results: case Screen::Skin:
        case Screen::Profile: case Screen::Online: return true;
        case Screen::Play: case Screen::Listen: return false;
    }
    return false;
}

struct AppState {
    bool running = true;
    bool quitConfirmation = false;
    bool levelExitConfirmation = false;
    int frames = 0;
    Screen screen = Screen::Home;
    Screen onlineReturn = Screen::Home; // catalog entry point, retained across online attempts
};

// The pointer remains usable for pause and confirmations, and is restored
// when leaving gameplay or losing window focus.
inline bool HideGameplayCursor(const AppState& state, bool paused,
                               bool focused) noexcept {
    return state.screen == Screen::Play && !paused && focused &&
           !state.quitConfirmation && !state.levelExitConfirmation;
}

// The navigation policy knows nothing about raylib, file dialogs, audio or
// the chart editor. Those systems only supply the actions for each frame.
struct NavigationInput {
    bool closeRequested = false;
    std::optional<Screen> requestedScreen;
    bool quitConfirmed = false;
    bool quitCanceled = false;
    bool startPressed = false;
    bool restartPressed = false;
    bool homePressed = false;
    bool backPressed = false;
    bool openEditorPressed = false;
    bool openSkinPressed = false;
    bool openSettingsPressed = false;
    bool openPlayPressed = false;
    bool chooseChartPressed = false;
    bool leaveRequested = false;
    bool levelExitConfirmed = false;
    bool levelExitCanceled = false;
};

const char* ScreenName(Screen screen) noexcept;
void UpdateScreenFlow(AppState& state, const NavigationInput& input,
                      bool smokeWindow) noexcept;

} // namespace locus::app
