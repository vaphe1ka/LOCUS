#include "app/menu_ui.h"

namespace locus::app {

Rectangle LibrarySongRow(int row) {
    return {395.0f, 154.0f + 39.0f * row, 538.0f, 35.0f};
}
Rectangle LibraryChartRow(int row) {
    return {414.0f, 154.0f + 39.0f * row, 519.0f, 35.0f};
}
Rectangle LibraryRefreshButton() { return {758, 480, 174, 37}; }
Rectangle LibraryModsButton() { return {578,480,170,37}; }
Rectangle LibraryRateSlider(int index) { return {410,142.0f+index*43,270,24}; }
Rectangle LibraryModsClose() { return {634,76,90,30}; }
Rectangle LibraryModsReset() { return {634,426,90,30}; }
Rectangle LibraryBackButton() { return {14, 9, 100, 39}; }
Rectangle LibrarySearchField() { return {395, 109, 538, 35}; }
Rectangle LibraryResultRow(int row) {
    return {27.0f, 268.0f + 36.0f * row, 322.0f, 32.0f};
}
Rectangle LibraryResultPrevButton() { return {278, 240, 32, 25}; }
Rectangle LibraryResultNextButton() { return {315, 240, 32, 25}; }
Rectangle LibraryModButton(int index) {
    if (index<2) return {237,138.0f+43*index,158,32};
    const int i=index-2;
    return {237.0f+(i%2)*248,225.0f+(i/2)*38,238,32};
}
Rectangle LibraryEditButton() { return {398,480,170,37}; }
Rectangle SettingsBindingButton(int row) {
    return {737.0f, 217.0f + 37.0f * row, 165.0f, 31.0f};
}
Rectangle SettingsBindingGroupButton(int group) {
    return {504.0f + group * 132.0f, 180.0f, 124.0f, 29.0f};
}
Rectangle SettingsBindingsPreviousButton() { return {642, 445, 100, 28}; }
Rectangle SettingsBindingsNextButton() { return {800, 445, 100, 28}; }

int SettingsBindingCount(int group) noexcept {
    return group == 0 ? kGameActionCount
         : group == 1 ? kNavigationShortcutCount
         : group == 2 ? kShortcutActionCount - kNavigationShortcutCount : 0;
}
int SettingsBindingIndex(const SettingsUi& ui, int visibleRow) noexcept {
    if (visibleRow < 0 || visibleRow >= kVisibleSettingBindings ||
        ui.firstBinding + visibleRow >= SettingsBindingCount(ui.bindingGroup))
        return -1;
    const int index = ui.firstBinding + visibleRow;
    return ui.bindingGroup == 0 ? index
         : ui.bindingGroup == 1 ? kGameActionCount + index
         : kGameActionCount + kNavigationShortcutCount + index;
}
Rectangle SettingsGameTab() { return {251, 158, 190, 34}; } // AUDIO
Rectangle SettingsDisplayTab() { return {71, 158, 170, 34}; }
Rectangle SettingsOffsetField() { return {78, 415, 135, 40}; }
Rectangle SettingsCalibrateButton() { return {230, 415, 188, 40}; }
Rectangle SettingsCalibrationApplyButton() { return {273, 387, 171, 44}; }
Rectangle SettingsCalibrationRetryButton() { return {454, 387, 145, 44}; }
Rectangle SettingsCalibrationCancelButton() { return {609, 387, 137, 44}; }
Rectangle SettingsVolumeMinus() { return {300, 210, 43, 35}; }
Rectangle SettingsVolumePlus() { return {354, 210, 43, 35}; }
Rectangle SettingsHitSoundMinus() { return {300, 258, 43, 35}; }
Rectangle SettingsHitSoundPlus() { return {354, 258, 43, 35}; }
Rectangle SettingsMetronomeMinus() { return {300, 306, 43, 35}; }
Rectangle SettingsMetronomePlus() { return {354, 306, 43, 35}; }
Rectangle SettingsFlashButton() { return {297, 303, 100, 35}; }
Rectangle SettingsVsyncButton() { return {297, 211, 100, 36}; }
Rectangle SettingsFpsMinus() { return {301, 286, 43, 35}; }
Rectangle SettingsFpsPlus() { return {354, 286, 43, 35}; }
Rectangle SettingsShowFpsButton() { return {297, 355, 100, 36}; }
Rectangle SettingsFullscreenButton() { return {297, 410, 100, 30}; }
Rectangle SettingsDimMinus() { return {301, 451, 43, 30}; }
Rectangle SettingsDimPlus() { return {354, 451, 43, 30}; }
Rectangle MenuBackButton() { return {794, 78, 110, 37}; }

} // namespace locus::app
