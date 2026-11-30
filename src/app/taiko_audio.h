#pragma once

#include "core/music_file.h"
#include "core/osu_taiko.h"

namespace locus::app {
// Immutable track features; production import analyzes through EOF up to the
// supported duration limit. Bounded requests are useful for isolated tests.
core::TaikoAudio AnalyzeTaikoAudio(std::string_view bytes,core::MusicFileType format,
                                  std::int64_t throughMs,const std::atomic<bool>* cancelled = nullptr);
} // namespace locus::app
