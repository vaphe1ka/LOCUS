#pragma once

#include "app/app_input.h"
#include "app/game_settings.h"
#include "app/menu_ui.h"
#include "app/skin_menu.h"
#include "app/song_library.h"

namespace locus::app {

// File operations use the same configured chords in both authoring
// workspaces. The screen owns the action; the physical binding is shared.
inline SkinCommand SkinFileShortcut(const FrameInput& input) noexcept {
    if (input.editorSaveAs) return SkinCommand::SaveAs;
    if (input.editorSave) return SkinCommand::Save;
    if (input.editorOpen) return SkinCommand::Load;
    return SkinCommand::None;
}

struct MenuEvents {
    account::Action accountAction = account::Action::None;
    bool exportSelected = false;
    bool attachBackground = false;
    bool removeBackground = false;
    bool refresh = false;
    bool backRequested = false; // UI event; frame input owns actual navigation.
    bool playSelected = false;
    int viewResultIndex = -1; // Actual saved attempt, never a gameplay replay.
    bool editSelected = false;
    bool openSet = false; // Editor SET tab for the selected managed Song Set.
    bool newDifficulty = false;
    bool duplicateDifficulty = false;
    bool trashDifficulty = false;
    bool trashSongSet = false;
    bool restoreDeleted = false;
    bool saveSettings = false;
    bool calibrationStart = false;
    bool calibrationStop = false;
    bool calibrationTap = false;
    double calibrationTapAt = 0.0; // Original monotonic keydown timestamp.
    int previewStartDeltaMs = 0; // Song Set's menu-only listening origin.
    bool toggleFullscreen = false;
    bool applyDisplaySettings = false;
    locus::app::SkinCommand skinCommand = locus::app::SkinCommand::None;
    bool watchReplay = false;
};


MenuEvents HandleMenuInput(const AppState& state, FrameInput& input,
                            const SongLibrary& library, SongSelectUi& libraryUi,
                            GameSettings& settings, SettingsUi& settingsUi,
                            Skin& draftSkin, SkinUi& skinUi,
                            HomeMenuUi& homeUi, double now,
                            bool nativeSettings = false);

} // namespace locus::app
