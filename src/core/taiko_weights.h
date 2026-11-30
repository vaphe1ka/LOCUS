#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace locus::core {
enum class TaikoWeight {
    Stream, Pendulum, Echo, Anchor, Contour, Drift, TwoVoices,
    Diagonals, StrongHits, AudioAttacks, Downbeats, Texture,
    Comfort, Retrigger, Coordination, Recovery, HandAlternation, Balance,
    Jacks, Reversals, Overlap, Motifs, Composition, Guide, Count
};

class TaikoWeights {
public:
    static constexpr int count=static_cast<int>(TaikoWeight::Count);
    TaikoWeights() { percentages_.fill(100); }
    int Percent(TaikoWeight key) const { return percentages_[static_cast<std::size_t>(key)]; }
    double operator[](TaikoWeight key) const { return .01*Percent(key); }
    void Set(TaikoWeight key,int percent) {
        percentages_[static_cast<std::size_t>(key)]=static_cast<std::uint8_t>(std::clamp(percent,0,200));
    }
    bool operator==(const TaikoWeights& other) const { return percentages_==other.percentages_; }
private:
    std::array<std::uint8_t,count> percentages_{};
};
inline const TaikoWeights kDefaultTaikoWeights{};
}
