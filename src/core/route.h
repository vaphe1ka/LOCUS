#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace locus::core {

// Authored directions are absolute screen/world compass headings.
enum class Heading {
    Up, Right, Down, Left,
    UpRight, DownRight, DownLeft, UpLeft
};
bool ValidHeading(Heading heading) noexcept;
bool IsDiagonal(Heading heading) noexcept;
// Each tick advances one unit of Euclidean distance in all eight directions.
// Render-world coordinates are scaled by ticksPerBeat.
// Compass transforms are used by heading rotation and pattern mirroring.
Heading RotateHeading(Heading heading, int eighthTurns) noexcept;
Heading MirrorHeadingHorizontal(Heading heading) noexcept; // Left <-> Right.
Heading MirrorHeadingVertical(Heading heading) noexcept;   // Up <-> Down.
bool IsOppositeHeading(Heading incoming, Heading outgoing) noexcept;
unsigned HeadingArrowMask(Heading heading) noexcept;
std::optional<Heading> HeadingFromArrowMask(unsigned keys) noexcept;

struct Cell {
    int x = 0;
    int y = 0;
};

// Chart start/grid cells are integral; the continuous route is not.
// Normalized diagonal junctions can lie between editor-grid nodes.
struct GridPoint {
    double x = 0.0;
    double y = 0.0;
};

// Editing uses exact integer musical-grid ticks for snapping. Persistent
// notes use absolute song time in whole milliseconds instead: neither BPM
// nor later grid-density changes modify their timestamp.
constexpr std::int64_t kNoTimeMs = std::numeric_limits<std::int64_t>::min();
struct TurnEvent {
    int beat = 0; // cached tick index for route/editor indexing
    Heading direction = Heading::Up; // Absolute outgoing direction at this tick.
    std::int64_t timeMs = kNoTimeMs; // authoritative song position if specified
};

// Grid size is the author-facing number of cells along the square's side.
// It determines editor-grid and clipped gameplay-camera density, never
// constrains the infinite route or causes world-space wrapping.
constexpr int kMinGridSize = 2;
constexpr int kMaxGridSize = 16;

// Song-wide absolute timeline. The first marker is beat zero; each next
// marker changes BPM at its exact millisecond and starts a NEW local measure.
// The music timestamps remain authoritative; a non-beat-aligned BPM marker
// reserves the previous section's fractional remainder of a tick index.
// Earlier time uses the first BPM, later time uses the final BPM.
struct TempoMarker {
    std::int64_t timeMs = 0;
    double bpm = 120.0;
};
inline bool operator==(const TempoMarker& a, const TempoMarker& b) noexcept {
    return a.timeMs == b.timeMs && a.bpm == b.bpm;
}
inline bool operator!=(const TempoMarker& a, const TempoMarker& b) noexcept {
    return !(a == b);
}

struct Chart {
    double bpm = 120.0; // musical BPM, NEVER multiplied when changing the grid
    // All turn indices, firstBeat and lengthBeats are in integer ticks.
    // 1 tick = 1/ticksPerBeat musical beat; old charts use 1.
    std::vector<TempoMarker> tempoMap; // Empty = legacy single BPM at offsetMs.
    int ticksPerBeat = 1;
    int snapDivision = 1; // editor lines/placement per musical beat
    int gridWidth = 8;
    int gridHeight = 8;
    Cell start{3, 3};
    Heading initialHeading = Heading::Right;
    // Inclusive first tick / exclusive end tick in song-aligned ruler.
    // firstBeat may be negative if audio precedes a positive offset.
    int firstBeat = 0;
    int lengthBeats = 32;
    std::vector<TurnEvent> turns;
};

// First direct reversal in authored chronological order, including the
// initial heading. Geometry/codec remain able to represent legacy charts.
std::optional<std::size_t> FirstReversal(const Chart& chart) noexcept;
std::optional<std::size_t> FirstReversal(Heading initial,
    const std::vector<TurnEvent>& turns) noexcept;

// Exact stored time if supplied; otherwise derive from authoring tick.
std::int64_t EventTimeMs(const Chart& chart, const TurnEvent& note,
                         double offsetSeconds) noexcept;
// Project an absolute song timestamp onto the editor's integer tick lattice.
int TickAtTimeMs(double bpm, int ticksPerBeat, double offsetSeconds,
                 std::int64_t timeMs) noexcept;


struct RouteStep {
    GridPoint from;
    GridPoint to;
    Heading heading;
    bool wraps = false; // Always false: world geometry is unbounded.
    int gridWidth = 8;
    int gridHeight = 8;
};

// Built-in 120 BPM demo route with a locally generated, original click track.
Chart MakeDemoChart();

// Pure deterministic eight-way route on an infinite plane: turn on tick
// boundaries, then advance one Euclidean unit (diagonal axes use 1/sqrt(2)).
// No wrapping,
// teleportation, camera limits or connection to the editor grid dimensions.
// Input/judgements never influence the route.
// Throws std::out_of_range outside [chart.firstBeat, chart.lengthBeats).
// P[chart.firstBeat] is chart.start, and each beat is one outgoing step.
Heading IncomingHeadingAt(const Chart& chart, int beat);
// Only authored turn junctions touched by the CURRENT one-bar route preview.
// A turn at beat N first lights when the visible line reaches P[N] from
// step N-1; it stops lighting once that segment scrolls out of the preview.
// This is NOT a persistent history of cells the character visited.
struct PreviewTurnPoint {
    GridPoint position;
    int beat = 0;
};
std::vector<PreviewTurnPoint> PreviewTurnPoints(
    const Chart& chart, double fractionalBeat, int lookaheadBeats);
RouteStep SampleRouteStep(const Chart& chart, int beat);

// Samples an inclusive interval in O(turns before end + visible ticks),
// instead of resampling the full chart for every visible line segment.
// The returned steps share the exact same model-space geometry as
// SampleRouteStep; callers must not store them across chart edits.
// Throws std::out_of_range for invalid/empty intervals or outside chart.
std::vector<RouteStep> SampleRouteWindow(const Chart& chart, int firstBeat,
                                         int lastBeat);

} // namespace locus::core
