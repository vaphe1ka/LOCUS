#include "app/library_browser.h"

#include <filesystem>
#include <string>
#include <utility>

namespace locus::app {

bool RefreshLibraryBrowser(SongLibrary& library, SongSelectUi& ui,
                           std::string& menuStatus) {
    // The SongLibrary::Refresh() implementation replaces its index on
    // success. Save identity BEFORE the rescan; selected pointers are invalid
    // once the new index is published.
    const auto bookmark = CaptureLibrarySelection(library, ui);
    std::string notice;
    if (!library.Refresh(notice)) {
        ui.notice = notice;
        menuStatus = notice;
        return false;
    }
    RestoreLibrarySelection(library, ui, bookmark, std::move(notice), menuStatus);
    return true;
}

bool ImportLibraryChart(SongLibrary& library, SongSelectUi& ui,
                        const std::filesystem::path& sourceChart,
                        std::string& menuStatus) {
    std::filesystem::path installed;
    std::string error;
    if (!library.Import(sourceChart, installed, error)) {
        ui.notice = installed.empty() ? "IMPORT FAILED: " + error
            : "CHART SAVED; REFRESH LIBRARY (F5): " + error;
        if (!installed.empty()) menuStatus = ui.notice;
        return false;
    }
    int song = -1, chart = -1;
    if (library.FindChart(installed, song, chart)) {
        ui.SelectSong(song + 1, library);
        ui.SelectChart(chart, library);
    }
    ui.notice = "IMPORTED - SONG AND CHART SAVED PERMANENTLY";
    menuStatus = "LIBRARY: " + std::to_string(library.Songs().size()) +
                 " SONGS / " + std::to_string(library.ChartCount()) +
                 " CHARTS";
    return true;
}

bool ImportLibraryChartToSet(SongLibrary& library, SongSelectUi& ui,
                             const std::filesystem::path& sourceChart,
                             const std::filesystem::path& setFolder,
                             std::string& menuStatus) {
    std::filesystem::path installed;
    std::string error;
    if (!library.ImportIntoSet(sourceChart, setFolder, installed, error)) {
        ui.notice = installed.empty() ? "IMPORT INTO SONG SET FAILED: " + error
            : "DIFFICULTY SAVED; REFRESH LIBRARY (F5): " + error;
        if (!installed.empty()) menuStatus = ui.notice;
        return false;
    }
    int song = -1, chart = -1;
    if (library.FindChart(installed, song, chart)) {
        ui.SelectSong(song + 1, library);
        ui.SelectChart(chart, library);
    }
    ui.notice = "DIFFICULTY IMPORTED INTO SONG SET";
    menuStatus = "LIBRARY: " + std::to_string(library.Songs().size()) +
                 " SONGS / " + std::to_string(library.ChartCount()) + " CHARTS";
    return true;
}

} // namespace locus::app
