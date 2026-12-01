#include "app/editor_screen_actions.h"

#include "app/editor_file_actions.h"
#include "app/editor_set_controller.h"
#include "app/chart_editor_ui.h"
#include "app/chart_editor_layout.h"
#include "core/tempo_map.h"
#include "raylib.h"

#include <algorithm>

namespace locus::app {

void EditorScreenActions::Apply(const FrameInput& input,double& now) {
    if (context_.sets.ImportBusy() || context_.sets.MutationBusy() || context_.files.Busy()) return;
    if (input.editor.seekSongTimeMs) {
        context_.session.ApplyControls(input.editor,now);
        return;
    }
    if (input.editor.waveformToggle && context_.ui.tab==EditorTab::Route) {
        context_.ui.waveformVisible=!context_.ui.waveformVisible;
        return;
    }
    if (input.editor.metronomeToggle) {
        context_.session.ToggleMetronome();
        return;
    }
    if (input.editor.metadataField) {
        context_.sets.CommitMetadata(*input.editor.metadataField,
            input.editor.metadataValue, input.editor.metadataSetId);
    }
    if (context_.sets.MutationBusy()) return;
    if (input.editor.difficultyTitle)
        context_.sets.CommitDifficultyTitle(*input.editor.difficultyTitle,now);
    if (context_.files.Busy()) return; // no second mutation in the same frame
    if (input.editor.selectDraft) {
        context_.sets.ClickDraft(now);
        return;
    }
    if (input.editor.enterChart ||
        (context_.ui.tab == EditorTab::Set && input.editor.enter && !input.editor.textOwnsKeyboard)) {
        context_.sets.EnterChart(now);
        return;
    }
    // Resolve selected difficulty by stable identity, not a visible row.
    if (!input.editor.selectedDifficultyId.empty()) {
        context_.sets.SelectDifficultyId(input.editor.selectedDifficultyId);
        return;
    }
    if (input.editor.setRequest) {
        context_.sets.Request(*input.editor.setRequest);
        return;
    }
    // Process the picker BEFORE the editor: the former implementation
    // passed its click through generic editor actions first, and a popup
    // often never opened. A picker interaction consumes the whole frame.
    bool previewFocusClick = false;
    if (context_.ui.tab == EditorTab::Route &&
        input.editor.mouseClick && !context_.ui.comparisonPickerOpen) {
        const int count = 1 +
            static_cast<int>(context_.ui.comparisonFiles.size());
        const int focusedSlot = std::clamp(
            context_.ui.comparisonFocusedSlot, 0, count - 1);
        for (int i = 0; i < count; ++i)
            if (i != focusedSlot)
                previewFocusClick |= detail::Hit(
                    detail::ComparisonPreviewBounds(context_.ui, count, i),
                    input.editor.mouse);
    }
    const bool compareInteraction =
        context_.ui.tab == EditorTab::Route &&
        (context_.ui.comparisonPickerOpen || previewFocusClick ||
         input.editor.compareAction != ComparePickerAction::None);
    if (compareInteraction) {
        context_.sets.HandleControls(input.editor);
        return;
    }
    // Only undo/redo can restore a tempo edit outside semantic tempo commands.
    const bool mayChangeTempo=input.editor.undo || input.editor.redo;
    const auto beforeTempo=mayChangeTempo ? context_.session.TempoMap()
        : std::vector<core::TempoMarker>{};
    const EditorUiAction uiAction = context_.session.ApplyControls(
        input.editor, now);
    if (!uiAction.clipboardWrite.empty())
        SetClipboardText(uiAction.clipboardWrite.c_str());
    // BPM/offset are Song Set properties. Confirm a field edit by updating
    // its one canonical manifest; never change only this difficulty's timing.
    // Field confirmation may change tabs in the same frame; Undo of a BPM
    // change can also occur on ROUTE. Compare canonical timing on any edit.
    if (mayChangeTempo && uiAction.changedChart &&
        context_.session.TempoMap()!=beforeTempo) {
        context_.sets.SyncSongTiming(uiAction.historyOperation);
        if (context_.sets.TempoMutationPending())
            context_.session.StopPreviewForTempoChange();
    }
    if (context_.sets.MutationBusy()) return;
    // ROUTE owns comparison selection; SET owns shared timing and metadata.
    {
        const bool mayEditTempo=input.editor.tempoValue.has_value() || input.editor.tempoAdd ||
            input.editor.tempoRemove;
        const auto beforeTempo=mayEditTempo ? context_.session.TempoMap()
            : std::vector<core::TempoMarker>{};
        context_.sets.HandleControls(input.editor);
        if (mayEditTempo && (context_.sets.TempoMutationPending() ||
                context_.session.TempoMap()!=beforeTempo))
            context_.session.StopPreviewForTempoChange();
        if (context_.clock) now = context_.clock();
    }

    if (context_.sets.MutationBusy() || context_.files.Busy()) return;
    switch (ChooseEditorCommand(input)) {
        case EditorFileCommand::NewDraft:
            context_.files.NewDraft();
            break;
        case EditorFileCommand::OpenChart:
            context_.files.RequestOpen(now,context_.error);
            break;
        case EditorFileCommand::AttachAudio:
            context_.files.RequestAttachAudio(now);
            break;
        case EditorFileCommand::Save:
            context_.files.RequestSave(false,now);
            break;
        case EditorFileCommand::SaveAs:
            context_.files.RequestSave(true,now);
            break;
        case EditorFileCommand::TestPlay:
            if (context_.ui.tab != EditorTab::Route) return;
            context_.session.RequestTest(now,context_.files.WorkspaceViewRevision(),context_.error);
            return;
        case EditorFileCommand::None:
            break;
    }
}

bool EditorScreenActions::PollTest(bool allow,double now) {
    return context_.session.PollTest(allow && !context_.sets.ImportBusy() && !context_.sets.MutationBusy() && !context_.files.Busy() &&
        context_.ui.tab==EditorTab::Route,context_.testTarget,now,
        context_.files.WorkspaceViewRevision(),context_.error);
}

} // namespace locus::app
