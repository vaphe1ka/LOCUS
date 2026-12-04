#include "core/chart_editor.h"
#include "core/utf8.h"
#include "core/judgement.h"
#include "core/route.h"

#include <cmath>
#include <iostream>
#include <limits>

using namespace locus::core;

namespace {

bool Check(bool ok, const char* name) {
    if (!ok) std::cerr << "CHART_EDITOR_FAIL " << name << '\n';
    return ok;
}

} // namespace

int main() {
    bool ok = true;
    {
        ChartEditor restricted;
        restricted.SetRejectReversals(true);
        restricted.SelectBeat(2);
        const auto revision=restricted.RouteRevision();
        ok &= Check(!restricted.PutTurn(Heading::Left) && restricted.ReversalRejected() &&
            restricted.RouteRevision()==revision && !restricted.CanUndo(),"reject initial cardinal reversal transactionally");
        ok &= Check(restricted.PutTurn(Heading::UpRight),"allow 45-degree turn");
        restricted.SelectBeat(4);
        ok &= Check(!restricted.PutTurnAtTimeMs(2000,Heading::DownLeft),"reject exact diagonal reversal");
        ok &= Check(restricted.PutTurn(Heading::Left),"allow 135-degree turn");
        restricted.SelectBeat(2);
        ok &= Check(!restricted.RemoveTurn(),"reject deletion that joins opposite neighbors");
        ok &= Check(!restricted.SetOutgoingHeading(Heading::Right),"reject replacement opposite to next turn");
        restricted.SelectBeat(1);
        ChartEditor::Pattern pattern;
        pattern.span=1;
        pattern.notes={{0,Heading::Left}};
        ok &= Check(!restricted.PasteTurns(1,pattern),"reject opposite paste boundary");
        ok &= Check(!FirstReversal(restricted.Data().route),"valid authored route remains unchanged");
        LoadedChart legacy;
        legacy.route.turns={{2,Heading::Left},{4,Heading::Up}};
        restricted.Load(legacy);
        ok &= Check(FirstReversal(restricted.Data().route)==0,"legacy routes remain readable");
        restricted.SelectBeat(2);
        ok &= Check(restricted.SetOutgoingHeading(Heading::DownRight) &&
            !FirstReversal(restricted.Data().route),"repair a legacy reversal in place");
    }
    ChartEditor draft;
    ok &= Check(draft.Data().route.lengthBeats == 32 &&
                draft.Data().route.turns.empty() && !draft.Dirty() &&
                draft.Data().route.gridWidth == 8 &&
                draft.Data().route.gridHeight == 8 &&
                draft.Data().route.start.x == 3 &&
                draft.Data().route.start.y == 3 &&
                draft.Data().offsetSeconds == 0.0,
                "fresh draft defaults to 8x8 square and automatic origin");

    ok &= Check(draft.ChangeBpm(5) && draft.Data().route.bpm == 125.0 &&
                draft.ChangeOffsetMs(150) &&
                std::abs(draft.Data().offsetSeconds - 0.15) < 1e-9,
                "BPM and milliseconds are editable");
    ok &= Check(draft.ChangeOffsetMs(-180) &&
                std::abs(draft.Data().offsetSeconds + 0.03) < 1e-9,
                "negative millisecond preroll");
    ok &= Check(draft.SetStart({3, 0}) && !draft.SetStart({8, 0}),
                "internal legacy start setter still honours 8x8 bounds");
    ok &= Check(!draft.SetGridSize(8, 6) &&
                !draft.SetGridSize(17, 17),
                "square-only visible size rejects rectangles and invalid dimensions");
    ok &= Check(draft.SetGridSize(12, 12) &&
                draft.Data().route.gridWidth == 12 &&
                draft.Data().route.gridHeight == 12 &&
                draft.Data().route.start.x == 5 &&
                draft.Data().route.start.y == 5,
                "one square size automatically sets both dimensions and origin");
    ok &= Check(draft.SetGridSize(4, 4) &&
                draft.Data().route.gridWidth == 4 &&
                draft.Data().route.gridHeight == 4 &&
                draft.Data().route.start.x == 1 &&
                draft.Data().route.start.y == 1,
                "shrinking square no longer requires editing hidden coordinates");
    draft.RotateHeading(-1);
    ok &= Check(draft.Data().route.initialHeading == Heading::Up,
                "left heading rotation");

    draft.SelectBeat(5);
    draft.PutTurn(Heading::Right);
    draft.SelectBeat(2);
    draft.PutTurn(Heading::Left);
    ok &= Check(draft.Data().route.turns.size() == 2 &&
                draft.Data().route.turns[0].beat == 2 &&
                draft.Data().route.turns[1].beat == 5,
                "events inserted in beat order");
    draft.PutTurn(Heading::Right);
    ok &= Check(draft.Data().route.turns.size() == 2 &&
                draft.Data().route.turns[0].direction == Heading::Right,
                "same-beat turn replaces rather than duplicates");
    ok &= Check(!draft.MoveTurn(3), "moving onto an occupied beat is blocked");
    ok &= Check(draft.MoveTurn(1) && draft.SelectedBeat() == 3 &&
                draft.Data().route.turns[0].beat == 3,
                "move the selected turn one beat");
    ok &= Check(draft.RemoveTurn() && draft.Data().route.turns.size() == 1 &&
                !draft.RemoveTurn(), "remove selected event exactly once");
    ok &= Check(draft.SetSongDuration(24.0) &&
                draft.Data().route.lengthBeats == 51 &&
                draft.SelectBeat(50) && !draft.SelectBeat(51),
                "full song length automatically sets the editable timeline");
    const auto routeBefore = SampleRouteStep(draft.Data().route, 5);
    draft.SelectBeat(5);
    draft.PutTurn(Heading::Left);
    const auto routeAfter = SampleRouteStep(draft.Data().route, 5);
    ok &= Check(routeBefore.heading != routeAfter.heading &&
                draft.Dirty(), "preview route recalculates from edited events");

    LoadedChart loaded;
    loaded.route = MakeDemoChart();
    loaded.title = "Loaded Song";
    loaded.offsetSeconds = 0.125;
    draft.Load(loaded);
    ok &= Check(!draft.Dirty() && draft.SelectedBeat() == 0 &&
                draft.Data().route.turns.size() == 9 &&
                std::abs(draft.Data().offsetSeconds * 1000.0 - 125.0) < 1e-9,
                "load an existing chart without changing its timing");
    ok &= Check(draft.ChangeOffsetMs(10) &&
                std::abs(draft.Data().offsetSeconds - 0.135) < 1e-9,
                "loaded seconds edited as millisecond increments");
    draft.NewDraft();
    ok &= Check(!draft.Dirty() && draft.Data().route.turns.empty() &&
                draft.Data().offsetSeconds == 0.0,
                "new draft resets controls without hidden chart events");

    // Direct text-field setters: no repeated +/- clicking or drifting offsets.
    ok &= Check(draft.SetBpm(137.5) && draft.Data().route.bpm == 137.5,
                "typed decimal BPM replaces the previous value");
    ok &= Check(draft.SetBpm(400.0) && draft.Data().route.bpm == 400.0 &&
                draft.ChangeBpm(1) && draft.Data().route.bpm == 401.0 &&
                draft.SetBpm(1200.5) && draft.Data().route.bpm == 1200.5,
                "400 BPM and higher values are accepted without an arbitrary 300 cap");
    ok &= Check(!draft.SetBpm(0.0) && !draft.SetBpm(-20.0) &&
                !draft.SetBpm(std::numeric_limits<double>::infinity()) &&
                !draft.ChangeBpm(-2000),
                "nonpositive and nonfinite BPM values remain invalid");
    ok &= Check(draft.SetOffsetMs(-175) &&
                    std::abs(draft.Data().offsetSeconds + 0.175) < 1e-10 &&
                    !draft.SetOffsetMs(-175.25),
                "typed millisecond offset must be whole-number and can be negative");
    ok &= Check(!draft.SetOffsetMs(4000000.0) &&
                    draft.SetSongDuration(10.0) &&
                    draft.Data().route.lengthBeats > 64,
                "song duration, not manual length, controls chart extent");
    draft.SelectBeat(63);
    draft.PutTurn(Heading::Left);
    const int protectedEnd = draft.Data().route.lengthBeats;
    ok &= Check(!draft.SetSongDuration(1.0) &&
                    draft.Data().route.lengthBeats == protectedEnd &&
                    draft.Data().route.turns.back().beat == 63,
                "shorter songs cannot silently strand authored turns");
    ok &= Check(draft.SetTitle("Typed title") &&
                    draft.Data().title == "Typed title" &&
                    !draft.SetTitle("   "),
                "typed title is stored and empty titles rejected");

    const std::string russian = u8"Сложность Ёжик 🎵";
    const std::string truncated = russian.substr(0, russian.size() - 1);
    ok &= Check(draft.SetTitle(russian) && draft.Data().title == russian &&
                !draft.SetTitle(truncated) &&
                draft.Data().title == russian,
                "chart accepts Cyrillic but rejects malformed UTF-8");
    std::string hundred;
    for (int i = 0; i < 100; ++i) hundred += u8"я";
    ok &= Check(draft.SetTitle(hundred) &&
                utf8::Count(draft.Data().title) == 100 &&
                !draft.SetTitle(hundred + u8"я") &&
                utf8::Truncate(u8"Привет", 5) == u8"Пр...",
                "name length and truncation count Unicode characters");

    // Ctrl+arrow navigation jumps four beats (one 4/4 bar), with edge
    // clamping and no accidental modification of the saved chart.
    draft.NewDraft();
    ok &= Check(draft.StepSelection(4) && draft.SelectedBeat() == 4 &&
                draft.StepSelection(4) && draft.SelectedBeat() == 8 &&
                draft.StepSelection(-4) && draft.SelectedBeat() == 4,
                "Ctrl+arrows move the selection by four beats");
    ok &= Check(draft.StepSelection(-100) && draft.SelectedBeat() == 0 &&
                !draft.StepSelection(-4) && draft.StepSelection(100) &&
                draft.SelectedBeat() == 31 && !draft.StepSelection(4) &&
                !draft.Dirty(), "bar navigation clamps at both edges and stays non-destructive");

    // 173765 is an offset in milliseconds, not an excessively large BPM.
    // Space on beat 16 should seek to the correct *song* time.
    draft.NewDraft();
    ok &= Check(draft.SetBpm(120.0) && draft.SetOffsetMs(173765.0),
                "173765 ms is a valid offset");
    draft.SelectBeat(16);
    ok &= Check(std::abs(draft.AudioSecondsAtBeat(0) - 173.765) < 1e-9 &&
                std::abs(draft.AudioSecondsAtBeat(16) - 181.765) < 1e-9,
                "selected beat maps to the correct audio timestamp");
    ok &= Check(draft.SetStart({0, 3}) &&
                SampleRouteStep(draft.Data().route, 0).from.x == 0 &&
                SampleRouteStep(draft.Data().route, 0).from.y == 3,
                "new starting cell is used by actual route geometry");

    // Re-reading a just-saved chart must not behave like opening another
    // document: the selected beat and Undo/Redo session must survive.
    ChartEditor savedSession;
    savedSession.NewDraft();
    savedSession.SelectBeat(19);
    savedSession.PutTurn(Heading::Left);
    const auto onDisk = savedSession.Data();
    ok &= Check(savedSession.Dirty() && savedSession.CanUndo(),
                "newly-authored turn is undoable before save");
    savedSession.ApplySavedChart(onDisk);
    ok &= Check(savedSession.SelectedBeat() == 19 &&
                !savedSession.Dirty() && savedSession.CanUndo(),
                "saving does not rewind selected beat or clear undo history");
    ok &= Check(savedSession.Undo() && savedSession.Dirty() &&
                savedSession.Redo() && !savedSession.Dirty() &&
                savedSession.SelectedBeat() == 19,
                "undo and redo still work around saved revision");

    // Empty leading/trailing tick marks are not part of copied content.
    ChartEditor boundedCopy;
    boundedCopy.NewDraft();
    boundedCopy.SelectBeat(5);
    boundedCopy.PutTurn(Heading::Left);
    boundedCopy.SelectBeat(8);
    boundedCopy.PutTurn(Heading::Right);
    const auto clipped = boundedCopy.CopyTurns(0, 11);
    ok &= Check(clipped.span == 4 && clipped.notes.size() == 2 &&
                clipped.notes[0].beat == 0 && clipped.notes[1].beat == 3,
                "clipboard starts at first turn and keeps only internal rests");
    ok &= Check(boundedCopy.PasteTurns(15, clipped) &&
                boundedCopy.Data().route.turns[2].beat == 15 &&
                boundedCopy.Data().route.turns[3].beat == 18,
                "paste aligns first note exactly to selected destination");
    const auto noNotes = boundedCopy.CopyTurns(10, 11);
    ok &= Check(noNotes.span == 0 && noNotes.notes.empty(),
                "empty selection copies no leading padding or phantom pattern");

    // A range-based pattern copies relative notes, including gaps, rather than
    // copying the entire chart. All group edits must be a single undo step.
    ChartEditor group;
    group.NewDraft();
    group.MarkSaved();
    group.SelectBeat(2);
    group.PutTurn(Heading::Left);
    group.SelectBeat(4);
    group.PutTurn(Heading::Right);
    group.SelectBeat(8);
    group.PutTurn(Heading::Left);
    const auto pattern = group.CopyTurns(2, 5);
    ok &= Check(pattern.span == 3 && pattern.notes.size() == 2 &&
                pattern.notes[0].beat == 0 && pattern.notes[1].beat == 2,
                "pattern copy stores source span and relative note positions");
    ok &= Check(!group.PasteTurns(30, pattern) &&
                group.Data().route.turns.size() == 3,
                "out-of-range paste is atomic");
    ok &= Check(group.PasteTurns(12, pattern) &&
                group.Data().route.turns.size() == 5 &&
                group.Data().route.turns[3].beat == 12 &&
                group.Data().route.turns[4].beat == 14,
                "pattern paste preserves rests and sorted notes");
    ok &= Check(group.MirrorTurnsHorizontal(12, 14) &&
                group.Data().route.turns[3].direction == Heading::Right &&
                group.Data().route.turns[4].direction == Heading::Left,
                "horizontal mirror swaps absolute Left/Right");
    ok &= Check(group.Undo() &&
                group.Data().route.turns[3].direction == Heading::Left &&
                group.Data().route.turns[4].direction == Heading::Right &&
                group.Redo() &&
                group.Data().route.turns[3].direction == Heading::Right,
                "undo and redo reflect the group atomically");
    ok &= Check(group.ShiftTurns(12, 14, 1) &&
                group.Data().route.turns[3].beat == 13 &&
                group.Data().route.turns[4].beat == 15,
                "group shift moves all notes by one beat");
    group.SelectBeat(16);
    group.PutTurn(Heading::Left);
    ok &= Check(!group.ShiftTurns(13, 15, 1) &&
                group.Data().route.turns[4].beat == 15 &&
                group.Data().route.turns[5].beat == 16,
                "collision with notes outside selection rejects entire shift");
    ok &= Check(group.DeleteTurns(13, 15) &&
                group.Data().route.turns.size() == 4 &&
                group.Undo() && group.Data().route.turns.size() == 6,
                "delete range is reversible in one undo operation");
    ok &= Check(group.Undo() && group.Data().route.turns.size() == 5 &&
                group.Undo() && group.Data().route.turns[3].beat == 12 &&
                group.Data().route.turns[4].beat == 14,
                "multiple undo steps restore earlier pattern positions");
    ok &= Check(group.SetGridSize(12, 12) && group.Undo() &&
                group.Data().route.gridWidth == 8 &&
                group.Redo() && group.Data().route.gridWidth == 12,
                "undo and redo also cover ordinary field edits");
    ChartEditor saved;
    saved.NewDraft();
    saved.PutTurn(Heading::Left);
    saved.MarkSaved();
    saved.PutTurn(Heading::Right);
    ok &= Check(saved.Dirty() && saved.Undo() && !saved.Dirty() &&
                saved.Redo() && saved.Dirty(),
                "undo to last saved revision restores clean status");

    ChartEditor autoTimeline;
    ok &= Check(autoTimeline.SetSongDuration(10.0) &&
                autoTimeline.Data().route.firstBeat == 0 &&
                autoTimeline.Data().route.lengthBeats == 20,
                "audio duration automatically sets 20 beats at 120 BPM");
    ok &= Check(autoTimeline.SetOffsetMs(2500.0) &&
                autoTimeline.Data().route.firstBeat == -5 &&
                autoTimeline.Data().route.lengthBeats == 15 &&
                autoTimeline.SelectBeat(-3),
                "positive offset exposes selectable negative beats in song");
    autoTimeline.PutTurn(Heading::Left);
    ok &= Check(autoTimeline.CopyTurns(-5, -2).notes.size() == 1 &&
                autoTimeline.Data().route.turns[0].beat == -3,
                "pattern editing supports pre-offset negative beat turn");
    ok &= Check(autoTimeline.SetBpm(240.0) &&
                autoTimeline.Data().route.firstBeat == -10 &&
                autoTimeline.Data().route.lengthBeats == 30 &&
                autoTimeline.Undo() &&
                autoTimeline.Data().route.firstBeat == -5 &&
                autoTimeline.Data().route.lengthBeats == 15,
                "BPM reflows full song and Undo restores calculated boundaries");

    ChartEditor compass;
    compass.NewDraft();
    ok &= Check(compass.SetOutgoingHeading(Heading::UpRight) &&
                compass.SelectedTurn() &&
                compass.SelectedTurn()->direction == Heading::UpRight &&
                SampleRouteStep(compass.Data().route, 0).heading == Heading::UpRight,
                "compass authors absolute outgoing up-right");
    ok &= Check(!compass.SetOutgoingHeading(Heading::UpRight) &&
                compass.SelectedTurn()->direction == Heading::UpRight,
                "selecting the same outgoing direction does not duplicate a note");
    compass.SelectBeat(1);
    ok &= Check(compass.SetOutgoingHeading(Heading::Down) &&
                compass.SelectedTurn()->direction == Heading::Down &&
                compass.MirrorTurnsHorizontal(0, 1) &&
                compass.Data().route.turns[0].direction == Heading::UpLeft &&
                compass.Data().route.turns[1].direction == Heading::Down,
                "horizontal reflection flips x component of absolute headings");
    ok &= Check(compass.Undo() &&
                compass.Data().route.turns[0].direction == Heading::UpRight &&
                compass.Redo() &&
                compass.Data().route.turns[0].direction == Heading::UpLeft,
                "mirror operation is one undo/redo transaction");
    compass.RotateHeading45(1);
    ok &= Check(compass.Data().route.initialHeading == Heading::DownRight &&
                !compass.SetOutgoingHeading(Heading::Down) &&
                SampleRouteStep(compass.Data().route, 1).heading == Heading::Down,
                "changing initial heading leaves absolute authored notes unchanged");

    ChartEditor repeatEditor;
    repeatEditor.NewDraft();
    repeatEditor.SelectBeat(2);
    ok &= Check(repeatEditor.SetOutgoingHeading(Heading::Right) &&
                repeatEditor.SelectedTurn() &&
                repeatEditor.SelectedTurn()->direction == Heading::Right &&
                SampleRouteStep(repeatEditor.Data().route, 2).heading == Heading::Right,
                "same incoming direction creates a scored straight note");
    repeatEditor.SelectBeat(3);
    ok &= Check(repeatEditor.SetOutgoingHeading(Heading::Right) &&
                !repeatEditor.SetOutgoingHeading(Heading::Right) &&
                repeatEditor.Data().route.turns.size() == 2 &&
                repeatEditor.RemoveTurn() && repeatEditor.Undo() &&
                repeatEditor.Data().route.turns.size() == 2,
                "successive straight notes are distinct; DEL and undo are explicit");

    ChartEditor reverseEditor;
    reverseEditor.NewDraft();
    ok &= Check(reverseEditor.SelectBeat(2) &&
                reverseEditor.SetOutgoingHeading(Heading::Left) &&
                reverseEditor.SelectedTurn() &&
                reverseEditor.SelectedTurn()->direction == Heading::Left &&
                SampleRouteStep(reverseEditor.Data().route, 2).heading == Heading::Left &&
                std::abs(SampleRouteStep(reverseEditor.Data().route, 2).to.x -
                         SampleRouteStep(reverseEditor.Data().route, 1).from.x) < 1e-10,
                "compass places a 180-degree note and travels backward");
    const auto copiedReverse = reverseEditor.CopyTurns(2, 2);
    ok &= Check(copiedReverse.notes.size() == 1 &&
                copiedReverse.notes[0].direction == Heading::Left &&
                reverseEditor.MirrorTurnsHorizontal(2, 2) &&
                reverseEditor.SelectedTurn()->direction == Heading::Right &&
                reverseEditor.Undo() && reverseEditor.Redo() &&
                reverseEditor.SelectedTurn()->direction == Heading::Right,
                "absolute direction survives copying, mirroring and undo/redo");
    ok &= Check(reverseEditor.SelectBeat(4) &&
                reverseEditor.PasteTurns(4, copiedReverse) &&
                reverseEditor.SelectedTurn() &&
                reverseEditor.SelectedTurn()->direction == Heading::Left &&
                SampleRouteStep(reverseEditor.Data().route, 4).heading == Heading::Left,
                "pasted absolute heading remains unchanged by previous movement");

    ChartEditor mirrors;
    mirrors.SelectBeat(2);
    mirrors.PutTurn(Heading::UpRight);
    mirrors.SelectBeat(4);
    mirrors.PutTurn(Heading::DownLeft);
    ok &= Check(mirrors.MirrorTurnsHorizontal(2, 4) &&
                mirrors.Data().route.turns[0].direction == Heading::UpLeft &&
                mirrors.Data().route.turns[1].direction == Heading::DownRight &&
                mirrors.MirrorTurnsVertical(2, 4) &&
                mirrors.Data().route.turns[0].direction == Heading::DownLeft &&
                mirrors.Data().route.turns[1].direction == Heading::UpRight,
                "horizontal and vertical mirroring reflect independent axes");
    ok &= Check(mirrors.Undo() &&
                mirrors.Data().route.turns[0].direction == Heading::UpLeft &&
                mirrors.Redo() &&
                mirrors.Data().route.turns[0].direction == Heading::DownLeft,
                "each reflection can be undone and redone");

    // Rotating a selected pattern changes *only* outgoing absolute headings.
    // Outside notes and source timestamps cannot move.
    ChartEditor rotation;
    rotation.SelectBeat(2);
    rotation.PutTurn(Heading::Up);
    rotation.SelectBeat(4);
    rotation.PutTurn(Heading::UpRight);
    rotation.SelectBeat(6);
    rotation.PutTurn(Heading::Left);
    const auto before = rotation.Data().route.turns;
    ok &= Check(rotation.RotateTurns(2, 4, 1) &&
                rotation.Data().route.turns[0].direction == Heading::Right &&
                rotation.Data().route.turns[1].direction == Heading::DownRight &&
                rotation.Data().route.turns[2].direction == Heading::Left &&
                rotation.Data().route.turns[0].beat == before[0].beat &&
                rotation.Data().route.turns[1].timeMs == before[1].timeMs,
                "clockwise 90-degree turn rotates only the selected headings");
    ok &= Check(rotation.Undo() &&
                rotation.Data().route.turns[0].direction == Heading::Up &&
                rotation.Data().route.turns[1].direction == Heading::UpRight &&
                rotation.Redo() &&
                rotation.Data().route.turns[1].direction == Heading::DownRight,
                "90-degree pattern rotation is one Undo/Redo transaction");
    ok &= Check(rotation.RotateTurns(2, 4, -1) &&
                rotation.Data().route.turns[0].direction == Heading::Up &&
                rotation.Data().route.turns[1].direction == Heading::UpRight &&
                !rotation.RotateTurns(2, 4, 4) &&
                !rotation.RotateTurns(3, 3, 1) &&
                rotation.Data().route.turns[2].direction == Heading::Left,
                "counterclockwise rotation reverses clockwise; empty/no-op rejected");

    // A 250 BPM chart can gain triplets AFTER authoring without moving
    // existing notes in song time or modifying the musical BPM.
    ChartEditor subdivisions;
    subdivisions.NewDraft();
    ok &= Check(subdivisions.SetBpm(250) && subdivisions.SetOffsetMs(500) &&
                subdivisions.SetSongDuration(10.0) &&
                subdivisions.SelectBeat(5),
                "setup 250 BPM song with integer millisecond offset");
    subdivisions.PutTurn(Heading::Left);
    ok &= Check(subdivisions.Data().route.turns[0].timeMs == 1700,
                "newly placed note stores absolute timeMs, not beat");
    ok &= Check(subdivisions.SetSnapDivision(2) &&
                subdivisions.Data().route.ticksPerBeat == 2 &&
                subdivisions.Data().route.turns[0].beat == 10 &&
                subdivisions.Data().route.turns[0].timeMs == 1700,
                "half-beat grid preserves time of original note");
    ok &= Check(subdivisions.SetSnapDivision(3) &&
                subdivisions.Data().route.bpm == 250 &&
                subdivisions.Data().route.ticksPerBeat == 6 &&
                subdivisions.Data().route.turns[0].beat == 30 &&
                subdivisions.Data().route.turns[0].timeMs == 1700,
                "triplet grid expands LCM ticks but keeps BPM and note time");
    ok &= Check(subdivisions.StepSnapSelection(1) &&
                subdivisions.SelectedBeat() == 32,
                "right-arrow moves to next 1/3 musical-beat grid line");
    subdivisions.PutTurn(Heading::Right);
    ok &= Check(subdivisions.Data().route.turns.size() == 2 &&
                subdivisions.Data().route.turns[1].timeMs == 1780,
                "new triplet note falls exactly 80 ms after existing note at 250 BPM");
    ok &= Check(subdivisions.SetSnapDivision(1) &&
                subdivisions.Data().route.turns[0].timeMs == 1700 &&
                subdivisions.Data().route.turns[1].timeMs == 1780,
                "reducing grid density does not delete off-grid notes");
    ok &= Check(subdivisions.SetBpm(300) &&
                subdivisions.Data().route.bpm == 300 &&
                subdivisions.Data().route.turns[0].timeMs == 1700 &&
                subdivisions.Data().route.turns[1].timeMs == 1780,
                "changing BPM preserves absolute note timestamps");
    ok &= Check(subdivisions.SetOffsetMs(750) &&
                subdivisions.Data().route.turns[0].timeMs == 1700 &&
                subdivisions.Data().route.turns[1].timeMs == 1780 &&
                !subdivisions.SetOffsetMs(750.5),
                "offset changes preserve absolute notes and disallow fractional ms");
    ok &= Check(subdivisions.Undo() &&
                subdivisions.Data().route.turns[0].timeMs == 1700 &&
                subdivisions.Redo() &&
                subdivisions.Data().route.turns[1].timeMs == 1780,
                "undo/redo preserves millisecond timestamps through timing changes");

    // Even a timestamp slightly between grid ticks must be scored at its
    // exact integer ms instead of the nearest visual snap position.
    Chart preciseChart;
    preciseChart.bpm = 250;
    preciseChart.ticksPerBeat = 6;
    preciseChart.turns.push_back({2, Heading::Left, 583});
    TurnJudge exactJudge(preciseChart);
    const auto exactHit = exactJudge.PressHeading(Heading::Left, 0.583);
    ok &= Check(exactHit && exactHit->grade == Grade::Perfect &&
                std::abs(exactHit->timingErrorSeconds) < 1e-12,
                "scoring uses exact stored 583 ms, not 580 ms grid projection");
    exactJudge.ResetFromAudioSeconds(0.581);
    ok &= Check(exactJudge.NextEvent() &&
                exactJudge.NextEvent()->timeMs == 583,
                "TEST beginning at 581ms retains the 583ms note despite snap rounding");
    exactJudge.ResetFromAudioSeconds(0.584);
    ok &= Check(!exactJudge.NextEvent(),
                "TEST beginning after the 583ms note correctly skips it");

    // Many dense notes must NOT be copied into history when placing a
    // single note. The old 64-snapshot implementation retained every
    // note 64 times and made high-density editing progressively heavier.
    LoadedChart large;
    large.title = "dense";
    large.audioPath = "song.mp3";
    large.route.lengthBeats = 30000;
    for (int i = 0; i < 10000; ++i)
        large.route.turns.push_back(
            {i * 2, Heading::Right, static_cast<std::int64_t>(i) * 1000});
    {
        ChartEditor bounded;
        bounded.Load(large);
        for (int i = 0; i < 64; ++i) {
            ok &= Check(bounded.RotateTurns(0, 19998, 1),
                        "whole-chart rotation remains available");
            ok &= Check(bounded.HistoryStoredBytes() <= ChartEditor::kHistoryByteBudget,
                        "large history stays within the per-document budget");
        }
        ok &= Check(bounded.HistoryStoredTurns() < 64U * 20000U &&
                    bounded.Data().route.turns.front().direction == Heading::Right &&
                    bounded.Undo() &&
                    bounded.Data().route.turns.front().direction != Heading::Right &&
                    bounded.Redo() &&
                    bounded.Data().route.turns.front().direction == Heading::Right,
                    "budget evicts oldest edits but preserves latest undo and redo");
    }
    ChartEditor dense;
    dense.Load(large);
    for (int i = 0; i < 40; ++i) {
        ok &= Check(dense.SelectBeat(i * 2 + 1), "dense selection advances");
        dense.PutTurn(Heading::Up);
    }
    ok &= Check(dense.Data().route.turns.size() == 10040 &&
                dense.HistoryStoredTurns() == 40,
                "40 single-note edits retain 40 notes, not 400000 note copies");
    for (int i = 0; i < 40; ++i)
        ok &= Check(dense.Undo(), "dense history can undo every changed note");
    ok &= Check(dense.Data().route.turns.size() == 10000 &&
                dense.HistoryStoredTurns() == 40 &&
                dense.Data().route.turns.back().beat == 19998,
                "dense undo restores all untouched notes without duplicating them");
    for (int i = 0; i < 40; ++i)
        ok &= Check(dense.Redo(), "dense history can redo every changed note");
    ok &= Check(dense.Data().route.turns.size() == 10040 &&
                dense.HistoryStoredTurns() == 40,
                "redo reuses existing patches rather than copying charts");

    const std::size_t beforeMetadata = dense.HistoryStoredTurns();
    ok &= Check(dense.SetTitle("dense version two") &&
                dense.HistoryStoredTurns() == beforeMetadata &&
                dense.Undo() && dense.Data().title == "dense" &&
                dense.Redo() && dense.Data().title == "dense version two",
                "changing title adds no turn storage to Undo/Redo");

    // A global timing edit legitimately changes the entire note lattice:
    // unlike an isolated placement its history owns the full edited range.
    ok &= Check(dense.SetSnapDivision(2) &&
                dense.Data().route.ticksPerBeat == 2 &&
                dense.HistoryStoredTurns() >= beforeMetadata + 20000 &&
                dense.Undo() && dense.Data().route.ticksPerBeat == 1 &&
                dense.Data().route.turns.size() == 10040 &&
                dense.Data().route.turns.back().beat == 19998 &&
                dense.Redo() && dense.Data().route.ticksPerBeat == 2 &&
                dense.Data().route.turns.back().beat == 39996,
                "changing note resolution is a single reversible whole-range edit");

    // Distinct exact timestamps can share a projected musical tick.
    // Refining Snap must project from original milliseconds, not multiply
    // the already rounded old tick.
    {
        LoadedChart source;
        source.route.turns={{2,Heading::Up,1000},{2,Heading::Right,1020},
                            {3,Heading::Down,1500}};
        ChartEditor finer;
        finer.Load(source);
        ok &= Check(finer.SetSongDuration(4.0) &&
                    finer.SelectTurnAtTimeMs(1020) &&
                    finer.SetSnapDivision(24) &&
                    finer.Data().route.turns[0].beat==48 &&
                    finer.Data().route.turns[1].beat==49 &&
                    finer.Data().route.turns[1].timeMs==1020 &&
                    finer.SelectedBeat()==49 &&
                    finer.SelectedTurnTimeMs()==1020,
                    "refining snap separates exact notes without changing time or identity");
        ok &= Check(finer.Undo() && finer.SelectedBeat()==2 &&
                    finer.Data().route.turns[1].timeMs==1020 &&
                    finer.Redo() && finer.SelectedBeat()==49,
                    "snap reprojection undo redo preserves exact selection");
        auto pattern=finer.CopyTurns(49,49);
        ok &= Check(pattern.notes.size()==1 &&
                    !finer.PasteTurns(49,pattern),
                    "refined snap clipboard roundtrips exact timestamp");
        if (!pattern.notes.empty()) {
            pattern.notes.front().direction=Heading::Left;
            ok &= Check(finer.PasteTurns(49,pattern) &&
                        finer.Data().route.turns.size()==3 &&
                        finer.Data().route.turns[1].timeMs==1020 &&
                        finer.Data().route.turns[1].direction==Heading::Left,
                        "paste replaces same timestamp after snap refinement");
            auto malformed=finer.Data();
            malformed.route.turns[1].beat=48;
            ChartEditor inconsistent;
            inconsistent.Load(malformed);
            const auto revision=inconsistent.RouteRevision();
            ok &= Check(!inconsistent.PasteTurns(49,pattern) &&
                        inconsistent.RouteRevision()==revision &&
                        inconsistent.Data().route.turns.size()==3,
                        "paste rejects duplicate timestamp outside touched tick range");
        }
    }

    // Exact-time selection and mutations must never affect the wrong note.
    LoadedChart denseSource;
    denseSource.title = "Exact time selection";
    denseSource.audioPath = "song.wav";
    denseSource.route.turns = {
        {2, Heading::Up, 1000},
        {2, Heading::Right, 1010},
        {3, Heading::Down, 1500}
    };
    ChartEditor exact;
    exact.Load(denseSource);
    ok &= Check(exact.SetSongDuration(4.0) &&
                exact.SelectTurnAtTimeMs(1010) &&
                exact.SelectedBeat() == 2 &&
                exact.SelectedTurnTimeMs() == 1010 &&
                exact.SelectedTurn() &&
                exact.SelectedTurn()->direction == Heading::Right,
                "select exact second note instead of first note in same tick");
    exact.PutTurn(Heading::DownLeft);
    ok &= Check(exact.Data().route.turns.size() == 3 &&
                exact.Data().route.turns[0].direction == Heading::Up &&
                exact.Data().route.turns[0].timeMs == 1000 &&
                exact.Data().route.turns[1].direction == Heading::DownLeft &&
                exact.Data().route.turns[1].timeMs == 1010 &&
                exact.Data().route.turns[2].direction == Heading::Down &&
                exact.HistoryStoredTurns() <= 6,
                "exact heading edit preserves neighboring notes and their times");
    ok &= Check(exact.Undo() &&
                exact.SelectedTurnTimeMs() == 1010 &&
                exact.SelectedTurn() &&
                exact.SelectedTurn()->direction == Heading::Right &&
                exact.Redo() &&
                exact.SelectedTurn() &&
                exact.SelectedTurn()->direction == Heading::DownLeft,
                "Undo/Redo restores exact note identity and direction");
    ok &= Check(exact.RemoveTurn() &&
                exact.Data().route.turns.size() == 2 &&
                exact.Data().route.turns[0].timeMs == 1000 &&
                !exact.SelectedTurnTimeMs() &&
                exact.Undo() &&
                exact.Data().route.turns.size() == 3 &&
                exact.SelectedTurnTimeMs() == 1010,
                "remove second note only and recover it with Undo");
    ok &= Check(exact.SelectBeat(2) &&
                !exact.SelectedTurnTimeMs() &&
                exact.SelectedTurn() &&
                exact.SelectedTurn()->timeMs == 1000,
                "grid navigation drops exact selection in favor of tick");
    ok &= Check(!exact.SelectTurnAtTimeMs(1020),
                "nonexistent time cannot select an adjacent note");
    ChartEditor stale;
    stale.Load(denseSource);
    ok &= Check(stale.SetSongDuration(4.0) &&
                stale.SelectTurnAtTimeMs(1010),
                "exact selected note exists before external chart replacement");
    LoadedChart external = stale.Data();
    external.route.turns.erase(external.route.turns.begin() + 1);
    stale.ApplySavedChart(std::move(external));
    const auto untouchedCount = stale.Data().route.turns.size();
    stale.PutTurn(Heading::Left);
    ok &= Check(!stale.SelectedTurn() &&
                !stale.RemoveTurn() &&
                stale.Data().route.turns.size() == untouchedCount &&
                stale.Data().route.turns[0].timeMs == 1000 &&
                stale.Data().route.turns[0].direction == Heading::Up,
                "stale exact identity cannot silently retarget to another note");
    ok &= Check(stale.SelectBeat(2) &&
                stale.SelectedTurn() &&
                stale.SelectedTurn()->timeMs == 1000,
                "explicit grid selection re-arms normal tick-level editing");
    ChartEditor exactAuthor;
    ok &= Check(exactAuthor.SetSongDuration(4.0) &&
                exactAuthor.PutTurnAtTimeMs(1010, Heading::Right) &&
                exactAuthor.PutTurnAtTimeMs(1000, Heading::Up) &&
                exactAuthor.Data().route.turns.size() == 2 &&
                exactAuthor.Data().route.turns[0].timeMs == 1000 &&
                exactAuthor.Data().route.turns[1].timeMs == 1010 &&
                exactAuthor.Data().route.turns[0].beat ==
                    exactAuthor.Data().route.turns[1].beat &&
                !exactAuthor.PutTurnAtTimeMs(1010, Heading::Right) &&
                exactAuthor.PutTurnAtTimeMs(1010, Heading::Down) &&
                exactAuthor.Data().route.turns.size() == 2 &&
                exactAuthor.Data().route.turns[1].direction == Heading::Down &&
                exactAuthor.Undo() &&
                exactAuthor.Data().route.turns[1].direction == Heading::Right,
                "exact-time authoring inserts or replaces only target event");
    // Time-precise clipboard: two authored events on one grid tick survive
    // copying and pasting into another tick with their 10ms gap intact.
    const auto densePattern = exact.CopyTurns(2, 2);
    ok &= Check(densePattern.span == 1 &&
                densePattern.notes.size() == 2 &&
                densePattern.notes[0].beat == 0 &&
                densePattern.notes[1].beat == 0 &&
                densePattern.notes[0].timeMs == 0 &&
                densePattern.notes[1].timeMs == 10,
                "clipboard carries sub-tick timing instead of dropping it");
    ok &= Check(exact.PasteTurns(5, densePattern) &&
                exact.Data().route.turns.size() == 5 &&
                exact.Data().route.turns[3].timeMs == 2500 &&
                exact.Data().route.turns[4].timeMs == 2510 &&
                exact.Data().route.turns[3].beat == 5 &&
                exact.Data().route.turns[4].beat == 5 &&
                exact.Undo() &&
                exact.Data().route.turns.size() == 3,
                "atomic paste retains two real milliseconds and Undo removes both");
    auto malformedDense = densePattern;
    malformedDense.notes[1].timeMs = 0;
    ok &= Check(!exact.PasteTurns(5, malformedDense) &&
                exact.Data().route.turns.size() == 3,
                "non-increasing same-tick timestamps reject paste atomically");
    ok &= Check(exact.SelectTurnAtTimeMs(1010) &&
                exact.MoveTurn(3) &&
                exact.Data().route.turns[0].timeMs == 1000 &&
                exact.Data().route.turns[2].timeMs == 2510 &&
                exact.Data().route.turns[2].beat == 5 &&
                exact.SelectedTurnTimeMs() == 2510 &&
                exact.Undo() &&
                exact.Data().route.turns[1].timeMs == 1010 &&
                exact.Redo() &&
                exact.Data().route.turns[2].timeMs == 2510 &&
                exact.Undo(),
                "moving exact second note preserves microtiming and history");
    ok &= Check(exact.ShiftTurns(2, 2, 3) &&
                exact.Data().route.turns.size() == 3 &&
                exact.Data().route.turns[0].timeMs == 1500 &&
                exact.Data().route.turns[1].timeMs == 2500 &&
                exact.Data().route.turns[2].timeMs == 2510 &&
                exact.Data().route.turns[1].beat == 5 &&
                exact.Data().route.turns[2].beat == 5 &&
                exact.Undo() &&
                exact.Data().route.turns[0].timeMs == 1000 &&
                exact.Data().route.turns[1].timeMs == 1010,
                "shifting dense range retains 10ms spacing and is one Undo step");
    ChartEditor clash;
    clash.Load(denseSource);
    ok &= Check(clash.SetSongDuration(4.0) &&
                clash.SelectTurnAtTimeMs(1500) &&
                !clash.MoveTurn(-1) &&
                clash.Data().route.turns.size() == 3 &&
                clash.Data().route.turns[0].timeMs == 1000 &&
                clash.Data().route.turns[2].timeMs == 1500,
                "moving onto an existing exact time rejects atomically");

    // Large interleaved insertions exercise the worst case of the former
    // per-note vector insert loop. Every original timestamp survives; only
    // exact matches may change heading. One undo restores the whole splice.
    {
        LoadedChart source;
        source.route.bpm=120;
        source.route.ticksPerBeat=1;
        source.route.lengthBeats=32770;
        constexpr int count=16384;
        for (int i=1;i<=count;++i)
            source.route.turns.push_back({i,Heading::Right,i*500LL});
        ChartEditor large;
        large.Load(source);
        ChartEditor::Pattern pattern;
        pattern.span=count;
        pattern.ticksPerBeat=1;
        for (int i=0;i<count;++i) {
            pattern.notes.push_back({i,Heading::Left,0});
            pattern.notes.push_back({i,Heading::Up,10});
        }
        const auto initialRevision=large.RouteRevision();
        ok &= Check(large.PasteTurns(1,pattern) &&
                    large.Data().route.turns.size()==2*count &&
                    large.RouteRevision()==initialRevision+1 &&
                    large.HistoryStoredTurns()==3*count,
                    "large timestamp merge is one reversible history transaction");
        bool exact=true;
        for (int i=0;i<count && large.Data().route.turns.size()==2*count;++i) {
            const auto& a=large.Data().route.turns[2*i];
            const auto& b=large.Data().route.turns[2*i+1];
            exact &= a.beat==i+1 && a.timeMs==(i+1)*500LL &&
                a.direction==Heading::Left && b.beat==i+1 &&
                b.timeMs==a.timeMs+10 && b.direction==Heading::Up;
        }
        const auto revision=large.RouteRevision();
        ok &= Check(exact && !large.PasteTurns(1,pattern) &&
                    large.RouteRevision()==revision,
                    "repeat identical bulk paste is a no-op");
        auto invalid=pattern;
        invalid.notes.back().timeMs=499;
        ok &= Check(!large.PasteTurns(1,invalid) &&
                    large.RouteRevision()==revision &&
                    large.Data().route.turns.size()==2*count,
                    "late invalid timestamp cannot partially commit bulk paste");
        ok &= Check(large.Undo() && !large.Dirty() &&
                    large.Data().route.turns.size()==count &&
                    large.Data().route.turns.front().direction==Heading::Right &&
                    large.Data().route.turns.back().timeMs==count*500LL &&
                    large.Redo() && large.Data().route.turns.size()==2*count,
                    "bulk merge Undo/Redo restores old and new intervals");
    }

    {
        ChartEditor counts;
        LoadedChart source;
        source.route.lengthBeats=16;
        source.route.turns={{2,Heading::UpRight,1000},{3,Heading::DownLeft,1500}};
        counts.Load(source);
        const auto& first=counts.DirectionPressCounts();
        const auto expected=CountDirectionPresses(source.route);
        ok &= Check(first==expected && first[0]==1 && first[1]==1 &&
                    first[2]==1 && first[3]==1 && first[4]==1 && first[6]==1,
                    "cached physical direction totals count diagonal components");
        counts.SelectBeat(2);
        ok &= Check(counts.DirectionPressCounts()==expected,
                    "selection leaves authored counts unchanged");
        ok &= Check(counts.SetOutgoingHeading(Heading::Up) &&
                    counts.DirectionPressCounts()==CountDirectionPresses(counts.Data().route) &&
                    counts.DirectionPressCounts()!=expected &&
                    counts.Undo() && counts.DirectionPressCounts()==expected &&
                    counts.Redo() && counts.DirectionPressCounts()!=expected,
                    "edit Undo Redo invalidate direction totals");
        counts.Load(source);
        ok &= Check(counts.DirectionPressCounts()==expected,
                    "document replacement invalidates direction totals");
    }

    if (!ok) return 1;
    std::cout << "CHART_EDITOR_PASS bpm=1 offset_ms=1 turns=1 patches=1\n";
    return 0;
}
