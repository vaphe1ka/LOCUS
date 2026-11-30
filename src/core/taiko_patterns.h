#pragma once
#include "core/osu_taiko.h"

namespace locus::core {

// Internal converter analysis contract. A phrase's incoming gap is measured
// in quantized source beats; the first gap of a theme is not part of its identity.
struct TaikoPhraseSignature {
    std::size_t motif;
    int entryGap;
};
constexpr std::size_t kNoTaikoThemeLink=static_cast<std::size_t>(-1);
// For each boundary i (between phrases i-1 and i), return the corresponding
// reference boundary in the first occurrence of a repeated multi-phrase theme.
// Unmatched boundaries have kNoTaikoThemeLink.
std::vector<std::size_t> FindTaikoThemeLinks(const std::vector<TaikoPhraseSignature>& phrases);

// Select a supported binary pulse within one source measure, independently
// of other measures in the same BPM section. Triplet-only and sparse measures
// fall back to the source eighth note.
double TaikoLocalPulse(const TaikoBeatmap& map,std::size_t begin,std::size_t end,
                       const TaikoTiming& timing) noexcept;

bool GenerateTaikoPatterns(const TaikoBeatmap& map, const TaikoOptions& options,
                           const TaikoAudio& audio, Chart& route,
                           const std::atomic<bool>* cancelled = nullptr);
} // namespace locus::core
