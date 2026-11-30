#pragma once
#include "app/menu_controller.h"

namespace locus::app {

// Exclusive Settings keyboard input, independent of RmlUi events and
// virtual menu rectangles. Captured direction timestamps remain in FrameInput.
struct SettingsKeyboardInput {
    bool escape=false,enter=false,backspace=false,rightClick=false;
    KeyChord binding{};
    std::string text;
};

bool SettingsOwnsKeyboard(const SettingsUi& ui) noexcept;
SettingsKeyboardInput PollSettingsKeyboard(const SettingsUi& ui);
MenuEvents ApplySettingsKeyboard(FrameInput& input,GameSettings& settings,
    SettingsUi& ui,const SettingsKeyboardInput& keyboard);

} // namespace locus::app
