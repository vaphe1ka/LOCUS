#include "app/library_file_actions.h"
#include "app/library_browser.h"

#include <filesystem>
#include <iostream>
#include <string>

namespace locus::app {
namespace {
namespace fs = std::filesystem;
}

void LibraryFileActions::Apply(const MenuEvents& event,
                               double& now) {
    if (event.refresh)
        RefreshLibraryBrowser(library_, ui_, menuStatus_);
    if (event.exportSelected)
        Export(now);
    if (event.restoreDeleted)
        Restore();
    if (event.trashDifficulty)
        TrashDifficulty();
    if (event.attachBackground) SetBackground(now);
    if (event.removeBackground) RemoveBackground();
    if (event.trashSongSet)
        TrashSongSet();
    if (event.duplicateDifficulty)
        DuplicateDifficulty();
}

void LibraryFileActions::PickerReturned(double& now) const {
    // A native dialog can keep the app blocked for seconds. Never use an
    // old timestamp for the next audio or preview update.
    if (pickers_.now) now = pickers_.now();
}

void LibraryFileActions::SetBackground(double& now) {
    if (!pickers_.chooseBackground ||
        ui_.selectedSong <= 0 ||
        ui_.selectedSong > static_cast<int>(library_.Songs().size()) ||
        !library_.Songs()[static_cast<std::size_t>(ui_.selectedSong - 1)].managed) {
        ui_.notice = "BACKGROUND FAILED: SELECT A MANAGED SONG SET";
        return;
    }
    const MusicPickResult selected = pickers_.chooseBackground();
    PickerReturned(now);
    if (selected.path.empty()) {
        if (!selected.canceled)
            ui_.notice = "BACKGROUND FAILED: " + selected.error;
        return;
    }
    ui_.notice = library_.SetBackgroundImage(ui_.selectedSong - 1,
                                             fs::path(selected.path), error_)
        ? "SONG BACKGROUND SAVED (SHARED BY ALL DIFFICULTIES)"
        : "BACKGROUND FAILED: " + error_;
}

void LibraryFileActions::RemoveBackground() {
    if (ui_.selectedSong <= 0 ||
        ui_.selectedSong > static_cast<int>(library_.Songs().size())) {
        ui_.notice = "BACKGROUND FAILED: SELECT A MANAGED SONG SET";
        return;
    }
    ui_.notice = library_.SetBackgroundImage(ui_.selectedSong - 1,
                                             fs::path{}, error_)
        ? "SONG BACKGROUND REMOVED"
        : "BACKGROUND FAILED: " + error_;
}

void LibraryFileActions::Export(double& now) {
    if (ui_.selectedSong <= 0 ||
        ui_.selectedSong > static_cast<int>(library_.Songs().size())) {
        ui_.notice = "SELECT A SONG SET TO EXPORT";
        return;
    }
    if (!pickers_.chooseExport) {
        ui_.notice = "EXPORT FAILED: FILE PICKER UNAVAILABLE";
        return;
    }

    const fs::path folder = library_.Songs()[ui_.selectedSong - 1].folder;
    const std::wstring suggested =
        (fs::current_path() /
         (folder.filename().wstring() + L".locuspack")).wstring();
    const MusicPickResult chosen = pickers_.chooseExport(suggested);
    PickerReturned(now);
    if (chosen.path.empty()) {
        if (!chosen.canceled) ui_.notice = "EXPORT FAILED: " + chosen.error;
        return;
    }
    ui_.notice = library_.ExportPackage(folder, fs::path(chosen.path), error_)
        ? "SONG SET EXPORTED"
        : "EXPORT FAILED: " + error_;
}

void LibraryFileActions::Restore() {
    if (!library_.RestoreLastDeleted(error_))
        ui_.notice = "RESTORE FAILED: " + error_;
    else
        ui_.notice = "RESTORED FROM TRASH";
    ui_.SelectSong(ui_.selectedSong, library_);
}

void LibraryFileActions::TrashDifficulty() {
    const LibraryChart* selected = ui_.Selected(library_);
    if (!selected) return;
    const int oldSong = ui_.selectedSong;
    const int oldChart = ui_.selectedChart;
    const fs::path file = selected->file;
    if (!library_.TrashDifficulty(file, error_)) {
        ui_.notice = "DELETE FAILED: " + error_;
        return;
    }
    ui_.SelectSong(oldSong, library_);
    ui_.SelectChart(oldChart, library_);
    ui_.notice = "DIFFICULTY MOVED TO TRASH - U RESTORE";
}

void LibraryFileActions::TrashSongSet() {
    if (ui_.selectedSong <= 0 ||
        ui_.selectedSong > static_cast<int>(library_.Songs().size()))
        return;
    const fs::path folder = library_.Songs()[ui_.selectedSong - 1].folder;
    if (!library_.TrashSongSet(folder, error_)) {
        ui_.notice = "DELETE FAILED: " + error_;
        return;
    }
    ui_.SelectSong(ui_.selectedSong, library_);
    ui_.notice = "SONG SET MOVED TO TRASH - U RESTORE";
}

void LibraryFileActions::DuplicateDifficulty() {
    const LibraryChart* selected = ui_.Selected(library_);
    if (!selected) return;
    const fs::path original = selected->file;
    fs::path copy;
    if (!library_.DuplicateDifficulty(original, copy, error_)) {
        ui_.notice = "COPY FAILED: " + error_;
        return;
    }
    int song = -1, chart = -1;
    if (library_.FindChart(copy, song, chart)) {
        ui_.SelectSong(song + 1, library_);
        ui_.SelectChart(chart, library_);
    }
    ui_.notice = "DIFFICULTY COPIED";
}

} // namespace locus::app
