#pragma once

#include "app/game_settings.h"
#include "app/home_menu.h"
#include "app/home_brand_assets.h"
#include "app/global_offset_calibrator.h"
#include "app/library_selection.h"
#include "raylib.h"

#include <string>
#include <cstdint>
#include <limits>
#include <vector>

namespace locus::app {

enum class SettingsPage { Game, Display };

struct SettingsUi {
    SettingsPage page = SettingsPage::Display;
    int bindingGroup = 0; // 0=PLAY, 1=MENUS/LISTEN, 2=EDITOR.
    int capturing = -1; // Global index: 0..gameplay + shortcut actions.
    bool editingGlobalOffset = false;
    std::string globalOffsetBuffer;
    bool calibrationOpen = false;
    bool calibrationExpired = false;
    GlobalOffsetCalibrator calibration;
    std::string notice;
    bool noticeError = false;
};
inline int SettingsBindingCount(int group) noexcept {
    return group==0 ? kGameActionCount
        : group==1 ? kNavigationShortcutCount
        : group==2 ? kShortcutActionCount-kNavigationShortcutCount : 0;
}

} // namespace locus::app
