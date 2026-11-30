#pragma once

#include "core/chart_json.h"
#include "core/taiko_weights.h"
#include "core/taiko_spectrum.h"

namespace locus::core {

// Source timing is used only for choosing headings. The destination Song Set
// remains authoritative for audio, tempo and editor tick projection.
struct TaikoTiming {
    double startMs = 0;
    double beatMs = 0;
    double eighthMs = 0; // inferred virtual eighth, not the source eighth
    int meter = 4;
};
struct TaikoHit {
    std::int64_t timeMs = 0;
    bool rim = false;
    bool strong = false;
};
struct TaikoBeatmap {
    std::string title; // difficulty Version
    std::string songTitle, artist, creator, tags, audioFile, backgroundFile;
    int previewMs = -1;
    std::vector<TaikoTiming> timing;
    std::vector<TaikoHit> notes;
};
enum class TaikoGrid { Automatic, HalfSpeed };
enum class TaikoStyle { Musical, Flow, Classic };
enum class TaikoVariation { Transform, Literal };
struct TaikoOptions {
    TaikoGrid grid = TaikoGrid::Automatic;
    TaikoStyle style = TaikoStyle::Musical;
    TaikoVariation variation = TaikoVariation::Transform;
    TaikoWeights weights{};
    bool UsesAudio() const {
        return style==TaikoStyle::Musical && (weights.Percent(TaikoWeight::Texture)>0 ||
            (weights.Percent(TaikoWeight::Diagonals)>0 && weights.Percent(TaikoWeight::AudioAttacks)>0));
    }
    bool operator==(const TaikoOptions& o) const {
        return grid==o.grid && style==o.style && variation==o.variation && weights==o.weights;
    }
};
// Positive attack strength sampled in 10 ms windows of the destination audio.
struct TaikoTransient {
    std::uint8_t strength=0;
    std::int8_t brightness=0; // negative for bass attacks, positive for treble
};
struct TaikoAudio {
    static constexpr int windowMs = 10;
    std::vector<TaikoTransient> attacks;
    std::vector<TaikoSpectrumFrame> spectrum;
    TaikoTransient At(std::int64_t ms) const noexcept;
};
// An easier difficulty can lend matching musical hits their spatial identity.
struct TaikoGuideHit {
    TaikoHit hit;
    Heading heading;
};
using TaikoGuide = std::vector<TaikoGuideHit>;
constexpr std::size_t kMaxTaikoFileBytes = 16 * 1024 * 1024;

// Accept native mode 1 only. Every hit object contributes its start time,
// including rolls and spinners. Failure leaves the output unchanged.
bool ParseOsuTaiko(std::string_view text, TaikoBeatmap& result, std::string& error);
// Produce a native difficulty, independently of filesystem and UI.
// The library reprojects its notes onto the destination Song Set timing.
bool ConvertOsuTaiko(const TaikoBeatmap& source, const TaikoOptions& options,
                     LoadedChart& result, std::string& error, const TaikoAudio& audio = {},
                     const TaikoGuide& guide = {});

} // namespace locus::core
