#pragma once

#include "core/chart_json.h"

namespace locus::core {

// Source timing is used only for choosing headings. The destination Song Set
// remains authoritative for audio, tempo and editor tick projection.
struct TaikoTiming {
    double startMs = 0;
    double beatMs = 0;
    double eighthMs = 0; // inferred virtual eighth, not the source eighth
};
struct TaikoBeatmap {
    std::string title; // difficulty Version
    std::string songTitle, artist, creator, tags, audioFile, backgroundFile;
    int previewMs = -1;
    std::vector<TaikoTiming> timing;
    std::vector<std::int64_t> notes;
};
enum class TaikoGrid { Automatic, HalfSpeed };
constexpr std::size_t kMaxTaikoFileBytes = 16 * 1024 * 1024;

// Accept native mode 1 only. Every hit object contributes its start time,
// including rolls and spinners. Failure leaves the output unchanged.
bool ParseOsuTaiko(std::string_view text, TaikoBeatmap& result, std::string& error);
// Produce a native difficulty, independently of filesystem and UI.
// The library reprojects its notes onto the destination Song Set timing.
bool ConvertOsuTaiko(const TaikoBeatmap& source, TaikoGrid grid,
                     LoadedChart& result, std::string& error);

} // namespace locus::core
