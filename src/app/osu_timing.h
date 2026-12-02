#pragma once
#include "core/route.h"
#include <string>
#include <string_view>

namespace locus::app {

struct OsuTiming {
    std::string audioFile;
    int previewMs=0;
    std::vector<core::TempoMarker> tempoMap;
};

bool ParseOsuTiming(std::string_view text,OsuTiming& result,std::string& error);

} // namespace locus::app
