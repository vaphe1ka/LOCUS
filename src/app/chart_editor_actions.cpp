#include "app/chart_editor_layout.h"
#include "app/editor_pattern_actions.h"
#include "app/editor_timeline_actions.h"

#include <algorithm>
#include <string>

namespace locus::app {
using namespace detail;
namespace {

// Keyboard and button Undo/Redo must apply the same tick-domain selection
// cleanup. Otherwise a mouse Undo after a grid change leaves a stale range.
void ApplyHistoryAction(core::ChartEditor& draft, EditorUiState& ui,
                        bool undo, EditorUiAction& action) {
    const int beforeTicks = draft.Data().route.ticksPerBeat;
    const bool changed = undo ? draft.Undo() : draft.Redo();
    action.changedChart = changed;
    if (changed)
        action.historyOperation = undo ? EditorHistoryOperation::Undo
                                       : EditorHistoryOperation::Redo;
    ui.feedback = changed
        ? (undo ? "UNDO APPLIED" : "REDO APPLIED")
        : (undo ? "NOTHING TO UNDO" : "NOTHING TO REDO");
    ui.feedbackError = !changed;
    if (changed && beforeTicks != draft.Data().route.ticksPerBeat) {
        ui.rangeFirst = ui.rangeLast = -1;
        ui.draggingTimeline = false;
    } else if (changed && ui.HasRange() &&
               ui.rangeLast >= draft.Data().route.lengthBeats) {
        ui.rangeFirst = ui.rangeLast = -1;
    }
}
} // namespace

EditorUiAction ApplyEditorControls(core::ChartEditor& draft, EditorUiState& ui,
                                  const EditorControls& input) {
    EditorUiAction action;
    const auto notice = [&](const char* message, bool error = false) {
        ui.feedback = message;
        ui.feedbackError = error;
    };

    // Comparison picker owns its mouse and keyboard input until dismissed.
    // A click outside it may close the popup, but must NEVER trigger a
    // direction change, transport action or destructive pattern command.
    // EditorSetController handles the picker after this pure editing pass.
    if (ui.tab == EditorTab::Route &&
        (ui.comparisonPickerOpen || input.compareAction!=ComparePickerAction::None))
        return action;

    // The fixed, whole-song strip owns pointer dragging on every editor tab.
    // A seek only moves the editor cursor; it never authors or selects notes.
    if (ui.draggingSongOverview) {
        if (input.mouseHeld || input.mouseReleased)
            editor_timeline::SeekSongOverview(draft, ui, input.mouse.x);
        if (input.mouseReleased || !input.mouseHeld)
            ui.draggingSongOverview = false;
        return action;
    }
    if (input.mouseClick && Hit(OverviewBounds(ui), input.mouse)) {
        ui.draggingSongOverview = input.mouseHeld;
        editor_timeline::SeekSongOverview(draft, ui, input.mouse.x);
        return action;
    }

    // SET is a library-management tab: note keys, undo and the timeline
    // must not modify the current chart while managing its difficulties.
    if (ui.tab == EditorTab::Set) {
        ui.draggingTimeline = false;
        action.previewToggle |= input.previewToggle;
        action.previewRestart |= input.previewRestart;
        action.previewStop |= input.previewStop;
        return action;
    }

    // Direction commands are independent of pointer geometry.
    // Staging an exact time alone never authors a note.
    const auto placeHeading = [&](core::Heading heading) {
        if (ui.pendingExactPlacementTimeMs) {
            const bool changed = draft.PutTurnAtTimeMs(
                *ui.pendingExactPlacementTimeMs, heading);
            ui.pendingExactPlacementTimeMs.reset();
            return changed;
        }
        return draft.SetOutgoingHeading(heading);
    };

    // Native direction pad and start-heading controls are pure commands.
    // The core chart editor is the only author of route and undo history.
    if (ui.tab == EditorTab::Route && input.placeHeading) {
        const bool changed = placeHeading(*input.placeHeading);
        action.changedChart = changed;
        if (!changed) notice("NO CHANGE - NOTE ALREADY EXISTS", true);
        return action;
    }
    if (ui.tab == EditorTab::Route && input.rotateStartHeading) {
        draft.RotateHeading45(input.rotateStartHeading > 0 ? 1 : -1);
        action.changedChart = true;
        return action;
    }

    // Undo/redo also cover field edits, history of notes and grid changes.
    if (input.undo || input.redo) {
        ui.pendingExactPlacementTimeMs.reset();
        ApplyHistoryAction(draft, ui, input.undo, action);
        return action;
    }

    if (input.snapMore || input.snapLess) {
        editor_timeline::ChangeSnap(draft, ui, input.snapMore ? 1 : -1, action);
        return action;
    }

    editor_pattern::Commands commands;
    commands.copy = input.copyRange;
    commands.cut = input.cutRange;
    commands.paste = input.pasteRange;
    commands.mirrorH = input.mirrorHorizontal;
    commands.mirrorV = input.mirrorVertical;
    commands.rotateCW = input.rotateClockwise;
    commands.rotateCCW = input.rotateCounterclockwise;
    commands.deleteTurns = input.removeTurn;

    if (input.mouseClick) {
        ui.draggingTimeline = false;
        const Vector2 mouse = input.mouse;
        if (Hit(TimelineBounds(ui),mouse))
            editor_timeline::BeginSelection(draft,ui,input);
    }

    editor_timeline::UpdateNavigation(draft, ui, input);

    editor_pattern::Apply(draft,ui,input,commands,action);
    editor_timeline::ApplyWheel(draft, input.mouseWheel);
    action.previewToggle |= input.previewToggle;
    action.previewRestart |= input.previewRestart;
    action.previewStop |= input.previewStop;
    return action;
}

} // namespace locus::app
