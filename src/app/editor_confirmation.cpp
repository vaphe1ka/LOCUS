#include "app/editor_confirmation.h"
#include "app/editor_file_actions.h"
#include "app/app_runtime_policy.h"

namespace locus::app {

EditorPromptOwner EditorNavigation::Owner() const noexcept {
    return ChooseEditorPromptOwner(sets_.HasPending(),!files_.PendingClose().empty(),
        discard_.Pending());
}
bool EditorNavigation::HasPrompt() const noexcept {
    return files_.Busy() || Owner()!=EditorPromptOwner::None;
}
ConfirmationView EditorNavigation::View() const {
    if (files_.Busy()) {
        ConfirmationView view;
        view.visible=true;
        view.canApprove=false;
        view.canCancel=files_.Loading();
        view.heading=files_.Saving()?"SAVING CHART":"OPENING EDITOR DOCUMENT";
        view.message=files_.Saving()?"Writing the chart and refreshing its library index.":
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
    if (files_.Busy()) {
        if (files_.Loading() && (choice==ConfirmationChoice::Cancel || input.closeRequested))
            files_.CancelOpen();
        input=FrameInput{};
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
            bool accepted=approve;
            if (save) {
                double now=clock_();
                accepted=files_.SaveAll(now);
            }
            input=FrameInput{};
            sets_.Confirm(accepted,cancel);
            return;
        }
        case EditorPromptOwner::ClosePane: {
            input=FrameInput{};
            if (save || approve || cancel) {
                double now=clock_();
                files_.ResolveClose(save,approve,now);
            }
            return;
        }
        case EditorPromptOwner::Discard:
        case EditorPromptOwner::None: {
            bool saved=false;
            if (owner==EditorPromptOwner::Discard && save) {
                double now=clock_();
                saved=files_.SaveAll(now);
                if (!saved) input=FrameInput{};
            }
            const auto outcome=discard_.Handle(input,files_.AnyDirty(),
                saved || (owner==EditorPromptOwner::Discard && approve),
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
    if (files_.Busy() || blockedByUncommittedEdit || !files_.AnyDirty()) return;
    double now=clock_();
    input.quitConfirmed=files_.SaveAll(now);
}
} // namespace locus::app
