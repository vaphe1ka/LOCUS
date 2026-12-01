#include "app/editor_confirmation.h"
#include "app/editor_file_actions.h"
#include "app/app_runtime_policy.h"

namespace locus::app {

EditorPromptOwner EditorNavigation::Owner() const noexcept {
    return ChooseEditorPromptOwner(sets_.HasPending(),!files_.PendingClose().empty(),
        discard_.Pending());
}
bool EditorNavigation::HasPrompt() const noexcept {
    return files_.Busy() || sets_.MutationBusy() || deferred_!=DeferredSave::None || Owner()!=EditorPromptOwner::None;
}
ConfirmationView EditorNavigation::View() const {
    if (files_.Busy() || sets_.MutationBusy() || deferred_!=DeferredSave::None) {
        ConfirmationView view;
        view.visible=true;
        view.canApprove=false;
        view.canCancel=files_.Loading();
        view.heading=sets_.ExportBusy()?"EXPORTING SONG SET":
            sets_.MutationBusy()?"UPDATING SONG LIBRARY":
            files_.Loading()?"OPENING EDITOR DOCUMENT":"SAVING CHARTS";
        view.message=sets_.ExportBusy()?"Packing the saved files. Unsaved edits are excluded.":
            sets_.MutationBusy()?"Validating and committing the selected library operation.":
            !files_.Loading()?"Writing charts and refreshing the library index.":
            "Reading the chart and audio. Your previous document is unchanged.";
        view.cancelLabel="Cancel";
        return view;
    }
    return EditorConfirmationView(sets_.Pending(),discard_.Pending(),
        !files_.PendingClose().empty(),status_);
}

void EditorNavigation::Handle(FrameInput& input,ConfirmationChoice choice) {
    // A committed write cannot be cancelled. Keep the editor alive and
    // responsive while excluding concurrent workspace mutations/navigation.
    if (files_.Busy() || sets_.MutationBusy()) {
        if (files_.Loading() && (choice==ConfirmationChoice::Cancel || input.closeRequested))
            files_.CancelOpen();
        input=FrameInput{};
        return;
    }
    if (deferred_!=DeferredSave::None && deferred_!=DeferredSave::Quit) {
        const auto action=deferred_;
        deferred_=DeferredSave::None;
        const bool saved=files_.TakeSaveCompletion().value_or(false);
        input=FrameInput{};
        if (!saved) return; // original confirmation remains open
        switch (action) {
            case DeferredSave::Set: sets_.Confirm(!files_.AnyDirty(),false); break;
            case DeferredSave::ClosePane: {
                double now=clock_();
                if (files_.ResolveClose(false,true,now)) status_="CHART SAVED AND CLOSED";
                break;
            }
            case DeferredSave::Discard:
                if (!files_.AnyDirty()) discard_.Handle(input,false,true,false);
                break;
            default: break;
        }
        return;
    }
    const auto owner=Owner();
    GuardEditorNavigation(input,ui_,owner==EditorPromptOwner::None);
    if (input.closeRequested) {
        // A worker-owned import must drain before a global save/quit.
        if (sets_.HasPending()) {
            if (sets_.ImportBusy()) input=FrameInput{};
            sets_.CancelPending();
        }
        discard_.Handle(input,files_.AnyDirty(),false,false);
        return;
    }
    const bool save=choice==ConfirmationChoice::Save;
    const bool approve=choice==ConfirmationChoice::Approve;
    const bool cancel=choice==ConfirmationChoice::Cancel;
    switch (owner) {
        case EditorPromptOwner::Set: {
            input=FrameInput{};
            if (save && files_.AnyDirty()) {
                if (files_.RequestSaveAll(clock_())) deferred_=DeferredSave::Set;
            } else sets_.Confirm(approve || save,cancel);
            return;
        }
        case EditorPromptOwner::ClosePane: {
            input=FrameInput{};
            if (save) {
                if (files_.RequestSaveComparison(clock_())) deferred_=DeferredSave::ClosePane;
            } else if (approve || cancel) {
                double now=clock_();
                files_.ResolveClose(false,approve,now);
            }
            return;
        }
        case EditorPromptOwner::Discard:
        case EditorPromptOwner::None: {
            if (owner==EditorPromptOwner::Discard && save && files_.AnyDirty()) {
                input=FrameInput{};
                if (files_.RequestSaveAll(clock_())) deferred_=DeferredSave::Discard;
                return;
            }
            const auto outcome=discard_.Handle(input,files_.AnyDirty(),
                owner==EditorPromptOwner::Discard && (approve || save),
                owner==EditorPromptOwner::Discard && cancel);
            if (outcome==EditorDiscardOutcome::ChangesKept)
                status_="CHANGES KEPT - CTRL+S TO SAVE";
            return;
        }
    }
}

void EditorNavigation::SaveForQuit(FrameInput& input,bool blockedByUncommittedEdit) {
    // Save and quit may never discard an unrelated skin or native edit buffer.
    input.quitConfirmed=false;
    input.quitCanceled=false;
    if (QuitSaving()) {
        if (files_.Busy()) return;
        deferred_=DeferredSave::None;
        input.quitConfirmed=files_.TakeSaveCompletion().value_or(false) &&
            !files_.AnyDirty() && !blockedByUncommittedEdit;
        return;
    }
    if (files_.Busy() || sets_.MutationBusy() || blockedByUncommittedEdit || !files_.AnyDirty()) return;
    if (files_.RequestSaveAll(clock_())) deferred_=DeferredSave::Quit;
}
} // namespace locus::app
