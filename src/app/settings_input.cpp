#include "app/settings_input.h"

#include <stdexcept>

namespace locus::app {
namespace {
bool Modifier(int key) noexcept {
    return key==KEY_LEFT_CONTROL || key==KEY_RIGHT_CONTROL ||
        key==KEY_LEFT_SHIFT || key==KEY_RIGHT_SHIFT ||
        key==KEY_LEFT_ALT || key==KEY_RIGHT_ALT;
}
void ClearForExclusiveInput(FrameInput& input) {
    const bool nativeClose=input.closeRequested;
    input=FrameInput{};
    input.closeRequested=nativeClose;
}
}

bool SettingsOwnsKeyboard(const SettingsUi& ui) noexcept {
    return ui.calibrationOpen || ui.editingGlobalOffset || ui.capturing>=0;
}

SettingsKeyboardInput PollSettingsKeyboard(const SettingsUi& ui) {
    SettingsKeyboardInput result;
    if (!SettingsOwnsKeyboard(ui)) return result;
    result.escape=IsKeyPressed(KEY_ESCAPE);
    if (ui.calibrationOpen) return result;
    if (ui.editingGlobalOffset) {
        result.enter=IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER);
        result.backspace=IsKeyPressed(KEY_BACKSPACE);
        if (!result.escape && !result.enter && !result.backspace) {
            int cp=0;
            while ((cp=GetCharPressed())!=0)
                if ((cp>='0' && cp<='9') || cp=='-' || cp=='+') {
                    if (result.text.size()<6) result.text.push_back(static_cast<char>(cp));
                }
        }
        return result;
    }
    result.rightClick=IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
    result.binding={GetKeyPressed(),
        IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL),
        IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)};
    return result;
}

MenuEvents ApplySettingsKeyboard(FrameInput& input,GameSettings& settings,
    SettingsUi& ui,const SettingsKeyboardInput& keyboard) {
    MenuEvents events;
    if (!SettingsOwnsKeyboard(ui)) return events;
    if (ui.calibrationOpen) {
        // Preserve the original gameplay-direction timestamp before
        // suppressing shortcuts. All modal buttons belong to NativeSettingsUi.
        const auto pressed=input.arrowPressed;
        const auto captured=input.arrowCapturedAt;
        ClearForExclusiveInput(input);
        if (keyboard.escape) {
            ui.calibrationOpen=false;
            events.calibrationStop=true;
        } else if (!ui.calibration.Complete() && !ui.calibrationExpired) {
            for (std::size_t direction=0;direction<pressed.size();++direction) {
                if (!pressed[direction]) continue;
                events.calibrationTap=true;
                events.calibrationTapAt=captured[direction];
                break;
            }
        }
        return events;
    }

    ClearForExclusiveInput(input);
    if (ui.editingGlobalOffset) {
        if (keyboard.escape) {
            ui.editingGlobalOffset=false;
            ui.notice="OFFSET EDIT CANCELED";
            ui.noticeError=false;
        } else if (keyboard.enter) {
            try {
                std::size_t read=0;
                const int value=std::stoi(ui.globalOffsetBuffer,&read);
                if (read!=ui.globalOffsetBuffer.size() ||
                    value < -GameSettings::kGlobalOffsetLimitMs ||
                    value > GameSettings::kGlobalOffsetLimitMs)
                    throw std::out_of_range("offset outside limits");
                if(!settings.SetAudioOffsetMs(value)) {
                    ui.notice="CANNOT SAVE ANOTHER AUDIO OFFSET PROFILE";
                    ui.noticeError=true;
                    return events;
                }
                ui.editingGlobalOffset=false;
                ui.notice="AUDIO OFFSET: "+std::to_string(value)+" MS";
                ui.noticeError=false;
                events.saveSettings=true;
            } catch (const std::exception&) {
                ui.notice="ENTER -1000 .. +1000 MS / ESC CANCEL";
                ui.noticeError=true;
            }
        } else if (keyboard.backspace) {
            if (!ui.globalOffsetBuffer.empty()) ui.globalOffsetBuffer.pop_back();
        } else {
            for (char symbol:keyboard.text) {
                if (ui.globalOffsetBuffer.size()>=6) break;
                if ((symbol>='0' && symbol<='9') ||
                    ((symbol=='-' || symbol=='+') && ui.globalOffsetBuffer.empty()))
                    ui.globalOffsetBuffer.push_back(symbol);
            }
        }
        return events;
    }

    const int index=ui.capturing;
    const bool escBindable=index==static_cast<int>(GameAction::Pause) ||
        index==kGameActionCount+static_cast<int>(ShortcutAction::Back);
    if (keyboard.rightClick || (!escBindable && keyboard.escape)) {
        ui.capturing=-1;
        ui.notice="KEY BINDING CANCELED";
        ui.noticeError=false;
    } else if (keyboard.binding.key!=KEY_NULL && !Modifier(keyboard.binding.key)) {
        std::string error;
        const bool saved=index<kGameActionCount
            ? settings.Rebind(static_cast<GameAction>(index),keyboard.binding.key,error)
            : settings.RebindShortcut(static_cast<ShortcutAction>(index-kGameActionCount),
                keyboard.binding,error);
        if (saved) {
            ui.notice="KEY BINDING SAVED";
            ui.noticeError=false;
            events.saveSettings=true;
            ui.capturing=-1;
        } else {
            ui.notice=error;
            ui.noticeError=true;
        }
    }
    return events;
}

} // namespace locus::app
