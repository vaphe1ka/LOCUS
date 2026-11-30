#pragma once
#include <algorithm>
#include <cstddef>
#include <vector>
#include <utility>

namespace locus::core::taiko {

// Keep a bounded, stable list of distinct candidates. Equivalent shapes
// compete for one slot rather than crowding out genuinely new patterns.
template<class Candidate,class Equivalent>
void RetainCandidate(std::vector<Candidate>& candidates,Candidate candidate,
                     std::size_t capacity,Equivalent equivalent) {
    if (!capacity) return;
    const auto same=std::find_if(candidates.begin(),candidates.end(),
        [&](const auto& existing){return equivalent(existing,candidate);});
    if (same!=candidates.end()) {
        if (same->cost<=candidate.cost) return;
        candidates.erase(same);
    }
    const auto position=std::upper_bound(candidates.begin(),candidates.end(),candidate.cost,
        [](double cost,const auto& existing){return cost<existing.cost;});
    if (static_cast<std::size_t>(position-candidates.begin())>=capacity) return;
    candidates.insert(position,std::move(candidate));
    if (candidates.size()>capacity) candidates.pop_back();
}

} // namespace locus::core::taiko
