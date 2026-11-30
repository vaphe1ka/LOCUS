#pragma once

#include "app/chart_editor_ui.h"
#include "core/tempo_map.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace locus::app {

// Pure UI state/input handler. All shared persistence is supplied through
// apply(), so an invalid tempo edit never mutates a chart or a Song Set.
template<class Apply>
bool HandleTempoTable(EditorUiState& ui, const EditorControls& input,
                      const std::vector<core::TempoMarker>& current,
                      const core::ChartEditor& draft, Apply&& apply) {
    if ((ui.tab != EditorTab::Audio && ui.tab != EditorTab::Set) ||
        ui.active != EditorField::None) return false;
    const auto error = [&](const char* message) {
        ui.feedback = message;
        ui.feedbackError = true;
    };
    const int count = static_cast<int>(current.size());
    if (input.tempoValue) {
        if (input.tempoRow<0 || input.tempoRow>=count) {
            error("TEMPO ROW NO LONGER EXISTS");
            return true;
        }
        std::string raw=*input.tempoValue;
        if (raw.empty() || raw.size() > 32) {
            error("ENTER A VALID BPM OR MILLISECOND OFFSET");
            return true;
        }
        auto next=current;
        double parsed = 0.0;
        if (input.tempoBpm) {
            std::replace(raw.begin(), raw.end(), ',', '.');
            char* end = nullptr;
            errno = 0;
            parsed = std::strtod(raw.c_str(), &end);
            if (errno || end == raw.c_str() || *end != '\0' ||
                !std::isfinite(parsed) || parsed <= 0.0 ||
                parsed > 10000.0) {
                error("BPM MUST BE POSITIVE AND FINITE");
                return true;
            }
            next[static_cast<std::size_t>(input.tempoRow)].bpm = parsed;
        } else {
            for (std::size_t j = 0; j < raw.size(); ++j)
                if ((raw[j] < '0' || raw[j] > '9') &&
                    !(j == 0 && raw[j] == '-')) {
                    error("OFFSET MUST BE AN INTEGER NUMBER OF MS");
                    return true;
                }
            try {
                std::size_t used = 0;
                const auto ms = std::stoll(raw, &used);
                if (used != raw.size() || ms < -3600000 ||
                    ms > 86400000) {
                    error("OFFSET MS OUT OF RANGE");
                    return true;
                }
                next[static_cast<std::size_t>(input.tempoRow)].timeMs = ms;
            } catch (...) {
                error("OFFSET MS OUT OF RANGE");
                return true;
            }
        }
        std::string validation;
        if (!core::ValidTempoMap(next, validation)) {
            error("BPM MARKERS MUST HAVE INCREASING OFFSETS");
            return true;
        }
        apply(next);
        return true;
    }
    if (input.tempoRemove) {
        if (input.tempoRow > 0 && input.tempoRow < count) {
            auto next = current;
            next.erase(next.begin() + input.tempoRow);
            apply(next);
        }
        return true;
    }
    if (input.tempoAdd) {
        if (count >= 256 || !draft.HasSongDuration()) {
            error("LOAD AUDIO BEFORE ADDING BPM MARKERS");
            return true;
        }
        const auto when = static_cast<std::int64_t>(std::llround(
            (std::isfinite(ui.focusSongSeconds) ? ui.focusSongSeconds :
                draft.AudioSecondsAtBeat(draft.SelectedBeat())) * 1000.0));
        auto next = current;
        const auto at = std::upper_bound(next.begin(), next.end(), when,
            [](std::int64_t time, const core::TempoMarker& marker) {
                return time < marker.timeMs;
            });
        if (at == next.begin() || (at-1)->timeMs == when ||
            when >= static_cast<std::int64_t>(
                std::llround(draft.SongDurationSeconds() * 1000.0))) {
            error("SELECT A FREE MOMENT AFTER THE FIRST BPM MARKER");
            return true;
        }
        const double bpm = (at - 1)->bpm;
        next.insert(at, {when, bpm});
        apply(next);
        return true;
    }
    return false;
}

} // namespace locus::app
