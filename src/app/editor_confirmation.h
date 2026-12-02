#pragma once
#include "app/confirmation_view.h"
#include "app/editor_discard_guard.h"
#include "app/editor_set_controller.h"

namespace locus::app {

class EditorFileActions;

// A single decision belongs to exactly one prompt. Use the same priority
// for presentation and dispatch, even if several requests are pending.
enum class EditorPromptOwner { None, Set, ClosePane, Discard };
inline constexpr EditorPromptOwner ChooseEditorPromptOwner(bool set,
    bool closePane, EditorPending leave) noexcept {
    return set ? EditorPromptOwner::Set : closePane ? EditorPromptOwner::ClosePane
        : leave!=EditorPending::None ? EditorPromptOwner::Discard : EditorPromptOwner::None;
}

// Presentation only: all writes, deletion and draft lifetime remain in
// EditorFileActions, EditorSetController and EditorDiscardGuard.
inline ConfirmationView EditorConfirmationView(const EditorSetRequest* set,
    EditorPending leave, bool closePane, const std::string& status) {
    ConfirmationView view;
    const auto owner=ChooseEditorPromptOwner(set!=nullptr,closePane,leave);
    if (owner==EditorPromptOwner::None) return view;
    view.visible = true;
    if (set && set->importRunning) {
        view.heading="Importing maps";
        view.message="Preparing maps in background. Your open charts are unchanged.";
        view.notice=set->importStatus;
        view.canApprove=false;
        view.cancelLabel="Cancel import";
        return view;
    }
    if (set && set->action == EditorSetAction::ImportTaiko) {
        view.taiko=set->taiko;
        view.expanded=set->tuning.expanded && set->taiko.style!=core::TaikoStyle::Classic;
        view.heading="Taiko conversion";
        view.approveLabel="Import";
        switch (set->taiko.style) {
            case core::TaikoStyle::Musical:
                view.styleLabel="Musical";
                view.message="Shape repeated rhythms, drum colours and audio accents into gestures.";
                break;
            case core::TaikoStyle::Flow:
                view.styleLabel="Flow";
                view.message="Spread fast streams across fingers with fewer doubles and chords.";
                break;
            case core::TaikoStyle::Classic:
                view.styleLabel="Classic";
                view.message="Use the original eight-direction grid cycle.";
                break;
        }
        view.gridLabel=set->taiko.grid==core::TaikoGrid::Automatic ? "Automatic" : "Half speed";
        if (set->taiko.style!=core::TaikoStyle::Classic)
            view.repeatLabel=set->taiko.variation==core::TaikoVariation::Transform ?
                "Rotate and mirror" : "Literal repeats";
        view.cancelLabel="Cancel";
        return view;
    }
    view.canSave = !set || set->discardsDraft;
    view.approveLabel = view.canSave ? "Y / DISCARD" : "Y / CONFIRM";
    if(set && set->action==EditorSetAction::WithdrawOnline){
        view.heading="WITHDRAW ONLINE SET?";
        view.message="All published versions become unavailable. Current ranked status is removed; local files and historical scores are kept.";
        view.approveLabel="Y / WITHDRAW";
    }else if(set && set->action==EditorSetAction::RestoreOnline){
        view.heading="RESTORE ONLINE SET?";
        view.message="Restore online access without restoring ranked status. Local files are unchanged.";
        view.approveLabel="Y / RESTORE";
    }else if(set && set->action==EditorSetAction::Publish){
        view.heading="PUBLISH SAVED SONG SET?";
        view.message="By publishing, you confirm that you have permission to distribute the complete pack online, including music, artwork and charts. Omitted difficulties become unavailable online; local files and historical scores are kept.";
        view.canSave=false;
        view.approveLabel="Y / CONFIRM RIGHTS & PUBLISH";
    }else if (set && set->action == EditorSetAction::DeleteSongSet) {
        view.heading = "DELETE ENTIRE SONG SET?";
        view.message = "Song, audio and all charts go to recoverable trash locally. To remove the online set, use Withdraw Online first.";
        if (view.canSave) view.message += " Unsaved edits will be lost unless saved first.";
    } else if (set && set->action == EditorSetAction::DeleteDifficulty) {
        view.heading = "DELETE THIS DIFFICULTY?";
        view.message = "The selected local chart goes to recoverable trash. The online version is unchanged until you publish the updated set.";
        if (view.canSave) view.message += " Unsaved edits will be lost unless saved first.";
    } else {
        view.heading = "UNSAVED CHART CHANGES";
        view.message = owner==EditorPromptOwner::Set ? "Save changed charts before switching documents?"
            : owner==EditorPromptOwner::ClosePane ? "Save before closing this chart?"
            : "Save changed charts before leaving?";
    }
    if (view.canSave) {
        view.notice = "Failed saves keep unsaved drafts open.";
        if (status.find("SAVE FAILED") != std::string::npos ||
            status.find("CHART SAVED ON DISK;") != std::string::npos ||
            status.find("SAVE DEFERRED:") != std::string::npos ||
            status.find("FOCUS RESTORE FAILED") != std::string::npos)
            view.notice = status;
    }
    return view;
}
// Editor-only navigation and confirmation coordinator. The workspace
// controllers remain authoritative for files/import and document lifetime.
class EditorNavigation {
public:
    using Clock=double (*)();
    EditorNavigation(EditorFileActions& files,EditorSetController& sets,
        EditorUiState& ui,std::string& status,Clock clock) noexcept
        : files_(files),sets_(sets),ui_(ui),status_(status),clock_(clock) {}
    bool HasPrompt() const noexcept;
    ConfirmationView View() const;
    void Handle(FrameInput& input,ConfirmationChoice choice);
    void SaveForQuit(FrameInput& input,bool blockedByUncommittedEdit);
    bool QuitSaving() const noexcept { return deferred_==DeferredSave::Quit; }
private:
    enum class DeferredSave { None, Set, ClosePane, Discard, Quit };
    DeferredSave deferred_=DeferredSave::None;
    EditorPromptOwner Owner() const noexcept;
    EditorFileActions& files_;
    EditorSetController& sets_;
    EditorUiState& ui_;
    std::string& status_;
    Clock clock_;
    EditorDiscardGuard discard_;
};
} // namespace locus::app
