#pragma once

#include "core/route.h"
#include "core/tempo_map.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace locus::app {

// Both intro skipping and automatic startup use one shared musical lead-in.
// At least one second before the first authored note, rounded to full 4/4
// measures and integrated across tempo changes. May be negative: the scored
// transport supports SILENT preroll before audio file timestamp zero.
inline constexpr double kMinimumFirstNoteLeadSeconds = 1.0;

// Relative to the upcoming note, rather than a global downbeat. The same
// whole-measure policy is used after a musical break. The projection is
// caller-owned so an active play never rebuilds tempo metadata per frame.
inline std::optional<double> MeasureLeadStartSeconds(
    const core::TempoProjection& tempo, int ticksPerBeat,
    double noteSeconds, double minimumSeconds) noexcept {
    if (ticksPerBeat <= 0 || !std::isfinite(noteSeconds) ||
        !std::isfinite(minimumSeconds) || minimumSeconds <= 0.0)
        return std::nullopt;
    constexpr double kBeatsPerMeasure = 4.0;
    const double noteBeat = tempo.BeatAtSeconds(noteSeconds);
    const double beforeLead = tempo.BeatAtSeconds(noteSeconds - minimumSeconds);
    double measures = std::max(1.0, std::ceil(
        (noteBeat - beforeLead - 1e-9) / kBeatsPerMeasure));
    for (int guard = 0; guard < 5; ++guard, measures += 1.0) {
        const double start = tempo.SecondsAtTick(
            (noteBeat - measures * kBeatsPerMeasure) * ticksPerBeat);
        if (!std::isfinite(start)) return std::nullopt;
        // A tempo marker can reserve a fractional beat with no duration.
        if (start <= noteSeconds - minimumSeconds + 1e-8) return start;
    }
    return std::nullopt;
}

inline std::optional<double> FirstNoteLeadStartSeconds(
    const core::Chart& chart, double offsetSeconds) {
    if (chart.turns.empty() || !std::isfinite(chart.bpm) ||
        chart.bpm <= 0.0 || !std::isfinite(offsetSeconds))
        return std::nullopt;
    const core::TempoProjection tempo(chart.bpm, offsetSeconds,
        chart.ticksPerBeat, core::EffectiveTempoMap(chart, offsetSeconds));
    return MeasureLeadStartSeconds(tempo, chart.ticksPerBeat,
        core::EventTimeMs(chart, chart.turns.front(), offsetSeconds) / 1000.0,
        kMinimumFirstNoteLeadSeconds);
}

// Normal scored starts preserve the existing negative chart-offset preroll.
// Only if the first note would arrive within one second of that start do we
// begin earlier. This never shifts the MP3, chart timestamps or judgement
// windows; the transport simply counts up from a negative audio coordinate.
// Editor TEST seeks deliberately start at the playhead and bypass this.
inline double ScoredChartStartSeconds(
    const core::Chart& chart, double offsetSeconds) {
    const double defaultStart = std::min(0.0, offsetSeconds);
    if (!std::isfinite(defaultStart) || chart.turns.empty())
        return 0.0;
    const double firstNote = static_cast<double>(
        core::EventTimeMs(chart, chart.turns.front(), offsetSeconds)) / 1000.0;
    if (firstNote - defaultStart >= kMinimumFirstNoteLeadSeconds)
        return defaultStart;
    const auto lead = FirstNoteLeadStartSeconds(chart, offsetSeconds);
    return lead ? std::min(defaultStart, *lead) : defaultStart;
}

// Manual skip is forward-only. Its destination is the same whole-measure
// lead position used by an early chart's automatic startup, but it must stay
// within the actual audio file instead of seeking to a negative timestamp.
inline std::optional<double> IntroSkipDestination(
    const core::Chart& chart, double offsetSeconds,
    double currentSongSeconds) {
    if (!std::isfinite(currentSongSeconds)) return std::nullopt;
    const auto seekTo = FirstNoteLeadStartSeconds(chart, offsetSeconds);
    if (!seekTo || *seekTo <= 0.0 ||
        currentSongSeconds + 1e-6 >= *seekTo) return std::nullopt;
    return seekTo;
}

} // namespace locus::app
