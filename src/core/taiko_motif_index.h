#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace locus::core {

// A key encodes each onset relative to the first hit, plus its voice.
// An omitted onset does not shift the identities of subsequent hits.
class TaikoMotifIndex {
public:
    using Key = std::vector<int>;
    struct Match {
        std::size_t reference;
        // (query hit, reference hit) pairs, ordered in musical time.
        std::vector<std::pair<std::size_t,std::size_t>> aligned;
    };

    std::optional<Match> Find(const Key& key) const {
        if (key.size()<4) return std::nullopt;
        std::optional<Entry> best;
        std::size_t bestSkip=noSkip, bestCount=0;
        auto consider=[&](const Table& table,const Key& signature,std::size_t skip) {
            if (signature.size()<4) return;
            const auto it=table.find(signature);
            if (it==table.end()) return;
            const auto& entry=it->second;
            if (signature.size()>bestCount ||
                (signature.size()==bestCount && entry.id<best->id)) {
                best=entry;
                bestSkip=skip;
                bestCount=signature.size();
            }
        };
        consider(exact_,key,noSkip);
        consider(omitted_,key,noSkip);
        // Keep the first hit as a stable rhythmic anchor. One insertion,
        // deletion, changed voice or shifted onset elsewhere is supported.
        for (std::size_t i=1;i<key.size();++i) {
            const auto signature=Without(key,i);
            consider(exact_,signature,i);
            consider(omitted_,signature,i);
        }
        if (!best) return std::nullopt;
        Match result{best->id,{}};
        result.aligned.reserve(bestCount);
        for (std::size_t q=0,r=0;q<key.size() && r<best->size;) {
            if (q==bestSkip) { ++q; continue; }
            if (r==best->skip) { ++r; continue; }
            result.aligned.emplace_back(q++,r++);
        }
        return result;
    }

    void Remember(const Key& key,std::size_t id) {
        if (key.size()<4) return;
        if (!exact_.emplace(key,Entry{id,noSkip,key.size()}).second) return;
        for (std::size_t i=1;i<key.size();++i) {
            if (key.size()-1<4) break;
            omitted_.emplace(Without(key,i),Entry{id,i,key.size()});
        }
    }

private:
    static constexpr std::size_t noSkip=static_cast<std::size_t>(-1);
    struct Entry { std::size_t id,skip,size; };
    using Table=std::map<Key,Entry>;
    Table exact_,omitted_;

    static Key Without(const Key& key,std::size_t index) {
        Key copy=key;
        copy.erase(copy.begin()+index);
        return copy;
    }
};

} // namespace locus::core
