#pragma once

#include "app/chart_editor_ui.h"
#include "app/music_picker.h"
#include "app/taiko_tuning.h"
#include "app/editor_import_job.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace locus::core { class ChartEditor; }
namespace locus::app {
class SongLibrary;
class EditorFileActions;
struct SongSelectUi;

// A request captures filesystem identity before the library is rescanned.
// Never persist a LibrarySong/LibraryChart pointer across a mutation.
struct EditorSetRequest {
    EditorSetAction action = EditorSetAction::None;
    std::filesystem::path folder;
    std::filesystem::path chart;
    bool discardsDraft = false;
    int previewMs = 0;
    std::vector<std::filesystem::path> importPaths;
    core::TaikoOptions taiko;
    TaikoTuningView tuning;
    bool importRunning=false;
    std::string importStatus;
    std::uint64_t visibilityRevision=0;
    std::string setId,difficultyId; // stable target across save-before-confirm renames
};
inline bool EditorSetNeedsConfirmation(const EditorSetRequest& request) noexcept {
    return request.discardsDraft ||
           request.action == EditorSetAction::DeleteDifficulty ||
           request.action == EditorSetAction::DeleteSongSet ||
           request.action == EditorSetAction::WithdrawOnline ||
           request.action == EditorSetAction::RestoreOnline ||
           request.action == EditorSetAction::Publish;
}
// Parse a whole-millisecond Song Set preview position without touching the chart.
bool ParseSongPreviewMs(std::string_view input, int& value) noexcept;

struct EditorSetContext {
    SongLibrary& library;
    EditorFileActions& files;
    core::ChartEditor& editor;
    EditorUiState& ui;
    const std::wstring& chartPath;
    std::string& editorStatus;
    SongSelectUi& libraryUi;
    std::string& menuStatus;
};

struct EditorSetPickers {
    ImportPickResult (*chooseImport)();
    MusicPickResult (*chooseExport)(const std::wstring&);
    MusicPickResult (*chooseBackground)() = nullptr;
};

class EditorSetController {
public:
    EditorSetController(EditorSetContext context, EditorSetPickers pickers)
        : ctx_(context), pickers_(pickers) {}

    // Frame-only borrow; invalidated by the next FrameView/View call after
    // structural changes. Commands that need a stable snapshot use View().
    const EditorSetView& FrameView() const;
    EditorSetView View() const { return FrameView(); }
    void HandleControls(const EditorControls& input);
    void Request(EditorSetAction action);
    using PublishAction=std::function<void(const std::filesystem::path&,const std::string&,const std::string&)>;
    void SetPublishAction(PublishAction action){publishAction_=std::move(action);}
    using VisibilityAction=std::function<bool(std::uint64_t,bool)>;
    void SetVisibilityAction(VisibilityAction action){visibilityAction_=std::move(action);}
    void SetPublicationPresentation(const std::string& status,const std::string& button,bool enabled,
        const std::string& identity={},bool queueAction=false,
        const std::string& visibilityButton="WITHDRAW ONLINE",bool visibilityEnabled=false,std::uint64_t visibilityRevision=0){
        publicationStatus_=status;publicationButton_=button;publicationEnabled_=enabled;publicationIdentity_=identity;
        publicationQueueAction_=queueAction;
        visibilityButton_=visibilityButton;visibilityEnabled_=visibilityEnabled;visibilityRevision_=visibilityRevision;
    }
    // The native SET panel and legacy authoring handler share one validated
    // metadata publication path. The identity prevents stale-focus writes.
    bool CommitMetadata(EditorSetField field, const std::string& value,
                        const std::string& expectedSetId);
    bool SelectDifficultyId(const std::string& id);
    void ClickDraft(double& now);
    bool EnterChart(double& now);
    bool CommitDifficultyTitle(const std::string& value, double& now);
    // Persist a chart's tempo edit; if publication fails, reverse only the
    // operation that caused it (Undo must be reversed by Redo, not Undo).
    bool SyncSongTiming(EditorHistoryOperation operation =
                            EditorHistoryOperation::None);
    bool ApplyTempoMap(const std::vector<core::TempoMarker>& markers);
    bool HasPending() const noexcept { return pending_.has_value(); }
    const EditorSetRequest* Pending() const noexcept {
        return pending_ ? &*pending_ : nullptr;
    }
    void Confirm(bool approve, bool cancel);
    void EditTaiko(TaikoEdit edit);
    void CancelPending() noexcept;
    bool ImportBusy() const noexcept { return import_.Busy(); }
    bool MutationBusy() const noexcept { return mutation_.valid(); }
    bool ExportBusy() const noexcept { return MutationBusy() && mutationReadOnly_; }
    bool TempoMutationPending() const noexcept { return MutationBusy() && mutationTempo_.has_value(); }
    // Returns true if disk state needs a recovery scan.
    bool PollMutation();
    // Returns true if the live catalog needs a recovery scan.
    bool PollImport();

private:
    struct MutationOutcome {
        SongLibrary snapshot;
        std::string error;
        bool committed=false;
        std::optional<EditorSetRequest> structural;
        CreatedDifficulty created;
        bool catalogReady=false;
    };
    bool StartStructuralMutation(const EditorSetRequest& request,int songIndex);
    bool FinishStructuralMutation(MutationOutcome result);
    using SetWrite=std::function<bool(SongLibrary&,std::string&)>;
    bool StartMutation(int index,SetWrite write,std::string success,bool readOnly=false);
    bool mutationReadOnly_=false;
    std::future<MutationOutcome> mutation_;
    std::uint64_t mutationRevision_=0,mutationEpoch_=0;
    std::string mutationSuccess_;
    std::optional<std::vector<core::TempoMarker>> mutationTempo_;
    std::optional<EditorHistoryOperation> mutationHistory_;
    bool FinishTempoMutation(bool committed,std::string& error);
    EditorSetView BuildView() const;
    void UpdateViewSelection(EditorSetView& view) const;
    struct ViewCache {
        EditorSetView view;
        bool ready=false;
        std::uint64_t catalogRevision=0,workspaceRevision=0;
        std::wstring chartPath;
        std::string title,selectedId;
        bool hasAudio=false;
    };
    mutable ViewCache viewCache_;
    bool Execute(const EditorSetRequest& request);
    void Notice(const std::string& message, bool failed = false);
    EditorSetContext ctx_;
    EditorSetPickers pickers_;
    std::optional<EditorSetRequest> pending_;
    core::TaikoOptions lastTaiko_;
    EditorImportJob import_;
    std::uint64_t importCatalogRevision_=0,importDiskEpoch_=0;
    PublishAction publishAction_;
    VisibilityAction visibilityAction_;
    std::string visibilityButton_="WITHDRAW ONLINE";
    bool visibilityEnabled_=false;
    std::uint64_t visibilityRevision_=0;
    std::string publicationStatus_,publicationButton_="PUBLISH",publicationIdentity_;
    bool publicationEnabled_=false,publicationQueueAction_=false;
};

} // namespace locus::app
