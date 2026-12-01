#include "app/settings_runtime.h"
#include "app/game_session.h"
#include "app/local_music.h"
#include "app/window_mode.h"
#include <utility>

namespace locus::app {

void ApplyDisplaySettings(const GameSettings& settings) {
    // Swap interval may still be overridden by the GPU driver. Neither
    // display setting changes the musical clock.
    if (settings.vsync) SetWindowState(FLAG_VSYNC_HINT);
    else ClearWindowState(FLAG_VSYNC_HINT);
    SetTargetFPS(settings.fpsLimit);
}
void ApplyInitialFullscreen(GameSettings& settings, SettingsUi& ui) {
    if (settings.fullscreen && !SetBorderlessDesktop(true)) {
        settings.fullscreen = false;
        ui.notice = "BORDERLESS DESKTOP MODE UNAVAILABLE";
        ui.noticeError = true;
    }
}

SettingsRuntime::SettingsRuntime(GameSettings& settings, SettingsUi& ui,
    std::filesystem::path file, DemoTransport& music, LocalMusic& local,
    GameSession& session, const core::Chart& demo, Clock clock)
    : settings_(settings), ui_(ui), file_(std::move(file)), music_(music),
      local_(local), session_(session), demo_(demo), clock_(clock) {}

bool SettingsRuntime::PollAudioOutput() {
    auto output=audioOutput_.TakeChange();
    if(!output) return false;
    const bool changed=audioOutputSeen_ || output->defaultChanges!=0 || output->id.empty();
    audioOutputSeen_=true;
    // Never mix taps or typed offset values from two physical outputs.
    if(ui_.calibrationOpen || ui_.editingGlobalOffset) {
        Shutdown();
        ui_.editingGlobalOffset=false;
        ui_.globalOffsetBuffer.clear();
        ui_.notice="AUDIO OUTPUT CHANGED - OFFSET EDIT CANCELED";
        ui_.noticeError=true;
    }
    settings_.ActivateAudioOutput(std::move(output->id),std::move(output->name));
    session_.SetGlobalOffsetMs(settings_.AudioOffsetMs());
    return changed;
}

void SettingsRuntime::Persist() {
    std::string failure;
    if (!SaveGameSettings(file_,settings_,failure)) {
        ui_.notice = "SETTINGS NOT SAVED: " + failure;
        ui_.noticeError = true;
    } else {
        ui_.notice = "SETTINGS SAVED";
        ui_.noticeError = false;
    }
}
void SettingsRuntime::StartCalibration() {
    core::Chart guide=demo_;
    guide.bpm=GlobalOffsetCalibrator::kBpm;
    guide.lengthBeats=GlobalOffsetCalibrator::kTotalQuarterBeats;
    calibration_.Shutdown();
    if (!calibration_.Initialize(guide)) {
        ui_.calibrationOpen=false;
        ui_.notice="METRONOME COULD NOT START: CHECK AUDIO DEVICE";
        ui_.noticeError=true;
        return;
    }
    const double now=clock_();
    calibration_.SetVolume(settings_.metronomeVolume);
    calibration_.Start(now);
    ui_.calibration.Start();
    ui_.calibrationExpired=false;
}
void SettingsRuntime::Apply(const MenuEvents& events) {
    if (events.calibrationStop) calibration_.Shutdown();
    if (events.calibrationStart) StartCalibration();
    if (events.calibrationTap && ui_.calibrationOpen && calibration_.Playing()) {
        // Use the physical key-down timestamp, not handler time.
        ui_.calibration.Tap(calibration_.SongSeconds(events.calibrationTapAt));
        if (ui_.calibration.Complete()) calibration_.Stop();
    }
    if (events.toggleFullscreen && !SetBorderlessDesktop(settings_.fullscreen)) {
        settings_.fullscreen=!settings_.fullscreen;
        ui_.notice="DISPLAY MODE SWITCH FAILED";
        ui_.noticeError=true;
    }
    if (events.applyDisplaySettings) ApplyDisplaySettings(settings_);
    if (events.saveSettings) {
        music_.SetVolume(settings_.volume);
        local_.SetVolume(settings_.volume);
        calibration_.SetVolume(settings_.metronomeVolume);
        session_.SetGlobalOffsetMs(settings_.AudioOffsetMs());
        Persist();
    }
}
void SettingsRuntime::ToggleFullscreen() {
    if (SetBorderlessDesktop(!settings_.fullscreen)) {
        settings_.fullscreen=!settings_.fullscreen;
        Persist();
    }
}
void SettingsRuntime::OnScreenState(const AppState& state) {
    if (ui_.calibrationOpen && (state.screen!=Screen::Settings || state.quitConfirmation))
        Shutdown();
}
void SettingsRuntime::Update(double now) {
    if (!ui_.calibrationOpen || !calibration_.Playing()) return;
    calibration_.Update(now);
    if (!calibration_.Playing() && !ui_.calibration.Complete())
        ui_.calibrationExpired=true;
}
void SettingsRuntime::Shutdown() {
    ui_.calibrationOpen=false;
    calibration_.Shutdown();
}
} // namespace locus::app
