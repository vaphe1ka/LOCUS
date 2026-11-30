#include "app/native_settings_ui.h"

#include "app/menu_controller.h"
#include "app/menu_ui.h"
#include "app/rml_ui_text.h"
#include "app/rml_modal_focus.h"

#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>
#include <algorithm>
#include <cmath>
#include <sstream>

namespace locus::app {
namespace {
int GlobalBindingIndex(int group, int local) {
    return group == 0 ? local : kGameActionCount +
        (group == 1 ? local : kNavigationShortcutCount + local);
}
} // namespace

void NativeSettingsUi::Attach(Rml::ElementDocument* document) noexcept {
    document_ = document;
    lastCapture_=-1;
    textCache_.clear();
    lastPage_ = -1;
    lastGroup_ = -1;
    lastCalibration_ = false;
    // Attach also runs when returning to an existing hidden document.
    // Reset the real layer along with the cached visibility state.
    if (document_) SetRmlModalVisibility(document_->GetElementById("settings-calibration"),false);
}
void NativeSettingsUi::BeginFrame(GameSettings& settings, SettingsUi& ui,
                                  FrameInput& input, MenuEvents& events) noexcept {
    settings_ = &settings;
    ui_ = &ui;
    input_ = &input;
    events_ = &events;
}
void NativeSettingsUi::EndFrame() noexcept {
    settings_ = nullptr;
    ui_ = nullptr;
    input_ = nullptr;
    events_ = nullptr;
}
void NativeSettingsUi::SetText(const char* id, const std::string& value) {
    if (!document_) return;
    const auto found = textCache_.find(id);
    if (found != textCache_.end() && found->second == value) return;
    if (auto* element = document_->GetElementById(id)) {
        UpdateRmlText(element, value);
        textCache_[id] = value;
    }
}
void NativeSettingsUi::UpdateBindings() {
    if (!document_ || !settings_ || !ui_) return;
    auto* list=document_->GetElementById("bind-list");
    if (!list) return;
    const int group=ui_->bindingGroup;
    const int count=SettingsBindingCount(group);
    const bool rebuild=group!=lastGroup_;
    if (rebuild) {
        std::ostringstream html;
        for (int local=0;local<count;++local) {
            const int index=GlobalBindingIndex(group,local);
            const std::string name=index<kGameActionCount
                ? ActionName(static_cast<GameAction>(index))
                : ShortcutName(static_cast<ShortcutAction>(index-kGameActionCount));
            html << "<div class='binding-row'><div class='binding-label'>"
                 << EscapeRml(name) << "</div><button class='binding-key'"
                 << " data-action='bind' data-index='" << index << "'>"
                 << "<span class='button-label'>...</span></button></div>";
        }
        list->SetInnerRML(html.str());
        if (auto* scroll=document_->GetElementById("bind-scroll"))
            scroll->SetScrollTop(0.0f);
        lastGroup_=group;
    }
    // A rebind updates only the affected label and capturing class. Idle
    // frames do not format key names, allocate markup, or touch the DOM.
    for (int local=0;local<count;++local) {
        const int index=GlobalBindingIndex(group,local);
        const bool game=index<kGameActionCount;
        const KeyChord chord=game ? KeyChord{settings_->Key(static_cast<GameAction>(index))}
            : settings_->Shortcut(static_cast<ShortcutAction>(index-kGameActionCount));
        const bool capturing=ui_->capturing==index;
        if (!rebuild && chord==bindingSnapshot_[index] &&
            capturing==(lastCapture_==index)) continue;
        auto* row=list->GetChild(local);
        auto* button=row ? row->GetChild(1) : nullptr;
        if (!button) continue;
        button->SetClass("capturing",capturing);
        UpdateRmlText(button,capturing ? "PRESS KEY..." :
            game ? KeyboardKeyName(chord.key) : KeyboardChordName(chord));
        bindingSnapshot_[index]=chord;
    }
    lastCapture_=ui_->capturing;
}
void NativeSettingsUi::Sync() {
    if (!document_ || !settings_ || !ui_) return;
    const bool display = ui_->page == SettingsPage::Display;
    if (lastPage_ != static_cast<int>(ui_->page)) {
        if (auto* elem = document_->GetElementById("settings-display"))
            elem->SetProperty("display", display ? "flex" : "none");
        if (auto* elem = document_->GetElementById("settings-audio"))
            elem->SetProperty("display", display ? "none" : "flex");
        if (auto* elem = document_->GetElementById("tab-display"))
            elem->SetClass("selected", display);
        if (auto* elem = document_->GetElementById("tab-audio"))
            elem->SetClass("selected", !display);
        lastPage_ = static_cast<int>(ui_->page);
    }
    for (int group = 0; group < 3; ++group) {
        const char* id = group == 0 ? "group-play" :
                         group == 1 ? "group-menus" : "group-editor";
        if (auto* elem = document_->GetElementById(id))
            elem->SetClass("selected", ui_->bindingGroup == group);
    }
    SetText("value-background-dim",std::to_string(settings_->backgroundDim)+"%");
    SetText("value-vsync", settings_->vsync ? "ON" : "OFF");
    SetText("value-fps", settings_->FpsLimitLabel());
    SetText("value-show-fps", settings_->showFps ? "ON" : "OFF");
    SetText("value-fullscreen", settings_->fullscreen ? "ON" : "OFF");
    const auto volumeLabel=[](float gain) {
        return std::to_string(static_cast<int>(std::lround(gain*100.0f)))+"%";
    };
    SetText("value-volume",volumeLabel(settings_->volume));
    SetText("value-hitsound-volume",volumeLabel(settings_->hitSoundVolume));
    SetText("value-metronome-volume",volumeLabel(settings_->metronomeVolume));
    const int activeOffset=settings_->AudioOffsetMs();
    SetText("audio-output-name",settings_->activeAudioOutputName.empty()
        ? "Default output unavailable" : settings_->activeAudioOutputName);
    SetText("value-offset-profile",settings_->AudioOffsetProfileLabel());
    SetText("offset-profile-status",settings_->HasSavedAudioOffset()
        ? "Saved profile" : "Using global fallback until calibrated");
    const std::string offset = ui_->editingGlobalOffset
        ? ui_->globalOffsetBuffer + "_"
        : (activeOffset>0 ? "+" : "")+std::to_string(activeOffset)+" MS";
    SetText("value-offset", offset);
    SetText("settings-notice", ui_->notice);
    if (auto* elem = document_->GetElementById("settings-notice"))
        elem->SetClass("error", ui_->noticeError);
    UpdateBindings();
    if (ui_->calibrationOpen != lastCalibration_) {
        SetRmlModalVisibility(document_->GetElementById("settings-calibration"),
                              ui_->calibrationOpen);
        lastCalibration_ = ui_->calibrationOpen;
    }
    if (!ui_->calibrationOpen) return;
    const auto& calibration = ui_->calibration;
    SetText("calibration-progress", std::to_string(calibration.Count()) +
        " / " + std::to_string(GlobalOffsetCalibrator::kRequiredTaps) + " TAPS");
    const bool reliable = calibration.Complete() && calibration.Reliable();
    if (reliable)
        SetText("calibration-feedback", "SUGGESTED OFFSET: " +
            std::to_string(calibration.SuggestedMs()) + " MS / VARIATION " +
            std::to_string(calibration.JitterMs()) + " MS");
    else if (calibration.Complete() || ui_->calibrationExpired)
        SetText("calibration-feedback", "INCONSISTENT TAPS - RETRY");
    else
        SetText("calibration-feedback", "KEEP TAPPING IN TIME WITH THE BEAT");
    if (auto* elem = document_->GetElementById("calibration-apply")) {
        if (reliable) elem->RemoveAttribute("disabled");
        else elem->SetAttribute("disabled", "");
    }
}
void NativeSettingsUi::ProcessEvent(Rml::Event& event) {
    if (!document_ || !ui_ || !settings_ || !input_ || !events_ ||
        event.GetType() != "click") return;
    Rml::Element* target = event.GetTargetElement();
    while (target && !target->HasAttribute("data-action"))
        target = target->GetParentNode();
    if (!target) return;
    const std::string action = target->GetAttribute<Rml::String>("data-action", "");
    if (ui_->calibrationOpen) {
        if (action == "calibration-cancel") {
            ui_->calibrationOpen = false;
            events_->calibrationStop = true;
        } else if (action == "calibration-retry") {
            ui_->calibration.Start();
            ui_->calibrationExpired = false;
            events_->calibrationStart = true;
        } else if (action == "calibration-apply" &&
                   ui_->calibration.Complete() && ui_->calibration.Reliable()) {
            const bool saved=settings_->SetAudioOffsetMs(ui_->calibration.SuggestedMs());
            ui_->calibrationOpen=false;
            ui_->notice=saved ? "AUDIO OFFSET CALIBRATED: "+
                std::to_string(settings_->AudioOffsetMs())+" MS"
                : "CANNOT SAVE ANOTHER AUDIO OFFSET PROFILE";
            ui_->noticeError=!saved;
            events_->saveSettings=saved;
            events_->calibrationStop = true;
        }
        return;
    }
    if (ui_->capturing >= 0 || ui_->editingGlobalOffset) return;
    if (action == "page-display") ui_->page = SettingsPage::Display;
    else if (action == "page-audio") ui_->page = SettingsPage::Game;
    else if (action == "group-play" || action == "group-menus" ||
             action == "group-editor") {
        ui_->bindingGroup = action == "group-play" ? 0 :
                            action == "group-menus" ? 1 : 2;
        ui_->firstBinding = 0;
    } else if (action == "bind") {
        const int index = target->GetAttribute<int>("data-index", -1);
        if (index >= 0 && index < kGameActionCount + kShortcutActionCount) {
            ui_->capturing = index;
            ui_->notice = "PRESS KEY (+CTRL/SHIFT) / RIGHT-CLICK CANCEL";
            ui_->noticeError = false;
        }
    } else if (action == "vsync") {
        settings_->vsync = !settings_->vsync;
        events_->applyDisplaySettings = true;
        events_->saveSettings = true;
    } else if (action == "fps-minus" || action == "fps-plus") {
        const int before = settings_->fpsLimit;
        settings_->StepFpsLimit(action == "fps-plus" ? 1 : -1);
        if (settings_->fpsLimit != before) {
            events_->applyDisplaySettings = true;
            events_->saveSettings = true;
        }
    } else if (action == "show-fps") {
        settings_->showFps = !settings_->showFps;
        events_->saveSettings = true;
    } else if (action == "fullscreen") {
        settings_->fullscreen = !settings_->fullscreen;
        events_->toggleFullscreen = true;
        events_->saveSettings = true;
    } else if (action == "dim-minus" || action == "dim-plus") {
        settings_->StepBackgroundDim(action=="dim-plus" ? 1 : -1);
        events_->saveSettings=true;
    } else if (action == "volume-minus" || action == "volume-plus" ||
               action == "hitsound-minus" || action == "hitsound-plus" ||
               action == "metronome-minus" || action == "metronome-plus") {
        float& gain=action.find("hitsound-")==0 ? settings_->hitSoundVolume :
            action.find("metronome-")==0 ? settings_->metronomeVolume : settings_->volume;
        GameSettings::StepAudioVolume(gain,action.find("-plus")!=std::string::npos ? 1 : -1);
        events_->saveSettings = true;
    } else if (action=="offset-profile") {
        settings_->CycleAudioOffsetProfile();
        events_->saveSettings=true;
    } else if (action == "edit-offset") {
        ui_->editingGlobalOffset = true;
        ui_->globalOffsetBuffer=std::to_string(settings_->AudioOffsetMs());
        ui_->notice = "TYPE OFFSET MS, ENTER SAVE, ESC CANCEL";
        ui_->noticeError = false;
    } else if (action == "calibrate") {
        ui_->calibrationOpen = true;
        ui_->calibrationExpired = false;
        ui_->calibration.Start();
        events_->calibrationStart = true;
    }
}
} // namespace locus::app
