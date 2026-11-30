#include "app/menu_controller.h"

#include "app/viewport.h"
#include "core/utf8.h"
#include "raylib.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <stdexcept>

namespace locus::app {


MenuEvents HandleMenuInput(const AppState& state, FrameInput& input,
                           const locus::app::SongLibrary& library,
                           locus::app::SongSelectUi& libraryUi,
                           locus::app::GameSettings& settings,
                           locus::app::SettingsUi& settingsUi,
                           locus::app::Skin& draftSkin,
                           locus::app::SkinUi& skinUi,
                           HomeMenuUi& homeUi, double now, bool nativeSettings) {
    MenuEvents events;
    const bool mouseClick = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    const auto transform = locus::app::ViewportTransform::Menu(
        GetScreenWidth(), GetScreenHeight());
    const bool validMouse = transform.scale > 0.0f;
    const Vector2 mouse = transform.ToVirtual(GetMousePosition());

    if (state.screen != Screen::Home && homeUi.active)
        homeUi.Reset();
    if (state.screen == Screen::Home) {
        HomeMenuInput homeInput{};
        homeInput.pointer = mouse;
        homeInput.pointerValid = validMouse;
        homeInput.pointerDown = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
        homeInput.pointerPressed = mouseClick;
        homeInput.tabPressed = IsKeyPressed(KEY_TAB);
        homeInput.backwards = IsKeyDown(KEY_LEFT_SHIFT) ||
                              IsKeyDown(KEY_RIGHT_SHIFT);
        homeInput.keyboardActivate = IsKeyPressed(KEY_ENTER) ||
            IsKeyPressed(KEY_KP_ENTER) || IsKeyPressed(KEY_SPACE);
        const int action = homeUi.Update(homeInput, now);
        // Enter without focused navigation keeps the existing Play shortcut.
        // With a focused button Enter/Space belongs to that button.
        if (homeInput.keyboardActivate && homeUi.focus.Focused() >= 0)
            input.startPressed = false;
        switch (action) {
            case 0: input.requestedScreen = Screen::SongSelect; break;
            case 1: input.requestedScreen = Screen::Editor; break;
            case 2: input.requestedScreen = Screen::Skin; break;
            case 3: input.requestedScreen = Screen::Settings; break;
            case 4: input.closeRequested = true; break;
            case 5: input.requestedScreen = Screen::Profile; break;
            case kHomeAccountAction: events.accountAction = homeUi.account.action; break;
            default: break;
        }
        return events;
    }

    if (state.screen == Screen::Profile) {
        const bool prev=IsKeyPressed(KEY_LEFT) ||
            (mouseClick && validMouse && CheckCollisionPointRec(mouse,ProfilePageButton(false)));
        const bool next=IsKeyPressed(KEY_RIGHT) ||
            (mouseClick && validMouse && CheckCollisionPointRec(mouse,ProfilePageButton(true)));
        homeUi.profile.StepPage(static_cast<int>(next)-static_cast<int>(prev));
        return events;
    }
    if (state.screen == Screen::Skin) {
        if (!skinUi.pendingDeleteProfile.empty()) {
            // Modal owns input until explicitly confirmed or canceled.
            SuppressGlobalMenuShortcuts(input);
            const bool confirm = IsKeyPressed(KEY_Y) ||
                (mouseClick && validMouse &&
                 CheckCollisionPointRec(mouse, SkinDeleteConfirmRect()));
            const bool cancel = IsKeyPressed(KEY_N) || IsKeyPressed(KEY_ESCAPE) ||
                (mouseClick && validMouse &&
                 CheckCollisionPointRec(mouse, SkinDeleteCancelRect()));
            if (confirm) events.skinCommand = SkinCommand::DeleteProfile;
            else if (cancel) {
                skinUi.pendingDeleteProfile.clear();
                skinUi.notice = "SKIN DELETION CANCELED";
                skinUi.noticeError = false;
            }
            return events;
        }
        if (locus::app::SkinMenuEditingText(skinUi)) {
            // Enter and Escape belong to the field, not the menu navigation.
            // Clicking away attempts a commit; invalid numbers keep focus.
            SuppressGlobalMenuShortcuts(input);
            if (mouseClick && validMouse) {
                if (!locus::app::FinishSkinTextInput(draftSkin, skinUi, true))
                    return events;
            } else {
                locus::app::HandleSkinTextInput(draftSkin, skinUi);
                return events;
            }
        }
        if (validMouse) {
            locus::app::UpdateSkinSliderDrag(
                mouse, IsMouseButtonDown(MOUSE_BUTTON_LEFT), draftSkin, skinUi);
            if (skinUi.page == 3) {
                const float wheel = GetMouseWheelMove();
                const int maximum = std::max(
                    0, static_cast<int>(skinUi.profiles.size()) - 5);
                if (wheel != 0.0f)
                    skinUi.profileOffset = std::clamp(
                        skinUi.profileOffset + (wheel > 0.0f ? -1 : 1),
                        0, maximum);
            }
        }
        if (const auto command = SkinFileShortcut(input); command != SkinCommand::None) {
            events.skinCommand = command;
            SuppressGlobalMenuShortcuts(input);
            return events;
        }
    }
    if (state.screen == Screen::Settings && settingsUi.calibrationOpen) {
        // An active gameplay direction key may ALSO be a menu shortcut
        // (for instance K is used in both default contexts). Suppress all
        // global actions while measuring, preserving only its captured tap.
        const auto directionPressed = input.arrowPressed;
        const auto directionAt = input.arrowCapturedAt;
        const bool nativeClose = input.closeRequested;
        input = FrameInput{};
        input.closeRequested = nativeClose; // OS close still shows quit dialog.
        const auto hit = [&](Rectangle rect) {
            // RmlUi owns modal clicks, the legacy virtual hitboxes do not.
            return !nativeSettings && mouseClick && validMouse &&
                CheckCollisionPointRec(mouse, rect);
        };
        if (IsKeyPressed(KEY_ESCAPE) ||
            hit(SettingsCalibrationCancelButton())) {
            settingsUi.calibrationOpen = false;
            events.calibrationStop = true;
        } else if (hit(SettingsCalibrationRetryButton())) {
            settingsUi.calibration.Start();
            settingsUi.calibrationExpired = false;
            events.calibrationStart = true;
        } else if (settingsUi.calibration.Reliable() &&
                   hit(SettingsCalibrationApplyButton())) {
            settings.globalOffsetMs = settingsUi.calibration.SuggestedMs();
            settingsUi.calibrationOpen = false;
            events.calibrationStop = true;
            events.saveSettings = true;
            settingsUi.notice = "GLOBAL OFFSET CALIBRATED: " +
                std::to_string(settings.globalOffsetMs) + " MS";
            settingsUi.noticeError = false;
        } else if (!settingsUi.calibration.Complete() &&
                   !settingsUi.calibrationExpired) {
            // Only the currently configured gameplay D/F/J/K equivalents.
            // The physical event timestamp is captured in PollInput before
            // menu processing, so click/hit timing is not frame-delay biased.
            for (int direction = 0; direction < 4; ++direction) {
                if (!directionPressed[static_cast<std::size_t>(direction)])
                    continue;
                events.calibrationTap = true;
                events.calibrationTapAt =
                    directionAt[static_cast<std::size_t>(direction)];
                break;
            }
        }
        return events;
    }

    if (state.screen == Screen::Settings && settingsUi.editingGlobalOffset) {
        // Exclusive text input cannot emit any navigation/editor shortcuts.
        const bool nativeClose = input.closeRequested;
        input = FrameInput{};
        input.closeRequested = nativeClose;
        if (IsKeyPressed(KEY_ESCAPE)) {
            settingsUi.editingGlobalOffset = false;
            settingsUi.notice = "OFFSET EDIT CANCELED";
            settingsUi.noticeError = false;
        } else if (IsKeyPressed(KEY_ENTER) ||
                   IsKeyPressed(KEY_KP_ENTER)) {
            try {
                std::size_t read = 0;
                const int value = std::stoi(settingsUi.globalOffsetBuffer,
                                            &read);
                if (read != settingsUi.globalOffsetBuffer.size() ||
                    value < -GameSettings::kGlobalOffsetLimitMs ||
                    value > GameSettings::kGlobalOffsetLimitMs)
                    throw std::out_of_range("offset outside limits");
                settings.globalOffsetMs = value;
                settingsUi.editingGlobalOffset = false;
                settingsUi.notice = "GLOBAL OFFSET: " +
                    std::to_string(value) + " MS";
                settingsUi.noticeError = false;
                events.saveSettings = true;
            } catch (const std::exception&) {
                settingsUi.notice = "ENTER -1000 .. +1000 MS / ESC CANCEL";
                settingsUi.noticeError = true;
            }
        } else if (IsKeyPressed(KEY_BACKSPACE)) {
            if (!settingsUi.globalOffsetBuffer.empty())
                settingsUi.globalOffsetBuffer.pop_back();
        } else {
            int codepoint = 0;
            while ((codepoint = GetCharPressed()) != 0) {
                const char symbol = static_cast<char>(codepoint);
                if (settingsUi.globalOffsetBuffer.size() >= 6) continue;
                if (symbol >= '0' && symbol <= '9')
                    settingsUi.globalOffsetBuffer.push_back(symbol);
                else if ((symbol == '-' || symbol == '+') &&
                         settingsUi.globalOffsetBuffer.empty())
                    settingsUi.globalOffsetBuffer.push_back(symbol);
            }
        }
        return events;
    }

    if (state.screen == Screen::Settings && settingsUi.capturing >= 0) {
        // Suppress all shortcuts derived from the captured key; preserve
        // only the OS close request, which has its own confirmation flow.
        const bool nativeClose = input.closeRequested;
        input = FrameInput{};
        input.closeRequested = nativeClose;
        const int index = settingsUi.capturing;
        const bool escBindable = index == static_cast<int>(GameAction::Pause) ||
            index == kGameActionCount + static_cast<int>(ShortcutAction::Back);
        if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) ||
            (!escBindable && IsKeyPressed(KEY_ESCAPE))) {
            settingsUi.capturing = -1;
            settingsUi.notice = "KEY BINDING CANCELED";
            settingsUi.noticeError = false;
        } else {
            const int key = GetKeyPressed();
            if (key != KEY_NULL) {
                const bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) ||
                                  IsKeyDown(KEY_RIGHT_CONTROL);
                const bool shift = IsKeyDown(KEY_LEFT_SHIFT) ||
                                   IsKeyDown(KEY_RIGHT_SHIFT);
                // Ignore modifier key-down until the real key is captured.
                if (key == KEY_LEFT_CONTROL || key == KEY_RIGHT_CONTROL ||
                    key == KEY_LEFT_SHIFT || key == KEY_RIGHT_SHIFT ||
                    key == KEY_LEFT_ALT || key == KEY_RIGHT_ALT) return events;
                std::string error;
                const bool saved = index < kGameActionCount
                    ? settings.Rebind(static_cast<GameAction>(index), key, error)
                    : settings.RebindShortcut(
                        static_cast<ShortcutAction>(index - kGameActionCount),
                        {key, ctrl, shift}, error);
                if (saved) {
                    settingsUi.notice = "KEY BINDING SAVED";
                    settingsUi.noticeError = false;
                    events.saveSettings = true;
                    settingsUi.capturing = -1;
                } else {
                    settingsUi.notice = error;
                    settingsUi.noticeError = true;
                }
            }
        }
        return events;
    }

    if (state.screen == Screen::Settings && !nativeSettings) {
        const float wheel = GetMouseWheelMove();
        if (wheel != 0.0f) {
            settingsUi.firstBinding = std::clamp(
                settingsUi.firstBinding + (wheel > 0.0f ? -1 : 1),
                0, std::max(0, SettingsBindingCount(settingsUi.bindingGroup) -
                              kVisibleSettingBindings));
        }
    }

    if (state.screen == Screen::SongSelect) {
        if (libraryUi.modsOpen) {
            const bool close=input.backPressed || input.cancelLibrarySearch || (mouseClick && validMouse && CheckCollisionPointRec(mouse,LibraryModsClose()));
            SuppressGlobalMenuShortcuts(input);
            input.backPressed=false;
            if (close) { libraryUi.modsOpen=false; libraryUi.modSliderDrag=-1; return events; }
            if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) libraryUi.modSliderDrag=-1;
            if (mouseClick && validMouse) {
                for (int i=0;i<2;++i) if (CheckCollisionPointRec(mouse,LibraryRateSlider(i))) libraryUi.modSliderDrag=i;
                if (CheckCollisionPointRec(mouse,LibraryModsReset())) libraryUi.mods={};
                for (int i=0;i<2;++i) if (CheckCollisionPointRec(mouse,LibraryModButton(i))) libraryUi.mods.Toggle(i==0?core::RateMod::HalfTime:core::RateMod::DoubleTime);
                for (std::size_t i=0;i<core::kPlayModDefinitions.size();++i)
                    if (CheckCollisionPointRec(mouse,LibraryModButton(static_cast<int>(i)+2))) libraryUi.ToggleMod(core::kPlayModDefinitions[i].mod);
            }
            if (libraryUi.modSliderDrag>=0) {
                const int i=libraryUi.modSliderDrag;
                const auto rect=LibraryRateSlider(i);
                const int percent=static_cast<int>(std::lround(49*std::clamp((mouse.x-rect.x)/rect.width,0.0f,1.0f)));
                if (i==0) libraryUi.mods.halfTimePercent=50+percent; else libraryUi.mods.doubleTimePercent=101+percent;
            }
            return events;
        }
        // Search owns keystrokes while focused: E must not edit, Enter must
        // not launch PLAY and Escape must not leave the song browser.
        const bool searchClicked = mouseClick && validMouse &&
            CheckCollisionPointRec(mouse, LibrarySearchField());
        if (searchClicked) {
            libraryUi.editingSearch = true;
            SuppressGlobalMenuShortcuts(input);
            return events;
        }
        if (libraryUi.editingSearch) {
            if (mouseClick) {
                libraryUi.editingSearch = false; // Continue same click.
            } else {
                const bool finishSearch = input.cancelLibrarySearch || input.startPressed;
                SuppressGlobalMenuShortcuts(input);
                if (finishSearch) {
                    libraryUi.editingSearch = false;
                } else {
                    if (IsKeyPressed(KEY_BACKSPACE)) {
                        core::utf8::PopBack(libraryUi.search);
                        libraryUi.treeScroll = 0;
                    }
                    int codepoint = 0;
                    while ((codepoint = GetCharPressed()) != 0) {
                        int length = 0;
                        const char* text = CodepointToUTF8(codepoint, &length);
                        if (text && length > 0 &&
                            core::utf8::AppendLimited(libraryUi.search,
                                std::string_view(text, static_cast<std::size_t>(length)),
                                64, 256)) {
                            libraryUi.treeScroll = 0;
                        }
                    }
                }
                return events;
            }
        }
        if (input.libraryTreeDelta) libraryUi.MoveTree(input.libraryTreeDelta,library);
        if (input.libraryChartDelta) libraryUi.MoveChart(input.libraryChartDelta,library);
        if (input.refreshLibraryPressed) events.refresh = true;
        const float wheel = GetMouseWheelMove();
        if (wheel != 0.0f && validMouse) {
            if (CheckCollisionPointRec(mouse, {382, 65, 564, 461})) {
                libraryUi.ScrollTree(wheel > 0.0f ? -1 : 1, library);
            } else if (CheckCollisionPointRec(mouse, {23, 235, 333, 280})) {
                const int maxScroll = std::max(0,
                    static_cast<int>(libraryUi.results.size()) -
                    kLibraryResultVisibleRows);
                libraryUi.resultScroll = std::clamp(
                    libraryUi.resultScroll + (wheel > 0.0f ? -1 : 1),
                    0, maxScroll);
            }
        }
        if (input.openEditorPressed) events.editSelected = true;
        else if (input.startPressed) events.playSelected = true;
        input.startPressed = false;
        input.openEditorPressed = false;
        input.refreshLibraryPressed = false;
    }

    // Native Settings reuses only capture/calibration/offset keyboard rules;
    // physical-pixel RmlUi exclusively handles mouse and scrolling.
    if (nativeSettings || !mouseClick || !validMouse) return events;
    const auto hit = [&](Rectangle area) {
        return CheckCollisionPointRec(mouse, area);
    };

    if (state.screen == Screen::SongSelect) {
        if (hit(LibraryModsButton())) { libraryUi.modsOpen=true; return events; }
        if (hit(LibraryRefreshButton())) { events.refresh=true; return events; }
        if (hit(locus::app::LibraryEditButton())) { events.editSelected=true; return events; }
        const int historySize = static_cast<int>(libraryUi.results.size());
        const int maxHistoryScroll =
            std::max(0, historySize - kLibraryResultVisibleRows);
        if (hit(LibraryResultPrevButton()) && maxHistoryScroll > 0) {
            libraryUi.resultScroll = std::max(0, libraryUi.resultScroll - 1);
            return events;
        }
        if (hit(LibraryResultNextButton()) && maxHistoryScroll > 0) {
            libraryUi.resultScroll = std::min(
                maxHistoryScroll, libraryUi.resultScroll + 1);
            return events;
        }
        for (int row = 0; row < kLibraryResultVisibleRows; ++row) {
            const int index = libraryUi.resultScroll + row;
            if (index >= historySize) break;
            if (!hit(LibraryResultRow(row))) continue;
            events.viewResultIndex = index;
            return events;
        }
        // Songs and their nested difficulties form one vertically scrollable
        // tree. Hit-test the same flattened row identity used for rendering.
        const auto& rows = locus::app::LibraryTreeRows(library, libraryUi);
        for (int row = 0; row < locus::app::kLibraryTreeVisibleRows; ++row) {
            const int index = libraryUi.treeScroll + row;
            if (index >= static_cast<int>(rows.size())) break;
            const auto entry = rows[static_cast<std::size_t>(index)];
            const Rectangle bounds = entry.chart >= 0
                ? locus::app::LibraryChartRow(row)
                : locus::app::LibrarySongRow(row);
            if (!hit(bounds)) continue;
            if (entry.chart < 0) { libraryUi.SelectSong(entry.song, library); libraryUi.treeChartFocused=false; }
            else {
                if (libraryUi.selectedSong==entry.song && libraryUi.selectedChart==entry.chart && libraryUi.treeChartFocused) { events.playSelected=true; return events; }
                if (libraryUi.selectedSong != entry.song)
                    libraryUi.SelectSong(entry.song, library);
                libraryUi.SelectChart(entry.chart, library);
                libraryUi.treeChartFocused=true;
            }
            break;
        }
    } else if (state.screen == Screen::Skin) {
        events.skinCommand = locus::app::SkinMenuClick(mouse, draftSkin, skinUi);
    } else if (state.screen == Screen::Settings) {
        for (int group = 0; group < 3; ++group) {
            if (!hit(SettingsBindingGroupButton(group))) continue;
            settingsUi.bindingGroup = group;
            settingsUi.firstBinding = 0;
            return events;
        }
        const int limit = std::max(0, SettingsBindingCount(settingsUi.bindingGroup) -
                                      kVisibleSettingBindings);
        if (hit(SettingsBindingsPreviousButton())) {
            settingsUi.firstBinding = std::max(
                0, settingsUi.firstBinding - kVisibleSettingBindings);
            return events;
        }
        if (hit(SettingsBindingsNextButton())) {
            settingsUi.firstBinding = std::min(
                limit, settingsUi.firstBinding + kVisibleSettingBindings);
            return events;
        }
        for (int row = 0; row < kVisibleSettingBindings; ++row) {
            const int index = SettingsBindingIndex(settingsUi, row);
            if (index < 0 || !hit(SettingsBindingButton(row))) continue;
            settingsUi.capturing = index;
            settingsUi.notice = "PRESS KEY (+CTRL/SHIFT) / RIGHT-CLICK CANCEL";
            settingsUi.noticeError = false;
            return events;
        }
        // Pages use the same hitboxes as the draw code and share persistent
        // bindings on the right. A page switch does not edit settings.
        if (hit(SettingsGameTab())) {
            settingsUi.page = SettingsPage::Game;
            return events;
        }
        if (hit(SettingsDisplayTab())) {
            settingsUi.page = SettingsPage::Display;
            return events;
        }

        if (settingsUi.page == SettingsPage::Game) {
            if (hit(SettingsOffsetField())) {
                settingsUi.editingGlobalOffset = true;
                settingsUi.globalOffsetBuffer =
                    std::to_string(settings.globalOffsetMs);
                settingsUi.notice = "TYPE OFFSET MS, ENTER SAVE, ESC CANCEL";
                settingsUi.noticeError = false;
                return events;
            }
            if (hit(SettingsCalibrateButton())) {
                settingsUi.calibrationOpen = true;
                settingsUi.calibrationExpired = false;
                settingsUi.calibration.Start();
                events.calibrationStart = true;
                return events;
            }
            const auto changeVolume = [&](float& gain,int delta) {
                GameSettings::StepAudioVolume(gain,delta);
                events.saveSettings = true;
            };
            if (hit(SettingsVolumeMinus())) changeVolume(settings.volume,-1);
            else if (hit(SettingsVolumePlus())) changeVolume(settings.volume,1);
            else if (hit(SettingsHitSoundMinus())) changeVolume(settings.hitSoundVolume,-1);
            else if (hit(SettingsHitSoundPlus())) changeVolume(settings.hitSoundVolume,1);
            else if (hit(SettingsMetronomeMinus())) changeVolume(settings.metronomeVolume,-1);
            else if (hit(SettingsMetronomePlus())) changeVolume(settings.metronomeVolume,1);
        } else {
            if (hit(SettingsVsyncButton())) {
                settings.vsync = !settings.vsync;
                events.applyDisplaySettings = true;
                events.saveSettings = true;
            } else if (hit(SettingsFpsMinus()) || hit(SettingsFpsPlus())) {
                const int previous = settings.fpsLimit;
                settings.StepFpsLimit(hit(SettingsFpsPlus()) ? 1 : -1);
                if (settings.fpsLimit != previous) {
                    events.applyDisplaySettings = true;
                    events.saveSettings = true;
                }
            } else if (hit(SettingsShowFpsButton())) {
                settings.showFps = !settings.showFps;
                events.saveSettings = true;
            } else if (hit(SettingsDimMinus()) || hit(SettingsDimPlus())) {
                settings.StepBackgroundDim(hit(SettingsDimPlus()) ? 1 : -1);
                events.saveSettings=true;
            } else if (hit(SettingsFullscreenButton())) {
                settings.fullscreen = !settings.fullscreen;
                events.toggleFullscreen = true;
                events.saveSettings = true;
            }
        }
    }
    return events;
}

// 3. Render: display the selected state; never choose or modify it here.

} // namespace locus::app
