#pragma once

#include "core/route.h"
#include <string>

namespace locus::app {

// Client policy, not a chart-format change. Keep old files available to edit.
inline bool ValidatePlayableRoute(const core::Chart& chart, std::string& error) {
    if (const auto reversal=core::FirstReversal(chart)) {
        error="180-DEGREE REVERSALS ARE NOT SUPPORTED (NOTE "+
            std::to_string(*reversal+1)+"). EDIT THE CHART FIRST.";
        return false;
    }
    return true;
}

} // namespace locus::app
