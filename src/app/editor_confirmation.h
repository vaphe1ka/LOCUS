#pragma once
#include "app/confirmation_view.h"
#include "app/editor_discard_guard.h"
#include "app/editor_set_controller.h"

namespace locus::app {

// Presentation only: all writes, deletion and draft lifetime remain in
// EditorFileActions, EditorSetController and EditorDiscardGuard.
inline ConfirmationView EditorConfirmationView(const EditorSetRequest* set,
    EditorPending leave, bool closePane, const std::string& status) {
    ConfirmationView view;
    if (!set && !closePane && leave == EditorPending::None) return view;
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
    if (set && set->action == EditorSetAction::DeleteSongSet) {
        view.heading = "DELETE ENTIRE SONG SET?";
        view.message = "Song, audio and all charts go to recoverable trash.";
        if (view.canSave) view.message += " Unsaved edits will be lost unless saved first.";
    } else if (set && set->action == EditorSetAction::DeleteDifficulty) {
        view.heading = "DELETE THIS DIFFICULTY?";
        view.message = "The selected chart goes to recoverable trash.";
        if (view.canSave) view.message += " Unsaved edits will be lost unless saved first.";
    } else {
        view.heading = "UNSAVED CHART CHANGES";
        view.message = closePane ? "Save before closing this chart?"
            : set ? "Save changed charts before switching documents?"
            : "Save changed charts before leaving?";
    }
    if (view.canSave) {
        view.notice = "Failed saves keep unsaved drafts open.";
        if (status.find("SAVE FAILED") != std::string::npos ||
            status.find("FOCUS RESTORE FAILED") != std::string::npos)
            view.notice = status;
    }
    return view;
}
} // namespace locus::app
