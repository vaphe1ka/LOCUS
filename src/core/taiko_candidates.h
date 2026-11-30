#pragma once
#include <algorithm>
#include <cstddef>
#include <vector>
#include <utility>

namespace locus::core::taiko {

// Keep a bounded, stable list of distinct candidates. Equivalent shapes
// compete for one slot rather than crowding out genuinely new patterns.
template<class Candidate,class Equivalent,class Less>
void RetainCandidate(std::vector<Candidate>& candidates,Candidate candidate,
                     std::size_t capacity,Equivalent equivalent,Less less) {
    if (!capacity) return;
    const auto same=std::find_if(candidates.begin(),candidates.end(),
        [&](const auto& existing){return equivalent(existing,candidate);});
    if (same!=candidates.end()) {
        if (!less(candidate,*same)) return;
        candidates.erase(same);
    }
    const auto position=std::upper_bound(candidates.begin(),candidates.end(),candidate,less);
    if (static_cast<std::size_t>(position-candidates.begin())>=capacity) return;
    candidates.insert(position,std::move(candidate));
    if (candidates.size()>capacity) candidates.pop_back();
}

template<class Candidate,class Equivalent>
void RetainCandidate(std::vector<Candidate>& candidates,Candidate candidate,
                     std::size_t capacity,Equivalent equivalent) {
    RetainCandidate(candidates,std::move(candidate),capacity,equivalent,
        [](const auto& a,const auto& b){return a.cost<b.cost;});
}

} // namespace locus::core::taiko
