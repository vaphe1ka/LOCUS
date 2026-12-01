#include "app/editor_document.h"

#include "app/chart_file.h"
#include "app/chart_filename.h"
#include "app/local_music.h"
#include "app/music_picker.h"
#include "core/chart_editor.h"
#include "core/chart_json.h"

#include <filesystem>
#include <string>
#include <utility>

namespace locus::app {

bool PrepareNewDifficultyDraft(
    core::ChartEditor& result, double songDurationSeconds,
    const std::string& audioFilename,
    const std::vector<core::TempoMarker>& tempoMap, std::string& error) {
    core::ChartEditor prepared;
    // Validate fully before replacing result, including an invalid audio
    // filename or a tempo map that cannot fit in the editor tick domain.
    if (!prepared.SetAudioPath(audioFilename) ||
        (!tempoMap.empty() && !prepared.SetTempoMap(tempoMap)) ||
        !prepared.SetSongDuration(songDurationSeconds) ||
        !prepared.SetTitle("New Difficulty")) {
        error = "Cannot prepare a difficulty with this Song Set's audio and tempo map.";
        return false;
    }
    prepared.BeginUnsavedDocument();
    result = std::move(prepared);
    error.clear();
    return true;
}

// Editor document lifecycle is independent of screen transitions and scoring.
// M-04: reuse the same validation and local-music stream as external chart
// playback. Saving/opening never silently changes the active Play session.
bool LoadDraftFromDisk(const std::wstring& file, locus::core::ChartEditor& editor,
                       locus::app::LocalMusic& song, std::wstring& chartPath,
                       std::wstring& audioPath, std::string& error,
                       std::uint64_t* openedFingerprint) {
    locus::core::LoadedChart candidate;
    std::wstring selectedAudio;
    std::uint64_t fingerprint=0;
    if (!locus::app::OpenChartWithAudioPath(file,candidate,selectedAudio,error,nullptr,&fingerprint))
        return false;
    if (!LoadDraftFromPayload(file,std::move(candidate),selectedAudio,editor,
                                song,chartPath,audioPath,error)) return false;
    if (openedFingerprint) *openedFingerprint=fingerprint;
    return true;
}

bool LoadDraftFromPayload(const std::wstring& file,core::LoadedChart candidate,
                          const std::wstring& selectedAudio,core::ChartEditor& editor,
                          LocalMusic& song,std::wstring& chartPath,
                          std::wstring& audioPath,std::string& error) {
    // Decode and validate before modifying the open document or its audio.
    locus::app::LocalMusic replacement(song.Backend());
    replacement.SetVolume(song.Volume());
    replacement.SetSpeed(song.Speed(), 0.0);
    if (!replacement.LoadFromFile(selectedAudio)) {
        error = replacement.Error();
        return false;
    }
    if (!locus::core::PrepareChartForSong(
            candidate, replacement.DurationSeconds(), error))
        return false;
    locus::core::ChartEditor preparedEditor;
    preparedEditor.Load(candidate);
    if (!preparedEditor.SetSongDuration(replacement.DurationSeconds())) {
        error = "Chart timeline is incompatible with its audio.";
        return false;
    }
    song.SwapWith(replacement);
    editor = std::move(preparedEditor);
    chartPath = file;
    audioPath = selectedAudio;
    error.clear();
    return true;
}

bool SaveDraftToDisk(locus::core::ChartEditor& editor,
                     const locus::app::LocalMusic& song,
                     std::wstring& chartPath, const std::wstring& audioPath,
                     bool saveAs, std::string& error,
                     ChartSavePicker chooseFile,
                     bool folderLockAlreadyHeld,std::uint64_t* savedFingerprint) {
    if (audioPath.empty() || !song.Ready()) {
        error = "PRESS O TO ATTACH YOUR WAV / MP3 / OGG FIRST";
        return false;
    }
    locus::core::LoadedChart checked = editor.Data();
    if (!locus::core::PrepareChartForSong(checked, song.DurationSeconds(), error))
        return false;

    std::wstring destination = chartPath;
    if (destination.empty() || saveAs) {
        // Use the authored chart title as the filename suggestion, not
        // the unrelated audio filename or a perpetual "Untitled" default.
        // Ctrl+S for a previously saved chart still uses its existing path.
        const auto folder = destination.empty()
            ? std::filesystem::path(audioPath).parent_path()
            : std::filesystem::path(destination).parent_path();
        const std::wstring suggestion =
            (folder / locus::app::SuggestedChartFileName(checked.title)).wstring();
        if (!chooseFile) {
            error = "No save dialog is available.";
            return false;
        }
        const auto selected = chooseFile(suggestion);
        if (selected.path.empty()) {
            error = selected.canceled ? "" : selected.error;
            return false;
        }
        destination = selected.path;
    }
    std::uint64_t fingerprint=0;
    if (!locus::app::SaveChartWithAudioPath(destination,audioPath,checked,error,
            folderLockAlreadyHeld,ChartWriteMode::Replace,&fingerprint))
        return false;

    // Reopen exactly the bytes that were saved, preserving editor semantics
    // including audioPath relative to the new location and authored length.
    locus::core::LoadedChart reopened;
    std::wstring resolvedSong;
    if (!locus::app::OpenChartWithAudioPath(
            destination, reopened, resolvedSong, error,&fingerprint) ||
        !locus::core::PrepareChartForSong(reopened, song.DurationSeconds(), error))
        return false;
    // Saving must not rewind the timeline or wipe the user's undo history.
    // Load() is for opening another chart; this is the same editing session.
    editor.ApplySavedChart(std::move(reopened));
    chartPath = destination;
    if (savedFingerprint) *savedFingerprint=fingerprint;
    error.clear();
    return true;
}

} // namespace locus::app
