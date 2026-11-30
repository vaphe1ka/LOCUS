#pragma once

#include "app/chart_editor_ui.h"
#include "core/tempo_map.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace locus::app::detail {
constexpr float kVirtualWidth = 960.0f, kVirtualHeight = 540.0f;
constexpr float kGridCenterX = 448.0f, kGridCenterY = 282.0f;
constexpr float kGridMaxSpan = 240.0f;
// Zoomable, note-bearing ruler sits beneath the editor tabs.
// The separate full-song overview is always mapped to actual audio seconds.
constexpr float kTimelineX = 52.0f, kTimelineY = 17.0f;
constexpr float kTimelineWidth = 660.0f, kTimelineHeight = 47.0f;
inline Rectangle TimelineBounds(const EditorUiState& ui) noexcept {
    return ResolveEditorRegion(ui.layout, ui.layout.timeline,
        {kTimelineX, kTimelineY, kTimelineWidth, kTimelineHeight});
}
inline float PlayheadX(const EditorUiState& ui) noexcept {
    const auto bounds = TimelineBounds(ui);
    return bounds.x + bounds.width / 3.0f;
}
// Fallback geometry for deterministic headless canvas fixtures.
constexpr Rectangle kSongOverview{145, 485, 570, 40};
inline Rectangle OverviewBounds(const EditorUiState& ui) noexcept {
    return ResolveEditorRegion(ui.layout, ui.layout.overview, kSongOverview);
}
// Fixed playhead at one third of the ruler; the fractional-beat ruler moves.
constexpr float kPlayheadX = kTimelineX + kTimelineWidth / 3.0f;
constexpr float kZoomPixelsPerBeat[7] = {12, 18, 26, 36, 52, 76, 104};
constexpr int kZoomMax = 6;
constexpr float kDragEdgeZone = 48.0f;
// Repeat a four-beat step quickly after a short delay; accelerate on hold.
constexpr float kBarRepeatDelay = 0.23f;
constexpr float kBarRepeatInterval = 0.075f;
constexpr float kBarRepeatFastInterval = 0.04f;
constexpr int kSnapDivisions[9] = {1, 2, 3, 4, 6, 8, 12, 16, 24};

inline float PixelsPerBeat(const EditorUiState& ui) {
    return kZoomPixelsPerBeat[std::clamp(ui.timelineZoomIndex, 0, kZoomMax)];
}
inline float PixelsPerTick(const EditorUiState& ui, const core::Chart& chart) {
    return PixelsPerBeat(ui) / chart.ticksPerBeat;
}
inline int SnapTick(double rawTick, const core::Chart& chart) {
    const int step = chart.ticksPerBeat / chart.snapDivision;
    const long long snapped = static_cast<long long>(std::llround(rawTick / step)) * step;
    return static_cast<int>(std::clamp(snapped,
        static_cast<long long>(chart.firstBeat),
        static_cast<long long>(chart.lengthBeats - 1)));
}

inline double ViewBeat(const core::ChartEditor& draft, double activeBeat) {
    return std::isfinite(activeBeat)
        ? std::clamp(activeBeat,
                     static_cast<double>(draft.Data().route.firstBeat),
                     static_cast<double>(draft.Data().route.lengthBeats))
        : static_cast<double>(draft.SelectedBeat());
}

// Upper ruler: fixed SONG-TIME scale. A BPM change changes how tightly
// musical grid lines are packed, never the rate at which the ruler scrolls.
// Zoom retains its original meaning at the first BPM.
inline double TimelinePixelsPerSongSecond(
    const EditorUiState& ui, const core::Chart& chart) noexcept {
    return PixelsPerBeat(ui) * chart.bpm / 60.0;
}
inline double TimelineAnchorSeconds(
    const core::ChartEditor& draft, double anchorTick) noexcept {
    const auto& loaded = draft.Data();
    return core::TempoSecondsAtTick(
        loaded.route, loaded.offsetSeconds, anchorTick);
}
// One affine song-time transform per draw or hit-test. Resolving the
// anchor through a variable BPM map is independent of every grid line/note.
struct TimelineProjection {
    double anchorSeconds=0.0;
    double pixelsPerSecond=0.0;
    float playheadX=0.0f;
    float XAtSeconds(double songSeconds) const noexcept {
        return playheadX+static_cast<float>(
            (songSeconds-anchorSeconds)*pixelsPerSecond);
    }
    double SecondsAtX(float x) const noexcept {
        return anchorSeconds+(static_cast<double>(x)-playheadX)/
            std::max(pixelsPerSecond,1e-6);
    }
};
inline TimelineProjection MakeTimelineProjection(
    const core::ChartEditor& draft,const EditorUiState& ui,
    double anchorTick) noexcept {
    return {TimelineAnchorSeconds(draft,anchorTick),
        TimelinePixelsPerSongSecond(ui,draft.Data().route),PlayheadX(ui)};
}
inline float TimelineXAtSeconds(
    const core::ChartEditor& draft,const EditorUiState& ui,
    double anchorTick,double songSeconds) noexcept {
    return MakeTimelineProjection(draft,ui,anchorTick).XAtSeconds(songSeconds);
}
inline double TimelineSecondsAtX(
    const core::ChartEditor& draft,const EditorUiState& ui,
    double anchorTick,float x) noexcept {
    return MakeTimelineProjection(draft,ui,anchorTick).SecondsAtX(x);
}

// Visible segments include the tempo active at the left edge, and exclude
// the marker exactly at the right edge (it owns no interval in the window).
// The first marker also extrapolates backwards for negative preroll.
inline std::pair<std::size_t,std::size_t> TimelineTempoSegments(
    const std::vector<core::TempoMarker>& markers,double from,double to) {
    if (markers.empty() || !(to>from)) return {0,0};
    const auto firstAfter=std::upper_bound(markers.begin(),markers.end(),from,
        [](double seconds,const core::TempoMarker& marker) {
            return seconds<marker.timeMs/1000.0;
        });
    const auto first=firstAfter==markers.begin()?firstAfter:firstAfter-1;
    const auto last=std::lower_bound(first,markers.end(),to,
        [](const core::TempoMarker& marker,double seconds) {
            return marker.timeMs/1000.0<seconds;
        });
    return {static_cast<std::size_t>(first-markers.begin()),
        std::max(static_cast<std::size_t>(last-markers.begin()),std::size_t{1})};
}
inline int TimelineTickAtX(
    const core::ChartEditor& draft, const EditorUiState& ui,
    double anchorTick, float x) {
    const auto& loaded = draft.Data();
    return core::TempoSnapTickAtSeconds(
        loaded.route, loaded.offsetSeconds,
        TimelineSecondsAtX(draft, ui, anchorTick, x));
}

// Hit-test the same authoritative millisecond coordinates DrawTimeline uses.
// A note may lie BETWEEN snap marks; never map a clicked note through a
// snapped tick first. Binary search avoids scanning offscreen chart turns.
inline std::optional<std::int64_t> TimelineNoteTimeAtX(
    const core::ChartEditor& draft, const EditorUiState& ui,
    double anchorTick, float x, float radiusPixels = 7.0f) {
    const auto bounds = TimelineBounds(ui);
    if (x < bounds.x + 8.0f ||
        x > bounds.x + bounds.width - 8.0f) return std::nullopt;
    const auto& loaded = draft.Data();
    const auto& route = loaded.route;
    const auto& turns = route.turns;
    if (turns.empty()) return std::nullopt;
    const auto projection=MakeTimelineProjection(draft,ui,anchorTick);
    const double candidateMs=projection.SecondsAtX(x)*1000.0;
    const auto after = std::lower_bound(
        turns.begin(), turns.end(), candidateMs,
        [&](const core::TurnEvent& turn, double timeMs) {
            return core::EventTimeMs(route, turn, loaded.offsetSeconds) < timeMs;
        });
    float distance = radiusPixels;
    std::optional<std::int64_t> found;
    const auto consider = [&](const core::TurnEvent& event) {
        const std::int64_t timeMs = core::EventTimeMs(
            route, event, loaded.offsetSeconds);
        const float at=projection.XAtSeconds(timeMs/1000.0);
        const float delta = std::abs(at - x);
        if (delta <= distance) {
            distance = delta;
            found = timeMs;
        }
    };
    if (after != turns.end()) consider(*after);
    if (after != turns.begin()) consider(*(after - 1));
    return found;
}

// Fixed legacy bounds remain for deterministic headless input fixtures. The native path supplies a slot.
constexpr float kPreviewLeft = 106.0f;
constexpr float kPreviewRight = 733.0f;
constexpr float kPreviewTop = kTimelineY + kTimelineHeight + 15.0f;
constexpr float kPreviewGap = 8.0f;
constexpr Rectangle kLegacyPreviewArea{
    kPreviewLeft, kPreviewTop, kPreviewRight - kPreviewLeft,
    kSongOverview.y - kPreviewTop - 26.0f};
inline Rectangle PreviewBounds(const EditorUiState& ui) noexcept {
    return ResolveEditorRegion(ui.layout, ui.layout.preview, kLegacyPreviewArea);
}
inline Rectangle ComparisonPreviewBounds(const EditorUiState& ui, int count, int index) noexcept {
    return SquarePreviewPane(PreviewBounds(ui), count, index, kPreviewGap);
}
inline Rectangle ComparisonPreviewBounds(int count, int index) noexcept {
    return SquarePreviewPane(kLegacyPreviewArea, count, index, kPreviewGap);
}
// Conversion helpers for the fixed, song-wide timeline. This scale never
// depends on note zoom, BPM, snap subdivision or the active difficulty.
inline float SongOverviewX(double audioSeconds, double durationSeconds,
                           Rectangle bounds = kSongOverview) noexcept {
    if (!std::isfinite(durationSeconds) || durationSeconds <= 0.0)
        return bounds.x;
    const double progress = std::clamp(audioSeconds / durationSeconds, 0.0, 1.0);
    return bounds.x + static_cast<float>(progress * bounds.width);
}
inline double SongOverviewSeconds(float x, double durationSeconds,
                                  Rectangle bounds = kSongOverview) noexcept {
    if (!std::isfinite(durationSeconds) || durationSeconds <= 0.0)
        return 0.0;
    const double progress = std::clamp(
        static_cast<double>(x - bounds.x) / std::max(1.0f, bounds.width),
        0.0, 1.0);
    return progress * durationSeconds;
}
inline int SongOverviewTick(const core::ChartEditor& draft,
                            double audioSeconds) noexcept {
    const auto& data = draft.Data();
    return core::TempoSnapTickAtSeconds(
        data.route, data.offsetSeconds, audioSeconds);
}

inline bool Hit(Rectangle bounds, Vector2 pos) {
    return HasLayoutArea(bounds) && CheckCollisionPointRec(pos, bounds);
}


 } // namespace locus::app::detail
