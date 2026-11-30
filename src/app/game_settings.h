#pragma once

#include "raylib.h"

#include <array>
#include <filesystem>
#include <map>
#include <utility>
#include <string>
#include <string_view>

namespace locus::app {

enum class GameAction : int {
    Up, Right, Down, Left, Pause, Retry, Home,
    SpeedUp, SpeedDown, PreviewUp, PreviewDown, Count
};
constexpr int kGameActionCount = static_cast<int>(GameAction::Count);

// Menu, library/listen and editor shortcuts have their own context. A
// modifier combination is configurable; Ctrl+S and Ctrl+Shift+S can differ.
enum class ShortcutAction : int {
    Back, OpenLibrary, OpenEditor, OpenSkin, OpenSettings, Fullscreen,
    RefreshLibrary, ChooseMusic, ChooseChart, ListenPause, ListenReplay,
    EditorSave, EditorSaveAs, EditorOpen, EditorNew, EditorTest,
    EditorPreview, EditorRestart, EditorCopy, EditorCut, EditorPaste,
    EditorUndo, EditorRedo, EditorMirrorH, EditorMirrorV,
    EditorZoomIn, EditorZoomOut,
    EditorSnapMore, EditorSnapLess, Count
};
constexpr int kNavigationShortcutCount =
    static_cast<int>(ShortcutAction::EditorSave);
constexpr int kShortcutActionCount = static_cast<int>(ShortcutAction::Count);

struct KeyChord {
    int key = KEY_NULL;
    bool ctrl = false, shift = false;
    bool operator==(const KeyChord& other) const noexcept {
        return key == other.key && ctrl == other.ctrl && shift == other.shift;
    }
};

const char* ActionName(GameAction action) noexcept;
const char* ShortcutName(ShortcutAction action) noexcept;
std::string KeyboardKeyName(int key);
std::string KeyboardChordName(KeyChord chord);

// Direction bindings control scored PLAY only. Editor notes are placed
// exclusively through clickable compass buttons, never by key presses.
enum class AudioOffsetProfile { Automatic, Speakers, Headphones };

struct GameSettings {
    std::array<int, kGameActionCount> keys{{
        KEY_J, KEY_K, KEY_F, KEY_D,
        KEY_ESCAPE, KEY_R, KEY_H,
        KEY_RIGHT_BRACKET, KEY_LEFT_BRACKET, KEY_PERIOD, KEY_COMMA
    }};
    std::array<KeyChord, kShortcutActionCount> shortcuts{{
        {KEY_ESCAPE}, {KEY_P}, {KEY_E}, {KEY_K}, {KEY_S},
        {KEY_F11}, {KEY_F5}, {KEY_O}, {KEY_C},
        {KEY_SPACE}, {KEY_R},
        {KEY_S, true}, {KEY_S, true, true},
        {KEY_O, true}, {KEY_N, true}, {KEY_T},
        {KEY_SPACE}, {KEY_R}, {KEY_C, true}, {KEY_X, true},
        {KEY_V, true}, {KEY_Z, true}, {KEY_Y, true},
        {KEY_I}, {KEY_I, false, true},
        {KEY_EQUAL}, {KEY_MINUS}, {KEY_PERIOD}, {KEY_COMMA}
    }};
    // Global audio output latency, not a chart/song offset. Positive means
    // the audible click arrives late: judge and graphics lag the raw clock.
    // Signed milliseconds, manual entry or metronome calibration.
    int globalOffsetMs = 0; // Fallback when no saved output profile exists.
    static constexpr int kGlobalOffsetLimitMs = 1000;
    static constexpr std::size_t kMaxAudioOffsetProfiles=64;
    static constexpr std::size_t kMaxAudioOutputIdBytes=256;
    AudioOffsetProfile audioOffsetProfile=AudioOffsetProfile::Automatic;
    std::map<std::string,int,std::less<>> audioDeviceOffsetsMs;
    // Runtime endpoint identity and display name are never persisted.
    std::string activeAudioOutputId, activeAudioOutputName;
    std::string_view AudioOffsetKey() const noexcept;
    int AudioOffsetMs() const noexcept;
    bool HasSavedAudioOffset() const noexcept;
    bool SetAudioOffsetMs(int value);
    void ActivateAudioOutput(std::string id,std::string name);
    void CycleAudioOffsetProfile() noexcept;
    const char* AudioOffsetProfileLabel() const noexcept;
    float volume = 0.7f; // music gain, independent of sound effects
    float hitSoundVolume = 0.5f;
    float metronomeVolume = 1.0f;
    static void StepAudioVolume(float& gain,int direction) noexcept;
    int backgroundDim = 65; // PLAY/TEST/replay artwork darkening, percent
    void StepBackgroundDim(int direction) noexcept;
    bool hitFlash = true;
    bool fullscreen = false;
    bool vsync = true;        // Prevent screen tearing; can be overridden by driver.
    int fpsLimit = 240;       // Safety ceiling when VSync is unsupported.
    bool showFps = false;     // Small diagnostic overlay on all screens.
    // ROUTE-only visualization. Never writes to SKIN, PLAY or chart files.
    // Optional in settings v3 so existing user key bindings remain intact.
    float editorPreviewSpeed = 135.0f; // Logical px/s, independent of gameplay.
    float editorPreviewLengthMs = 800.0f; // Visible future path in song ms.
    static constexpr float kEditorSpeedMin = 20.0f;
    static constexpr float kEditorSpeedMax = 2000.0f;
    static constexpr float kEditorLengthMinMs = 50.0f;
    static constexpr float kEditorLengthMaxMs = 10000.0f;
    bool StepEditorPreviewSpeed(int direction) noexcept;
    bool StepEditorPreviewLength(int direction) noexcept;


    // 0 = unlimited; rate caps do not speed up gameplay/audio clocks.
    static constexpr std::array<int, 8> kFpsPresets{{
        30, 60, 90, 120, 144, 165, 240, 0
    }};
    void StepFpsLimit(int direction) noexcept;
    static bool ValidFpsLimit(int value) noexcept;
    std::string FpsLimitLabel() const;

    int Key(GameAction action) const noexcept {
        return keys[static_cast<int>(action)];
    }
    bool Rebind(GameAction action, int key, std::string& error);
    bool RebindShortcut(ShortcutAction action, KeyChord chord,
                        std::string& error);
    KeyChord Shortcut(ShortcutAction action) const noexcept {
        return shortcuts[static_cast<int>(action)];
    }
    bool Valid(std::string& error) const;
};

// Strict modifier matching prevents Ctrl+S from also activating bare S.
inline bool ShortcutPressed(const GameSettings& settings,
                            ShortcutAction action) noexcept {
    const auto chord = settings.Shortcut(action);
    const bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    return ctrl == chord.ctrl && shift == chord.shift &&
           IsKeyPressed(chord.key);
}

bool IsGameDirectionKey(const GameSettings& settings, int key) noexcept;

bool ParseGameSettings(std::string_view text, GameSettings& result,
                       std::string& error);
std::string SerializeGameSettings(const GameSettings& settings);
bool LoadGameSettings(const std::filesystem::path& file, GameSettings& result,
                      std::string& error);
bool SaveGameSettings(const std::filesystem::path& file,
                      const GameSettings& settings, std::string& error);

} // namespace locus::app
