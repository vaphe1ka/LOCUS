#pragma once

#include "core/music_file.h"
#include "core/osu_taiko.h"

namespace locus::app {
// One shared envelope per imported track. Decoding stops after the last
// requested timestamp and retains only two bytes per 10 ms.
core::TaikoAudio AnalyzeTaikoAudio(std::string_view bytes,core::MusicFileType format,
                                  std::int64_t throughMs);
} // namespace locus::app
