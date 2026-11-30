#include "app/game_settings.h"
#include "app/settings_input.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <string>

using namespace locus::app;

namespace {
bool Check(bool ok, const char* label) {
    if (!ok) std::cerr << "SETTINGS_FAIL " << label << '\n';
    return ok;
}
}

int main() {
    bool ok = true;
    {
        GameSettings settings;
        SettingsUi ui;
        FrameInput input;
        input.openEditorPressed=input.closeRequested=true;
        ok &= Check(!SettingsOwnsKeyboard(ui) &&
            !ApplySettingsKeyboard(input,settings,ui,{}).saveSettings &&
            input.openEditorPressed && input.closeRequested,"idle Settings leaves navigation alone");
        ui.calibrationOpen=true;
        input.arrowPressed[1]=true;
        input.arrowCapturedAt[1]=123.456;
        const auto tap=ApplySettingsKeyboard(input,settings,ui,{});
        ok &= Check(tap.calibrationTap && tap.calibrationTapAt==123.456 &&
            input.closeRequested && !input.openEditorPressed && !input.arrowPressed[1],
            "calibration preserves exact tap time and native close, consumes shortcuts");
        ui.calibrationExpired=true;
        input.arrowPressed[1]=true;
        ok &= Check(!ApplySettingsKeyboard(input,settings,ui,{}).calibrationTap,
            "expired calibration ignores taps");
        SettingsKeyboardInput escape;escape.escape=true;
        ok &= Check(ApplySettingsKeyboard(input,settings,ui,escape).calibrationStop &&
            !ui.calibrationOpen,"escape stops calibration");
        ui.editingGlobalOffset=true;
        ui.globalOffsetBuffer="-";
        SettingsKeyboardInput text;text.text="12x3";
        ApplySettingsKeyboard(input,settings,ui,text);
        ok &= Check(ui.globalOffsetBuffer=="-123","offset accepts only signed decimal text");
        SettingsKeyboardInput enter;enter.enter=true;
        ok &= Check(ApplySettingsKeyboard(input,settings,ui,enter).saveSettings &&
            settings.globalOffsetMs==-123 && !ui.editingGlobalOffset,"valid offset commits");
        ui.editingGlobalOffset=true;ui.globalOffsetBuffer="1001";
        ok &= Check(!ApplySettingsKeyboard(input,settings,ui,enter).saveSettings &&
            ui.editingGlobalOffset && ui.noticeError && settings.globalOffsetMs==-123,
            "invalid offset preserves saved value");
        ApplySettingsKeyboard(input,settings,ui,escape);
        ui.capturing=static_cast<int>(GameAction::Left);
        SettingsKeyboardInput key;key.binding={KEY_LEFT_CONTROL};
        ApplySettingsKeyboard(input,settings,ui,key);
        ok &= Check(ui.capturing>=0,"modifier alone does not bind");
        key.binding={KEY_A};
        ok &= Check(ApplySettingsKeyboard(input,settings,ui,key).saveSettings &&
            ui.capturing==-1 && settings.Key(GameAction::Left)==KEY_A,
            "gameplay capture commits valid key");
        ui.capturing=static_cast<int>(GameAction::Up);
        key.binding={KEY_A};
        ok &= Check(!ApplySettingsKeyboard(input,settings,ui,key).saveSettings &&
            ui.capturing>=0 && ui.noticeError && settings.Key(GameAction::Up)==KEY_J,
            "duplicate binding does not commit");
        ApplySettingsKeyboard(input,settings,ui,escape);
        ok &= Check(ui.capturing==-1,"escape cancels ordinary capture");
        ui.capturing=static_cast<int>(GameAction::Pause);
        escape.binding={KEY_ESCAPE};
        ok &= Check(ApplySettingsKeyboard(input,settings,ui,escape).saveSettings &&
            ui.capturing==-1,"escape remains bindable to pause");
    }
    GameSettings options;
    std::string error;
    ok &= Check(options.Valid(error) &&
                options.Key(GameAction::Up) == KEY_J &&
                options.Key(GameAction::Right) == KEY_K &&
                options.Key(GameAction::Down) == KEY_F &&
                options.Key(GameAction::Left) == KEY_D &&
                options.Key(GameAction::Pause) == KEY_ESCAPE &&
                std::string(ActionName(GameAction::Pause)) == "PAUSE / MENU" &&
                options.Shortcut(ShortcutAction::EditorSave).key == KEY_S &&
                options.Shortcut(ShortcutAction::EditorSave).ctrl &&
                options.vsync && options.fpsLimit == 240 && !options.showFps &&
                options.globalOffsetMs == 0 &&
                options.editorPreviewSpeed == 135.0f &&
                options.editorPreviewLengthMs == 800.0f,
                "default editor presentation is independent of gameplay settings");
    ok &= Check(IsGameDirectionKey(options, KEY_D) &&
                !IsGameDirectionKey(options, KEY_LEFT),
                "direction bindings belong to scored gameplay only");
    ok &= Check(options.Rebind(GameAction::Left, KEY_A, error) &&
                options.Rebind(GameAction::Up, KEY_W, error) &&
                options.Rebind(GameAction::Right, KEY_D, error) &&
                options.Key(GameAction::Up) == KEY_W,
                "gameplay directions can use WASD or other keyboard keys");
    ok &= Check(IsGameDirectionKey(options, KEY_W) &&
                IsGameDirectionKey(options, KEY_D),
                "rebound gameplay keys apply immediately");
    ok &= Check(!options.Rebind(GameAction::Left, KEY_W, error) &&
                options.Key(GameAction::Left) == KEY_A,
                "duplicate binding is rejected without changing old key");
    ok &= Check(options.Rebind(GameAction::Pause, KEY_SPACE, error) &&
                options.Rebind(GameAction::Pause, KEY_ESCAPE, error) &&
                !options.Rebind(GameAction::Retry, KEY_F11, error) &&
                !options.Rebind(GameAction::Up, KEY_ESCAPE, error) &&
                options.Key(GameAction::Pause) == KEY_ESCAPE,
                "ESC can bind to pause only, F11 remains fullscreen-specific");
    ok &= Check(options.RebindShortcut(
                    ShortcutAction::EditorSave, {KEY_B, true}, error) &&
                options.RebindShortcut(
                    ShortcutAction::EditorSaveAs, {KEY_B, true, true}, error) &&
                !options.RebindShortcut(
                    ShortcutAction::EditorOpen, {KEY_B, true}, error) &&
                options.Shortcut(ShortcutAction::EditorOpen).key == KEY_O &&
                KeyboardChordName(options.Shortcut(ShortcutAction::EditorSave)) ==
                    "CTRL+B",
                "editor hotkeys include modifiers, reject duplicate chords");

    options.volume = 0.4f;
    options.hitSoundVolume=0.35f;
    options.metronomeVolume=0.85f;
    options.backgroundDim=35;
    options.StepBackgroundDim(1);
    options.hitFlash = false;
    options.fullscreen = true;
    options.vsync = false;
    options.fpsLimit = 144;
    options.showFps = true;
    options.globalOffsetMs = 200;
    options.editorPreviewSpeed = 480.0f;
    options.editorPreviewLengthMs = 1700.0f;
    const std::string serialized = SerializeGameSettings(options);
    GameSettings parsed;
    ok &= Check(ParseGameSettings(serialized, parsed, error) &&
                parsed.Key(GameAction::Up) == KEY_W &&
                parsed.Key(GameAction::Right) == KEY_D &&
                parsed.volume > 0.39f && parsed.volume < 0.41f &&
                parsed.hitSoundVolume==0.35f && parsed.metronomeVolume==0.85f &&
                parsed.backgroundDim==40 &&
                !parsed.hitFlash && parsed.fullscreen &&
                parsed.Shortcut(ShortcutAction::EditorSave).key == KEY_B &&
                parsed.Shortcut(ShortcutAction::EditorSave).ctrl &&
                !parsed.Shortcut(ShortcutAction::EditorSave).shift &&
                !parsed.vsync && parsed.fpsLimit == 144 && parsed.showFps &&
                parsed.globalOffsetMs == 200 &&
                parsed.editorPreviewSpeed == 480.0f &&
                parsed.editorPreviewLengthMs == 1700.0f,
                "editor preview settings and gameplay bindings survive JSON");
    ok &= Check(parsed.Key(GameAction::Up) == KEY_W,
                "persisted gameplay direction keys survive restarting");
    // Editor-only view controls must not change any gameplay, audio-speed
    // or skin parameters, and their increment buttons clamp safely.
    GameSettings editorView = parsed;
    ok &= Check(editorView.StepEditorPreviewSpeed(1) &&
                editorView.editorPreviewSpeed == 505.0f &&
                editorView.StepEditorPreviewLength(-1) &&
                editorView.editorPreviewLengthMs == 1600.0f &&
                editorView.Key(GameAction::Pause) == parsed.Key(GameAction::Pause),
                "editor preview controls change only their own preferences");
    editorView.editorPreviewSpeed = GameSettings::kEditorSpeedMax;
    editorView.editorPreviewLengthMs = GameSettings::kEditorLengthMinMs;
    ok &= Check(!editorView.StepEditorPreviewSpeed(1) &&
                !editorView.StepEditorPreviewLength(-1) &&
                editorView.Valid(error),
                "editor preview controls clamp safely at their limits");
    editorView.editorPreviewLengthMs = 99999.0f;
    ok &= Check(!editorView.Valid(error),
                "out-of-range editor preview values are rejected");

    // Old v3 settings are still the same current format: adding an optional
    // editor-only preference must not reset a user's custom keyboard binds.
    auto existingV3 = nlohmann::json::parse(serialized);
    existingV3.erase("globalOffsetMs");
    existingV3.erase("backgroundDim");
    existingV3.erase("editorPreviewSpeed");
    existingV3.erase("editorPreviewLengthMs");
    GameSettings preserved;
    ok &= Check(ParseGameSettings(existingV3.dump(), preserved, error) &&
                preserved.globalOffsetMs == 0 && preserved.backgroundDim==65 &&
                preserved.editorPreviewSpeed == 135.0f &&
                preserved.editorPreviewLengthMs == 800.0f &&
                preserved.Shortcut(ShortcutAction::EditorSave).key == KEY_B &&
                preserved.Key(GameAction::Up) == KEY_W,
                "v3 key bindings survive addition of optional editor view controls");
    existingV3["editorPreviewSpeed"] = "fast";
    GameSettings untouched = parsed;
    ok &= Check(!ParseGameSettings(existingV3.dump(), untouched, error) &&
                untouched.editorPreviewSpeed == 480.0f,
                "invalid editor preference cannot partially overwrite settings");

    auto invalidDim=nlohmann::json::parse(serialized);
    invalidDim["backgroundDim"]=101;
    GameSettings dim=parsed;
    ok &= Check(!ParseGameSettings(invalidDim.dump(),dim,error) &&
                dim.backgroundDim==40,"invalid background dim leaves settings unchanged");
    dim.backgroundDim=98; dim.StepBackgroundDim(1);
    ok &= Check(dim.backgroundDim==100,"background dim upper clamp");
    dim.backgroundDim=2; dim.StepBackgroundDim(-1);
    ok &= Check(dim.backgroundDim==0,"background dim lower clamp");

    auto invalidOffset = nlohmann::json::parse(serialized);
    invalidOffset["globalOffsetMs"] = 1001;
    GameSettings offsetUnchanged = parsed;
    ok &= Check(!ParseGameSettings(invalidOffset.dump(), offsetUnchanged, error) &&
                offsetUnchanged.globalOffsetMs == 200,
                "out-of-range global offset rejects settings atomically");
    invalidOffset["globalOffsetMs"] = "late";
    ok &= Check(!ParseGameSettings(invalidOffset.dump(), offsetUnchanged, error) &&
                offsetUnchanged.globalOffsetMs == 200,
                "global offset must be signed integer milliseconds");
    invalidOffset["globalOffsetMs"] = -350;
    GameSettings negativeOffset;
    ok &= Check(ParseGameSettings(invalidOffset.dump(), negativeOffset, error) &&
                negativeOffset.globalOffsetMs == -350,
                "negative offsets can compensate early audio");
    GameSettings outputs=parsed;
    outputs.ActivateAudioOutput("windows:usb-1","USB headphones");
    ok &= Check(outputs.AudioOffsetMs()==200 && !outputs.HasSavedAudioOffset() &&
                outputs.SetAudioOffsetMs(84),"new output inherits old offset until calibrated");
    outputs.ActivateAudioOutput("windows:speaker-2","Speakers");
    ok &= Check(outputs.AudioOffsetMs()==200 && outputs.SetAudioOffsetMs(-17),
                "separate output keeps independent offset");
    outputs.ActivateAudioOutput("windows:usb-1","Renamed headphones");
    ok &= Check(outputs.AudioOffsetMs()==84 && outputs.globalOffsetMs==200,
                "stable device identity survives label change and reconnection");
    outputs.CycleAudioOffsetProfile();
    ok &= Check(outputs.AudioOffsetProfileLabel()==std::string("SPEAKERS") &&
                outputs.SetAudioOffsetMs(22),"manual speakers profile");
    outputs.CycleAudioOffsetProfile();
    ok &= Check(outputs.SetAudioOffsetMs(137),"manual headphone profile");
    GameSettings reloaded;
    ok &= Check(ParseGameSettings(SerializeGameSettings(outputs),reloaded,error) &&
        reloaded.activeAudioOutputId.empty() &&
        reloaded.AudioOffsetMs()==137 && reloaded.audioDeviceOffsetsMs.size()==4,
        "manual profile and all endpoint offsets survive restart");
    reloaded.CycleAudioOffsetProfile();
    reloaded.ActivateAudioOutput("windows:speaker-2","Speakers");
    ok &= Check(reloaded.AudioOffsetMs()==-17 && reloaded.HasSavedAudioOffset(),
                "automatic profile resumes persisted endpoint calibration");
    auto malformed=nlohmann::json::parse(SerializeGameSettings(outputs));
    malformed["audioDeviceOffsetsMs"]["windows:usb-1"]=1001;
    ok &= Check(!ParseGameSettings(malformed.dump(),reloaded,error) &&
                reloaded.AudioOffsetMs()==-17,
                "invalid device profile never partially overwrites settings");
    GameSettings display = parsed;
    display.StepFpsLimit(1);
    ok &= Check(display.fpsLimit == 165 &&
                display.Valid(error) &&
                display.FpsLimitLabel() == "165 FPS",
                "FPS preset moves forward and keeps a valid cap");
    display.StepFpsLimit(100);
    ok &= Check(display.fpsLimit == 0 &&
                display.FpsLimitLabel() == "UNLIMITED" &&
                display.Valid(error),
                "unlimited FPS can be selected as the last preset");
    display.StepFpsLimit(-100);
    ok &= Check(display.fpsLimit == 30,
                "FPS presets safely clamp at 30");
    display.fpsLimit = 1000;
    ok &= Check(!display.Valid(error),
                "unsupported FPS limit is rejected");
    auto missingDisplay = nlohmann::json::parse(serialized);
    missingDisplay.erase("fpsLimit");
    GameSettings missingGuard = parsed;
    ok &= Check(!ParseGameSettings(missingDisplay.dump(), missingGuard, error) &&
                missingGuard.fpsLimit == 144,
                "current settings require every display field");
    auto invalidDisplay = nlohmann::json::parse(serialized);
    invalidDisplay["vsync"] = "yes";
    GameSettings unmodified = parsed;
    ok &= Check(!ParseGameSettings(invalidDisplay.dump(), unmodified, error) &&
                !unmodified.vsync && unmodified.fpsLimit == 144,
                "malformed display option cannot partially overwrite settings");
    invalidDisplay["vsync"] = true;
    invalidDisplay["fpsLimit"] = 150;
    ok &= Check(!ParseGameSettings(invalidDisplay.dump(), unmodified, error) &&
                !unmodified.vsync && unmodified.fpsLimit == 144,
                "unsupported frame caps are rejected atomically");
    GameSettings previousDefault;
    previousDefault.keys[static_cast<int>(GameAction::Up)] = KEY_UP;
    previousDefault.keys[static_cast<int>(GameAction::Right)] = KEY_RIGHT;
    previousDefault.keys[static_cast<int>(GameAction::Down)] = KEY_DOWN;
    previousDefault.keys[static_cast<int>(GameAction::Left)] = KEY_LEFT;
    GameSettings deliberateArrows;
    ok &= Check(ParseGameSettings(SerializeGameSettings(previousDefault),
                                  deliberateArrows, error) &&
                deliberateArrows.Key(GameAction::Up) == KEY_UP &&
                deliberateArrows.Key(GameAction::Left) == KEY_LEFT,
                "current settings preserve remapped arrow bindings");
    auto outdated = nlohmann::json::parse(serialized);
    outdated["version"] = 2;
    GameSettings outdatedGuard = parsed;
    ok &= Check(!ParseGameSettings(outdated.dump(), outdatedGuard, error) &&
                outdatedGuard.fpsLimit == 144,
                "old settings versions are rejected without mutation");

    GameSettings unchanged = parsed;
    const std::string corrupt =
        std::string(serialized).replace(serialized.find("\"version\": 3"),
                                        sizeof("\"version\": 3") - 1,
                                        "\"version\": 999");
    ok &= Check(!ParseGameSettings(corrupt, unchanged, error) &&
                unchanged.Key(GameAction::Up) == KEY_W,
                "unknown settings versions are rejected without partial mutation");

    const auto unique = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto folder = std::filesystem::temp_directory_path() /
                        ("locus-settings-test-" + unique);
    const auto file = folder / "settings.json";
    GameSettings onDisk;
    ok &= Check(LoadGameSettings(file, onDisk, error) &&
                onDisk.Key(GameAction::Up) == KEY_J,
                "missing settings file uses new shared DFJK defaults");
    ok &= Check(SaveGameSettings(file, options, error) &&
                LoadGameSettings(file, onDisk, error) &&
                onDisk.Key(GameAction::Up) == KEY_W &&
                !onDisk.hitFlash &&
                !onDisk.vsync && onDisk.fpsLimit == 144 && onDisk.showFps &&
                onDisk.Shortcut(ShortcutAction::EditorSave).key == KEY_B &&
                onDisk.globalOffsetMs == 200 &&
                onDisk.editorPreviewSpeed == 480.0f &&
                onDisk.editorPreviewLengthMs == 1700.0f,
                "settings persist across application restart");
    options.volume = 0.9f;
    ok &= Check(SaveGameSettings(file, options, error) &&
                LoadGameSettings(file, onDisk, error) &&
                onDisk.volume > 0.89f,
                "changing settings atomically replaces previous config file");

    // A stale legacy .tmp or a failed rename must never corrupt the
    // published config. Exclusive staging files are cleaned after failure.
    {
        std::ofstream(folder / "settings.json.tmp") << "abandoned legacy staging";
        options.volume = 0.55f;
        ok &= Check(SaveGameSettings(file, options, error) &&
                    LoadGameSettings(file, onDisk, error) &&
                    onDisk.volume > 0.54f &&
                    std::filesystem::exists(folder / "settings.json.tmp"),
                    "stale staging file cannot interfere with a new save");
        const auto blocked = folder / "blocked.json";
        std::filesystem::create_directory(blocked);
        ok &= Check(!SaveGameSettings(blocked, options, error) &&
                    std::filesystem::is_directory(blocked) &&
                    LoadGameSettings(file, onDisk, error) &&
                    onDisk.volume > 0.54f,
                    "failed publish leaves previous settings unchanged");
        bool leakedStage = false;
        for (const auto& entry : std::filesystem::directory_iterator(folder))
            if (entry.path().filename().string().find("blocked.json.tmp-") == 0)
                leakedStage = true;
        ok &= Check(!leakedStage, "failed settings publish removes its staging file");
        std::ofstream(folder / "not-a-folder") << "file";
        ok &= Check(!SaveGameSettings(folder / "not-a-folder" / "settings.json",
                                      options, error),
                    "failure before writing is reported");
    }
    std::error_code ec;
    std::filesystem::remove_all(folder, ec);
    if (!ok) return 1;
    std::cout << "GAME_SETTINGS_PASS persistent bindings, validation, settings UI model\n";
    return 0;
}
