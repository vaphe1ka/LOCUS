#include "app/menu_ui.h"
#include "app/result_rank_color.h"
#include "core/chart_difficulty.h"
#include "core/utf8.h"
#include "app/ui_button.h"
#include "app/ui_widgets.h"
#include "app/ui_text.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <string>

namespace locus::app {
namespace {

const Color kText = ApprovedUiTheme().foreground;
const Color kMuted = ApprovedUiTheme().secondaryText;
const Color kMint = ApprovedUiTheme().softBlue;
const Color kViolet = ApprovedUiTheme().rose;
const Color kGold = UiMix(ApprovedUiTheme().softBlue,
                          ApprovedUiTheme().rose, 0.45f);

void Label(Font font, const std::string& str, float x, float y,
           float size, Color color = kText) {
    DrawTextEx(font, str.c_str(), {x, y}, size, 1.0f, color);
}

std::string Clip(const std::string& input, std::size_t length = 34) {
    return core::utf8::Truncate(input, length);
}

void Button(Font font, Rectangle area, const std::string& label,
            Color accent, bool selected = false) {
    DrawUiButton(font, area, label.c_str(), MenuButtonStyle(accent), selected);
}

} // namespace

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

void DrawMainMenu(Font font, const std::string& status,
                  const HomeMenuUi& ui, const HomeBrandAssets& brand,
                  double now) {
    const auto& theme = ApprovedUiTheme();
    brand.Draw(font);

    const char* labels[] = {"PLAY", "EDITOR", "SKINS", "SETTINGS", "EXIT",
        ui.profile.label.c_str(), ui.account.button.c_str()};
    constexpr UiButtonVariant variants[] = {
        UiButtonVariant::Rose, UiButtonVariant::Blue,
        UiButtonVariant::Cool, UiButtonVariant::Warm,
        UiButtonVariant::Quiet, UiButtonVariant::Quiet, UiButtonVariant::Quiet
    };
    for (int i = 0; i < kHomeMenuActionCount; ++i) {
        if (i == kHomeAccountAction && !ui.account.visible) continue;
        const Rectangle bounds = HomeMenuButton(i);
        UiInteraction state{};
        state.focused = ui.focus.Focused() == i;
        state.disabled = !ui.ActionEnabled(i);
        DrawUiThemedButton(font, bounds, labels[i], variants[i],
                           state, ui.motion[static_cast<std::size_t>(i)].Frame(now),
                           theme, i >= 5 ? 13.0f : i == 4 ? 16.0f : 18.0f);
    }
    if (ui.account.visible) {
        const float width = MeasureTextEx(font, ui.account.status.c_str(), 12.0f, 1.0f).x;
        Label(font, ui.account.status, 936.0f - width, 56.0f, 12.0f, kMuted);
    }

    // Actual failure notices remain accessible.
    if (status.find("FAILED") != std::string::npos ||
        status.find("NOT SAVED") != std::string::npos ||
        status.find("UNAVAILABLE") != std::string::npos) {
        DrawUiToast(font, {77.0f, 465.0f, 700.0f, 42.0f},
                    status.c_str(), true, 1.0f, theme);
    }
}

void DrawPlayerProfile(Font font,const PlayerProfileView& view) {
    const auto& summary=view.snapshot.summary;
    Label(font,"LOCAL PROFILE",54,24,22,kViolet);
    if (view.state!=ProfileLoadState::Ready) {
        Label(font,view.label,54,104,18,kMuted); return;
    }
    Label(font,TextFormat("%.1f PP   /   %llu PLAYS   /   %.2f%% ACC",
        summary.totalPp,static_cast<unsigned long long>(summary.playCount),
        summary.weightedAccuracy),54,64,25,kText);
    Label(font,"BEST SCORES / "+std::to_string(summary.ratedDifficulties),54,116,16,kMuted);
    if (view.snapshot.bestScores.empty())
        Label(font,"No rated scores yet.",54,165,16,kMuted);
    for (std::size_t i=0;i<PlayerProfileView::kRows;++i) {
        const auto index=view.page*PlayerProfileView::kRows+i;
        if (index>=view.snapshot.bestScores.size()) break;
        const auto& row=view.snapshot.bestScores[index];
        const float y=145.0f+40.0f*static_cast<float>(i);
        DrawRectangleRounded({54,y,852,36},0.25f,6,Color{40,45,66,255});
        Label(font,std::to_string(index+1),66,y+9,14,kMuted);
        Label(font,Clip(row.result.songTitle+" / "+row.result.chartTitle,45),110,y+9,15,kText);
        Label(font,FormatRunMods(row.result),518,y+9,12,kMuted);
        Label(font,TextFormat("%.2f%%",row.result.grades.AccuracyPercent()),698,y+9,14,kMint);
        Label(font,TextFormat("%.1f PP",row.pp),810,y+9,14,kViolet);
    }
    if (view.page>0) Button(font,ProfilePageButton(false),"PREV",kViolet);
    if (view.page+1<view.PageCount()) Button(font,ProfilePageButton(true),"NEXT",kViolet);
    Label(font,std::to_string(view.page+1)+" / "+std::to_string(view.PageCount()),455,488,15,kMuted);
}

void DrawSongSelectMenu(Font font, const SongLibrary& library,
                        const SongSelectUi& ui) {
    // Nightbloom phase-one migration. Every clickable rectangle below is
    // shared with HandleMenuInput through menu_ui.h, not a visual-only mock.
    const auto& theme = ApprovedUiTheme();
    const Color faint = theme.secondaryText;
    const Color sky = theme.softBlue;
    const Color lilac = theme.rose;
    const Color pale = UiMix(sky, lilac, 0.4f);
    const Color line = UiOpacity(lilac, 0.25f);
    const auto fit = [&](const std::string& str, float x, float y,
                         float width, float size, Color color) {
        const std::string text = UiFitText(font, str, width, size);
        Label(font, text, x, y, size, color);
    };
    const auto panel = [&](Rectangle bounds) {
        DrawRectangleRounded(bounds, UiRoundness(bounds, 14.0f), 10,
                             Color{28, 33, 51, 225});
        DrawRectangleRoundedLinesEx(bounds, UiRoundness(bounds, 14.0f),
                                    10, 1.0f, UiOpacity(lilac, 0.28f));
    };
    const auto action = [&](Rectangle rect, const char* caption,
                            UiButtonVariant variant) {
        DrawUiThemedButton(font, rect, caption, variant);
    };

    // The selected Song Set background is painted full-window by RenderFrame.
    // Layout: 352px info/attempts left, 564px scrollable song tree right.
    panel({14, 65, 350, 461});
    panel({382, 65, 564, 461});

    const LibrarySong* song = ui.selectedSong > 0 &&
        ui.selectedSong <= static_cast<int>(library.Songs().size())
        ? &library.Songs()[static_cast<std::size_t>(ui.selectedSong - 1)]
        : nullptr;
    const LibraryChart* selected = ui.Selected(library);
    Label(font, "SONG SET", 28, 77, 11, lilac);
    fit(song ? song->title : "BUILT-IN DEMO",
        28, 89, 320, 16, theme.foreground);
    const std::string artistMapper = song
        ? (song->artist.empty() ? "UNKNOWN ARTIST" : song->artist) +
          (song->mapper.empty() ? std::string() : " / " + song->mapper)
        : "LOCUS";
    fit(artistMapper, 28, 108, 315, 12, sky);
    std::string songFacts = song
        ? TextFormat("%.2f BPM  |  %d CHARTS",
              song->bpm * ui.mods.RatePercent()/100.0, static_cast<int>(song->charts.size()))
        : TextFormat("%.2f BPM  |  1 CHART",120.0 * ui.mods.RatePercent()/100.0);
    if (song && !song->tags.empty())
        songFacts += "  |  " + song->tags.front();
    fit(songFacts, 28, 124, 320, 11, faint);
    DrawLine(28, 141, 350, 141, line);

    Label(font, ui.mods.RatePercent() == 100 ? std::string("DIFFICULTY") :
          std::string("DIFFICULTY / ") + core::FormatRateMod(ui.mods.RatePercent()),
          28, 148, 10, lilac);
    fit(selected ? selected->metadata.title : "ORIGINAL",
        28, 161, 246, 15, theme.foreground);
    const auto rating = ui.SelectedDifficulty(library);
    const auto score = rating.value_or(core::ChartDifficulty{});
    Label(font, rating ? TextFormat("* %.1f", score.overall) : "--", 270, 155, 22, sky);
    const int turns = selected
        ? static_cast<int>(selected->metadata.noteCount)
        : static_cast<int>(core::MakeDemoChart().turns.size());
    Label(font, TextFormat("%d TURNS", turns), 28, 180, 10, faint);

    // Six real difficulty metrics take only two lines; Results gets the
    // remaining ~165px instead of being squeezed below explanatory copy.
    if (rating) {
    Label(font, TextFormat("SPD %.1f   RHY %.1f   COORD %.1f",
          score.speed, score.rhythm, score.coordination),
          28, 195, 11, theme.foreground);
    Label(font, TextFormat("READ %.1f   STA %.1f   PEAK %.1f",
          score.reading, score.stamina, score.peak),
          28, 211, 11, faint);
    } else Label(font,"RATING UNAVAILABLE - RESCAN",28,232,12,faint);
    DrawLine(28, 232, 350, 232, line);

    Label(font, "RESULTS", 28, 245, 12, sky);
    Label(font, TextFormat("%d", static_cast<int>(ui.results.size())),
          116, 245, 12, lilac);
    const int total = static_cast<int>(ui.results.size());
    if (total > kLibraryResultVisibleRows) {
        action(LibraryResultPrevButton(), "^", UiButtonVariant::Quiet);
        action(LibraryResultNextButton(), "v", UiButtonVariant::Quiet);
    }
    if (total == 0) {
        Label(font, ui.resultsLoading ? "LOADING RESULTS..." :
                    "NO SAVED RESULTS", 28, 279, 13, faint);
    } else {
        for (int row = 0; row < kLibraryResultVisibleRows; ++row) {
            const int index = ui.resultScroll + row;
            if (index >= total) break;
            const RunResult& result = ui.results[static_cast<std::size_t>(index)];
            const Rectangle rect = LibraryResultRow(row);
            DrawRectangleRounded(rect, UiRoundness(rect, 8.0f), 8,
                                 Color{49, 54, 81, 238});
            DrawRectangleRoundedLinesEx(rect, UiRoundness(rect, 8.0f), 8,
                                        1.0f, line);
            const auto rank=core::RankForAccuracy(result.accuracyPercent,result.grades.Resolved());
            const char* name=core::ResultRankName(rank);
            const float width=MeasureTextEx(font,name,18.0f,1.0f).x;
            Label(font,name,rect.x+26-width*0.5f,rect.y+6,18,ResultRankColor(rank));
            Label(font,TextFormat("%.2f%%",result.accuracyPercent),
                  rect.x+52,rect.y+7,16,theme.foreground);
            const auto mod = FormatRunMods(result);
            fit(mod,rect.x+146,rect.y+10,100,11,lilac);
            const auto combo=FormatRunCombo(result);
            const float comboWidth=MeasureTextEx(font,combo.c_str(),13.0f,1.0f).x;
            Label(font,combo.c_str(),rect.x+rect.width-9-comboWidth,
                  rect.y+9,13,theme.secondaryText);
        }
    }


    // Enlarged scrollable right browser; song and chart rows share hitboxes
    // with the controller and use the same flattened hierarchy.
    Label(font, "SONGS / CHARTS", 397, 78, 17, sky);
    const Rectangle search = LibrarySearchField();
    DrawUiTextField(font, search, ui.search, "Search songs...",
                    ui.editingSearch, false, false, theme);

    const auto& rows = LibraryTreeRows(library, ui);
    const int end = std::min(ui.treeScroll + kLibraryTreeVisibleRows,
                             static_cast<int>(rows.size()));
    for (int index = ui.treeScroll; index < end; ++index) {
        const int visible = index - ui.treeScroll;
        const auto item = rows[static_cast<std::size_t>(index)];
        const bool child = item.chart >= 0;
        const bool current = item.song == ui.selectedSong &&
            (child ? ui.treeChartFocused && item.chart == ui.selectedChart
                   : !ui.treeChartFocused);
        const Rectangle rect = child ? LibraryChartRow(visible)
                                     : LibrarySongRow(visible);
        DrawRectangleRounded(
            rect, UiRoundness(rect, 8.0f), 8,
            current ? UiMix(theme.raised, lilac, 0.38f)
                    : child ? Color{35, 42, 65, 235}
                            : Color{45, 50, 75, 236});
        DrawRectangleRoundedLinesEx(
            rect, UiRoundness(rect, 8.0f), 8,
            current ? 1.5f : 1.0f,
            current ? (child ? sky : lilac) : line);
        const std::string title = child
            ? (item.song > 0
                ? library.Songs()[static_cast<std::size_t>(item.song - 1)]
                      .charts[static_cast<std::size_t>(item.chart)].metadata.title
                : "ORIGINAL")
            : (item.song > 0
                ? library.Songs()[static_cast<std::size_t>(item.song - 1)].title
                : "BUILT-IN DEMO");
        fit(child ? "  " + title : (item.song == ui.selectedSong ? "v  " : ">  ") + title,
            rect.x + 9, rect.y + 8, rect.width - (child ? 75.0f : 24.0f),
            child ? 14.0f : 15.0f,
            child ? (current ? theme.foreground : sky) : theme.foreground);
        if (child) {
            const auto& rating = item.song > 0
                ? library.Songs()[static_cast<std::size_t>(item.song - 1)]
                      .charts[static_cast<std::size_t>(item.chart)].difficulty
                : score;
            const std::string value = TextFormat("* %.1f", rating.overall);
            const float width = MeasureTextEx(font, value.c_str(), 15, 1).x;
            Label(font, value, rect.x + rect.width - width - 13,
                  rect.y + 8, 15, pale);
        }
    }
    if (rows.empty())
        Label(font, "NO MATCHING SONGS", 410, 176, 14, faint);
    action(LibraryEditButton(), "EDIT", UiButtonVariant::Rose);
    Button(font,LibraryModsButton(),"MODS",lilac,ui.mods.rateMod!=core::RateMod::None || ui.mods.flags!=0);
    action(LibraryRefreshButton(), "RESCAN", UiButtonVariant::Neutral);
    if (ui.modsOpen) {
        DrawRectangle(0,0,960,540,Color{9,11,21,232});
        panel({221,64,520,412});
        Label(font,"MODIFIERS",237,80,18,sky);
        action(LibraryModsClose(),"CLOSE",UiButtonVariant::Quiet);
        for (int i=0;i<2;++i) {
            const bool ht=i==0;
            const int value=ht?ui.mods.halfTimePercent:ui.mods.doubleTimePercent;
            Button(font,LibraryModButton(i),ht?"Half Time":"Double Time",lilac,
                   ui.mods.rateMod==(ht?core::RateMod::HalfTime:core::RateMod::DoubleTime));
            const auto track=LibraryRateSlider(i);
            const float ratio=(value-(ht?50:101))/49.0f;
            DrawRectangleRounded({track.x,track.y+10,track.width,4},0.6f,6,theme.divider);
            DrawCircleV({track.x+ratio*track.width,track.y+12},7,lilac);
            Label(font,TextFormat("%d%%",value),686,track.y+5,13,sky);
        }
        for (std::size_t i=0;i<core::kPlayModDefinitions.size();++i) {
            const auto& mod=core::kPlayModDefinitions[i];
            Button(font,LibraryModButton(static_cast<int>(i)+2),mod.name,lilac,core::HasMod(ui.mods.flags,mod.mod));
        }
        Label(font,core::FormatMods(ui.mods.RatePercent(),ui.mods.flags),237,435,12,sky);
        action(LibraryModsReset(),"RESET",UiButtonVariant::Quiet);
        return;
    }

    if (!ui.notice.empty() &&
        (ui.notice.find("FAILED") != std::string::npos ||
         ui.notice.find("UNSAVED") != std::string::npos)) {
        DrawUiToast(font, {25, 423, 330, 43}, ui.notice.c_str(), true);
    }

    // Preserve the original destructive confirmation logic and inputs.
    if (ui.pendingDelete != LibraryDeletePending::None) {
        DrawUiDialogSurface({177, 163, 606, 216},
            ui.pendingDelete == LibraryDeletePending::SongSet
              ? "MOVE ENTIRE SONG SET TO TRASH?"
              : "MOVE THIS DIFFICULTY TO TRASH?", font);
        Label(font, "Y CONFIRM       N / ESC CANCEL", 248, 274, 18,
              theme.foreground);
    }
}

void DrawSettingsMenu(Font font, const GameSettings& settings,
                      const SettingsUi& ui) {

    // Both columns have explicit boundaries and consistent row spacing;
    // controls no longer sink into a footer or overlap debugging text.
    const Rectangle leftPanel{52, 149, 408, 325};
    const Rectangle rightPanel{486, 149, 432, 325};
    const auto& theme = ApprovedUiTheme();
    const Color panel = theme.surface;
    const Color edge = theme.divider;
    DrawRectangleRounded(leftPanel, 0.055f, 6, panel);
    DrawRectangleRoundedLinesEx(leftPanel, 0.055f, 6, 1.0f, edge);
    DrawRectangleRounded(rightPanel, 0.055f, 6, panel);
    DrawRectangleRoundedLinesEx(rightPanel, 0.055f, 6, 1.0f, edge);

    Button(font, SettingsDisplayTab(), "DISPLAY", kMint,
           ui.page == SettingsPage::Display);
    Button(font, SettingsGameTab(), "AUDIO", kViolet,
           ui.page == SettingsPage::Game);

    if (ui.page == SettingsPage::Game) {
        const auto audioRow=[&](const char* name,float gain,Rectangle minus,Rectangle plus) {
            Label(font,name,73,minus.y+10,15,kMuted);
            Label(font,TextFormat("%d%%",static_cast<int>(std::lround(gain*100))),230,minus.y+9,17,kText);
            Button(font,minus,"-",kMint); Button(font,plus,"+",kMint);
        };
        audioRow("MUSIC",settings.volume,SettingsVolumeMinus(),SettingsVolumePlus());
        audioRow("HITSOUNDS",settings.hitSoundVolume,SettingsHitSoundMinus(),SettingsHitSoundPlus());
        audioRow("METRONOME",settings.metronomeVolume,SettingsMetronomeMinus(),SettingsMetronomePlus());
        DrawLine(72, 360, 441, 360, edge);

        Label(font, "GLOBAL AUDIO OFFSET / MS", 73, 387, 16, kMuted);
        Button(font, SettingsOffsetField(),
               ui.editingGlobalOffset ? ui.globalOffsetBuffer + "_"
               : (settings.globalOffsetMs > 0 ? "+" : "") +
                    std::to_string(settings.globalOffsetMs) + " MS",
               kMint, ui.editingGlobalOffset);
        Button(font, SettingsCalibrateButton(), "CALIBRATE", kViolet);
    } else {
        Label(font, "VERTICAL SYNC", 73, 214, 16, kMuted);
        Button(font, SettingsVsyncButton(), settings.vsync ? "ON" : "OFF",
               kMint, settings.vsync);
        DrawLine(72, 264, 441, 264, edge);

        Label(font, "FRAME RATE LIMIT", 73, 282, 16, kMuted);
        Label(font, settings.FpsLimitLabel(), 85, 302, 19, kText);
        Button(font, SettingsFpsMinus(), "-", kViolet);
        Button(font, SettingsFpsPlus(), "+", kViolet);
        DrawLine(72, 339, 441, 339, edge);

        Label(font, "SHOW FPS COUNTER", 73, 363, 16, kMuted);
        Button(font, SettingsShowFpsButton(),
               settings.showFps ? "ON" : "OFF", kGold, settings.showFps);
        DrawLine(72, 405, 441, 405, edge);

        Label(font, "FULLSCREEN (F11)", 73, 418, 16, kMuted);
        Button(font, SettingsFullscreenButton(),
               settings.fullscreen ? "ON" : "OFF", kMuted, settings.fullscreen);
        Label(font,"BACKGROUND DIM",73,448,13,kMuted);
        Label(font,TextFormat("%d%%",settings.backgroundDim),85,465,16,kText);
        Button(font,SettingsDimMinus(),"-",kViolet);
        Button(font,SettingsDimPlus(),"+",kViolet);
    }

    Label(font, "KEY BINDINGS", 508, 156, 17, kMint);
    const char* groups[] = {"PLAY", "MENUS", "EDITOR"};
    for (int i = 0; i < 3; ++i)
        Button(font, SettingsBindingGroupButton(i), groups[i], kViolet,
               ui.bindingGroup == i);
    for (int row = 0; row < kVisibleSettingBindings; ++row) {
        const int index = SettingsBindingIndex(ui, row);
        if (index < 0) continue;
        const bool game = index < kGameActionCount;
        const std::string actionName = game
            ? ActionName(static_cast<GameAction>(index))
            : ShortcutName(static_cast<ShortcutAction>(
                index - kGameActionCount));
        const std::string key = ui.capturing == index ? "PRESS KEY..." :
            game ? KeyboardKeyName(settings.Key(static_cast<GameAction>(index)))
                 : KeyboardChordName(settings.Shortcut(
                       static_cast<ShortcutAction>(index - kGameActionCount)));
        Label(font, Clip(actionName, 22), 505, 224.0f + row * 37.0f, 15, kText);
        Button(font, SettingsBindingButton(row), key, kViolet,
               ui.capturing == index);
    }
    const int total = SettingsBindingCount(ui.bindingGroup);
    Button(font, SettingsBindingsPreviousButton(), "PREV", kMuted);
    Button(font, SettingsBindingsNextButton(), "NEXT", kMuted);
    Label(font, TextFormat("%d-%d / %d",
          ui.firstBinding + 1,
          std::min(total, ui.firstBinding + kVisibleSettingBindings), total),
          515, 452, 13, kMuted);

    // Footer notices are outside the two settings panels, not over controls.
    Label(font, Clip(ui.notice, 49), 64, 495, 13,
          ui.noticeError ? Color{243, 142, 145, 255} : kGold);
    // Exclusive calibration overlay. The music is synthesized locally and
    // the samples are scored against its raw (unshifted) audio-time clock.
    if (ui.calibrationOpen) {
        DrawRectangle(0, 0, 960, 540, Color{8, 12, 23, 246});
        const Rectangle panel{164, 104, 632, 357};
        DrawRectangleRounded(panel, 0.05f, 8, Color{26, 30, 42, 255});
        DrawRectangleRoundedLinesEx(panel, 0.05f, 8, 2.0f, kMint);
        Label(font, "GLOBAL OFFSET CALIBRATION", 208, 133, 25, kMint);
        Label(font, "METRONOME AT 100 BPM  /  EVERY CLICK COUNTS",
              208, 184, 16, kText);
        const std::string directions =
            KeyboardKeyName(settings.Key(GameAction::Up)) + " / " +
            KeyboardKeyName(settings.Key(GameAction::Right)) + " / " +
            KeyboardKeyName(settings.Key(GameAction::Down)) + " / " +
            KeyboardKeyName(settings.Key(GameAction::Left));
        Label(font, "TAP ANY BOUND DIRECTION: " + directions,
              208, 213, 14, kMuted);
        Label(font, "START ON ANY BEAT  /  TAP ON EVERY CLICK",
              208, 240, 15, kMuted);

        if (ui.calibration.Complete() && ui.calibration.Reliable()) {
            Label(font, TextFormat("SUGGESTED OFFSET: %+d MS",
                  ui.calibration.SuggestedMs()), 230, 292, 27, kGold);
            Label(font, TextFormat("TAP VARIATION: %d MS",
                  ui.calibration.JitterMs()), 280, 335, 15, kMuted);
            Button(font, SettingsCalibrationApplyButton(), "APPLY", kMint);
        } else if (ui.calibration.Complete() || ui.calibrationExpired) {
            Label(font, "INCONSISTENT / NOT ENOUGH TAPS",
                  228, 296, 21, kGold);
            Label(font, "RETRY IN A QUIET ROOM WITH HEADPHONES",
                  243, 335, 14, kMuted);
        } else {
            Label(font, TextFormat("VALID ACCENTS  %d / %d",
                  ui.calibration.Count(),
                  GlobalOffsetCalibrator::kRequiredTaps),
                  299, 298, 23, kGold);
            Label(font, "KEEP TAPPING EVERY BEAT UNTIL THE COUNT IS FULL",
                  214, 334, 14, kMuted);
        }
        Button(font, SettingsCalibrationRetryButton(), "RETRY", kViolet);
        Button(font, SettingsCalibrationCancelButton(), "CANCEL", kMuted);
    }
}

} // namespace locus::app
