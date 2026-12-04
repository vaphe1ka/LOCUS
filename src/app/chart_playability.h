#pragma once

#include "core/route.h"
#include "core/play_mods.h"
#include <string>

namespace locus::app {

// Client policy, not a chart-format change. Keep old files available to edit.
inline bool ValidatePlayableRoute(const core::Chart& chart, std::string& error,
        core::ModFlags flags=0,std::uint32_t seed=0) {
    if (const auto reversal=core::FirstReversal(chart)) {
        error="180-DEGREE REVERSALS ARE NOT SUPPORTED (NOTE "+
            std::to_string(*reversal+1)+"). EDIT THE CHART FIRST.";
        return false;
    }
    // Mirror preserves angular differences. Random changes each heading
    // independently; reject its incompatible result without altering the
    // deterministic mod/replay algorithm shared with the pinned server SDK.
    if (core::HasMod(flags,core::PlayMod::Random) &&
        core::FirstReversal(core::TransformModChart(chart,flags,seed))) {
        error="RANDOM MOD CREATES A 180-DEGREE REVERSAL. DISABLE RANDOM OR CHANGE SEED.";
        return false;
    }
    return true;
}

} // namespace locus::app
