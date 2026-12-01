#pragma once

#include "app/music_picker.h"
#include "app/chart_editor_ui.h"
#include "app/song_library.h"
#include <future>
#include <memory>

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace locus::core { class ChartEditor; }
namespace locus::app {
struct EditorUiState;
class LocalMusic;
struct EncodedMusicSource;
class ChartPlayback;
class SongLibrary;
struct SongSelectUi;

// All objects are owned by main; file actions only mutate an existing editor
// session AFTER the selected chart/audio is fully validated.
struct EditorFileContext {
    core::ChartEditor& editor;
    EditorUiState& ui;
    LocalMusic& music;
    ChartPlayback& preview;
    std::wstring& chartPath;
    std::wstring& audioPath;
    std::wstring& loadedAudioPath;
    int& previewStartBeat;
    std::string& status;
    SongLibrary& library;
    SongSelectUi& libraryUi;
    std::string& menuStatus;
};

// Native file picker and monotonic clock are provided by application
// composition. Tests inject deterministic pick results without a window.
struct EditorFilePickers {
    MusicPickResult (*chooseChart)();
    MusicPickResult (*chooseAudio)();
    MusicPickResult (*chooseSave)(const std::wstring&);
    double (*now)();
};

class EditorFileActions {
public:
    EditorFileActions(EditorFileContext context, EditorFilePickers pickers) noexcept
        : context_(context), pickers_(pickers) {}

    void NewDraft();
    void Open(double& now, std::string& error);
    void AttachAudio(double& now);
    void RequestAttachAudio(double& now);
    void RequestOpen(double& now,std::string& error);
    bool RequestOpenFromLibrary(const std::wstring& chartFile,EditorTab tab,std::string& error);
    bool Loading() const noexcept { return openJob_.valid(); }
    bool Busy() const noexcept { return Saving() || Loading(); }
    void CancelOpen() noexcept;
    void PollOpen();
    bool Save(bool saveAs, double& now);
    // Ordinary save commands stage the same disk transaction on a worker.
    // The workspace remains exclusively owned by the UI thread.
    bool RequestSave(bool saveAs,double now,std::optional<EditorTab> tabAfterSave={});
    bool Saving() const noexcept { return saveJob_.valid(); }
    void PollSave();
    bool RequestSaveAll(double now);
    bool RequestSaveComparison(double now);
    std::optional<bool> TakeSaveCompletion() noexcept {
        auto result=saveCompletion_;
        saveCompletion_.reset();
        return result;
    }
    bool RequestRenameInactive(const std::filesystem::path& file,
                               const std::string& title,std::string& error);
    bool RenameInactiveDifficulty(const std::filesystem::path& file,
                                  const std::string& title, std::string& error);

    // Same-song comparison panes can become editable without losing the
    // active draft. Every visited difficulty owns an independent Undo stack.
    bool FocusChart(const std::filesystem::path& file, std::string& error);
    bool RequestFocusChart(const std::filesystem::path& file,std::string& error);
    const core::ChartEditor* ParkedEditor(const std::filesystem::path& file) const;
    bool AnyDirty() const noexcept;
    bool HasDirtyParked() const noexcept;
    void DropCleanParked() noexcept;
    void CloseAllComparisons() noexcept;
    void ForgetChart(const std::filesystem::path& file) noexcept;
    bool RequestCloseComparison(const std::filesystem::path& file);
    const std::filesystem::path& PendingClose() const noexcept { return pendingClose_; }
    bool ResolveClose(bool save, bool discard, double& now);
    bool SaveAll(double& now);
    bool RequestRestoreWorkspaceAudio(std::string& error);


    // Managed set of the current installed chart, or a new unsaved difficulty.
    // Empty for an unrelated external chart / an unattached new song.
    std::filesystem::path ActiveSetFolder() const;
    // Published presentation state of parked documents and new-difficulty
    // association. Active document identity/title are keyed separately.
    std::uint64_t WorkspaceViewRevision() const noexcept {
        return workspaceViewRevision_;
    }

    // The library already selected a specific installed difficulty. No
    // native dialog; caller decides whether to navigate to Editor.
    bool OpenFromLibrary(const std::wstring& chartFile, std::string& error);
    // Start a blank difficulty using an installed Song Set's shared audio.
    bool RequestNewDifficulty(const std::wstring& audioFile,const std::wstring& setFolder,
                              bool focusTitle,std::string& error);
    bool NewDifficultyFromLibrary(const std::wstring& audioFile,
                                  const std::wstring& setFolder,
                                  std::string& error);

private:
    enum class OpenKind { Chart, AttachAudio, NewDifficulty, FocusComparison, RestoreWorkspaceAudio };
    struct OpenRequest {
        OpenKind kind=OpenKind::Chart;
        std::wstring file;
        std::optional<LibraryChart> indexed;
        std::filesystem::path expectedAudio,folder;
        std::string setId;
        std::vector<core::TempoMarker> tempo;
        bool focusTitle=false;
        double duration=0;
        std::uint64_t audioRevision=0;
        std::filesystem::path previousFocus;
        std::uint64_t catalogRevision=0,diskEpoch=0;
        EditorTab tab=EditorTab::Set;
    };
    struct OpenOutcome {
        OpenRequest request;
        core::LoadedChart chart;
        std::optional<core::ChartEditor> preparedFocus;
        std::uint64_t fingerprint=0;
        std::wstring audio;
        std::shared_ptr<const EncodedMusicSource> source;
        std::string error;
    };
    OpenRequest CaptureOpen(const std::wstring& file,EditorTab tab) const;
    OpenRequest CaptureAttach(const std::wstring& file) const;
    std::optional<OpenRequest> CaptureNewDifficulty(const std::wstring& audio,
        const std::wstring& folder,bool focusTitle,std::string& error) const;
    bool QueueOpen(OpenRequest request,std::string& error);
    static OpenOutcome ReadOpen(OpenRequest request,const std::atomic_bool* stop=nullptr);
    bool AdoptOpen(OpenOutcome outcome,std::string& error);
    bool FocusChartPrepared(const std::filesystem::path& file,std::string& error,
                            std::optional<core::ChartEditor> prepared,
                            std::optional<std::uint64_t> fingerprint);
    std::future<OpenOutcome> openJob_;
    std::shared_ptr<std::atomic_bool> openCancel_;
    struct SaveRequest {
        core::LoadedChart chart;
        std::filesystem::path current,sourceAudio,targetSet;
        std::string expectedTargetSetId;
        std::optional<LibraryChart> installed;
        std::optional<std::uint64_t> fingerprint;
        double duration=0;
        bool saveAs=false;
        std::optional<std::string> renameOnly;
    };
    struct SaveOutcome {
        std::filesystem::path destination;
        std::optional<core::LoadedChart> saved;
        std::optional<std::uint64_t> fingerprint;
        std::wstring audio;
        std::string status;
        bool indexed=false;
        bool inactiveRename=false;
    };
    static SaveOutcome WriteInactiveRename(SaveRequest request,SongLibrary& index,bool refresh);
    bool ApplyInactiveRename(const std::filesystem::path& file,SaveOutcome out);
    std::optional<SaveRequest> CaptureInactiveRename(const std::filesystem::path& file,
                                      const std::string& title,std::string& error);
    static bool VerifySavedIndex(const SaveOutcome& outcome,const SongLibrary& index);
    std::optional<SaveRequest> CaptureSave(bool saveAs,double now);
    static SaveOutcome WriteSave(SaveRequest request,SongLibrary& index,bool refresh=true);
    bool ApplySave(SaveOutcome outcome);
    std::optional<SaveRequest> CaptureParkedSave(const std::filesystem::path& file,double now);
    bool ApplyParkedSave(const std::filesystem::path& file,SaveOutcome outcome,
                         std::filesystem::path* updatedFile=nullptr);
    struct BatchSaveOutcome {
        std::vector<std::pair<std::filesystem::path,SaveOutcome>> writes;
        std::unique_ptr<SongLibrary> index;
        std::string error;
    };
    using SaveBatch=std::vector<std::pair<std::filesystem::path,SaveRequest>>;
    bool QueueSave(SaveBatch requests);
    std::future<BatchSaveOutcome> saveJob_;
    std::optional<bool> saveCompletion_;
    std::optional<EditorTab> saveSuccessTab_;
    EditorFileContext context_;
    EditorFilePickers pickers_;
    std::uint64_t workspaceViewRevision_=0;
    void MarkWorkspaceViewChanged() noexcept { ++workspaceViewRevision_; }
    std::wstring newDifficultySet_; // Empty means create/find a set from attached audio.
    std::string newDifficultySetId_; // Captured at draft creation, never from a later rescan.
    // Exact bytes that THIS editing session opened/saved. A later catalog
    // refresh must never silently advance an unsaved draft's baseline.
    std::optional<std::uint64_t> documentFingerprint_;
    struct ParkedDocument {
        core::ChartEditor editor;
        EditorUiState ui;
        std::wstring chartPath, audioPath, loadedAudioPath, newDifficultySet;
        std::string newDifficultySetId;
        int previewBeat = 0;
        std::optional<std::uint64_t> documentFingerprint;
    };
    std::map<std::filesystem::path, ParkedDocument> parked_;
    std::filesystem::path pendingClose_;

    bool SaveParked(const std::filesystem::path& file, double& now,
                    std::filesystem::path* updatedFile = nullptr);
    void DiscardParked() noexcept;

};

} // namespace locus::app
