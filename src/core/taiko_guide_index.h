#pragma once
#include "core/osu_taiko.h"
#include <map>
#include <tuple>

namespace locus::core {

// Build a difficulty family in ascending hit-count order. The first chart
// introducing an exact hit is its reference; conflicting colours or strong
// flags at the same timestamp are independent identities. Later charts can
// disagree with the guide for playability without rewriting earlier themes.
class TaikoGuideIndex {
public:
    void Remember(const TaikoHit& hit,Heading heading) {
        headings_.emplace(Key(hit),heading);
    }

    TaikoGuide Match(const std::vector<TaikoHit>& notes) const {
        TaikoGuide result;
        if (headings_.empty()) return result;
        result.reserve(notes.size());
        for (const auto& note:notes) {
            const auto it=headings_.find(Key(note));
            if (it!=headings_.end()) result.push_back({note,it->second});
        }
        // Source notes are sorted and have unique times, so the existing
        // linear phrase-guide consumer needs no changes.
        return result;
    }

private:
    static std::tuple<std::int64_t,bool,bool> Key(const TaikoHit& hit) {
        return {hit.timeMs,hit.rim,hit.strong};
    }
    std::map<std::tuple<std::int64_t,bool,bool>,Heading> headings_;
};

} // namespace locus::core
