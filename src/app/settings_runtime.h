#pragma once

#include "app/audio_output_monitor.h"
#include "app/demo_transport.h"
#include "app/game_settings.h"
#include "app/menu_controller.h"
#include "app/screen_flow.h"
#include <filesystem>

namespace locus::app {
class LocalMusic;
class GameSession;

void ApplyDisplaySettings(const GameSettings& settings);
void ApplyInitialFullscreen(GameSettings& settings, SettingsUi& ui);

// Main-thread adapter for persistent settings and the isolated calibration
// transport. It borrows gameplay audio, never replaces its clock or chart.
class SettingsRuntime {
public:
    using Clock = double (*)();
    SettingsRuntime(GameSettings& settings, SettingsUi& ui,
        std::filesystem::path file, DemoTransport& music, LocalMusic& local,
        GameSession& session, const core::Chart& demo, Clock clock);
    // True for a changed endpoint after the initial snapshot.
    bool PollAudioOutput();
    void Apply(const MenuEvents& events);
    void ToggleFullscreen();
    void Persist();
    void OnScreenState(const AppState& state);
    void Update(double now);
    void Shutdown();
private:
    void StartCalibration();
    GameSettings& settings_;
    SettingsUi& ui_;
    std::filesystem::path file_;
    DemoTransport& music_;
    LocalMusic& local_;
    GameSession& session_;
    const core::Chart& demo_;
    Clock clock_;
    DemoTransport calibration_;
    AudioOutputMonitor audioOutput_;
    bool audioOutputSeen_=false;
};
} // namespace locus::app
