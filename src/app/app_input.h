#pragma once

#include "app/chart_editor_ui.h"
#include "app/direction_input_events.h"
#include "app/game_settings.h"
#include "app/screen_flow.h"

#include <array>
#include <optional>

namespace locus::app {

struct FrameInput {
    bool closeRequested = false;
    std::optional<Screen> requestedScreen;
    bool quitConfirmed = false;
    bool quitCanceled = false;
    bool startPressed = false;
    bool pausePressed = false;
    bool restartPressed = false;
    bool homePressed = false;
    bool fullscreenPressed = false;
    bool chooseMusicPressed = false;
    bool chooseChartPressed = false;
    bool openEditorPressed = false;
    bool openPlayPressed = false;
    bool openSkinPressed = false;
    bool openSettingsPressed = false;
    // Song browser navigation is collected once, alongside configurable
    // shortcuts. Text fields can consume the same snapshot without polling.
    bool refreshLibraryPressed = false;
    int libraryTreeDelta = 0;
    int libraryChartDelta = 0;
    bool cancelLibrarySearch = false;
    bool backPressed = false;
    bool leaveRequested = false;
    bool levelExitConfirmed = false;
    bool levelExitCanceled = false;
    bool editorSave = false;
    bool editorSaveAs = false;
    bool editorOpen = false;
    bool editorNew = false;
    bool editorTest = false;
    int baseSpeedDelta = 0; // [ / ] and numpad - / + while playing
    int previewTimeDelta = 0; // , / . while playing, 50 ms per step
    int baseSpeedHeld = 0; // held direction for deterministic auto-repeat
    int previewTimeHeld = 0;
    std::array<bool, 4> arrowPressed{};
    std::array<double, 4> arrowCapturedAt{};
    std::array<bool, 4> arrowHeld{};
    // Win32 event stream retains individual OS key times; the existing
    // raylib key snapshots serve as fallback on other platforms.
    DirectionKeyBatch directionEvents;
    bool exactDirectionEvents = false;
    // Conservative native queue watermark from before the last event pump.
    std::optional<double> directionEventsThrough;
    locus::app::EditorControls editor;
    int spectatorSeekStep=0;
    bool spectatorTimelinePressed=false, spectatorPointerDown=false;
    float spectatorPointerFraction=0.0f;
};

// A focused native menu control owns navigation keys. Preserve close requests
// and (optionally) a BACK command produced by that menu's own button; prevent
// the same key from also invoking a global screen/editor shortcut.
inline void SuppressGlobalMenuShortcuts(FrameInput& input,
                                       bool keepBack = false) noexcept {
    input.requestedScreen.reset();
    input.startPressed = false;
    input.homePressed = false;
    input.fullscreenPressed = false;
    input.chooseMusicPressed = false;
    input.chooseChartPressed = false;
    input.openEditorPressed = false;
    input.openPlayPressed = false;
    input.openSkinPressed = false;
    input.openSettingsPressed = false;
    input.refreshLibraryPressed = false;
    input.libraryTreeDelta = 0;
    input.libraryChartDelta = 0;
    input.cancelLibrarySearch = false;
    input.editorSave = false;
    input.editorSaveAs = false;
    input.editorOpen = false;
    input.editorNew = false;
    input.editorTest = false;
    if (!keepBack) input.backPressed = false;
}

FrameInput PollInput(bool debugScreens, Screen currentScreen,
                     const GameSettings& settings,double eventTimeSeconds);

// RmlUi owns modal input; while a prompt is open collect only native
// window-close requests and do not consume the editor text queue.
FrameInput PollFrameInput(bool debugScreens, const AppState& state,
                          const GameSettings& settings,
                          double eventTimeSeconds,
                          bool playPaused = false,
                          bool editorConfirmationOpen = false);

} // namespace locus::app
