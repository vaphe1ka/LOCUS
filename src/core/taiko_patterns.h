#pragma once
#include "core/osu_taiko.h"

namespace locus::core {
void GenerateTaikoPatterns(const TaikoBeatmap& map, const TaikoOptions& options,
                           const TaikoAudio& audio, const TaikoGuide& guide, Chart& route);
} // namespace locus::core
