#pragma once
#include "core/taiko_spectrum.h"
#include <cmath>
#include <map>
#include <utility>

namespace locus::core::taiko {

// Eight beat-relative cells spanning one beat on either side of a phrase
// start. Keep the time order; a histogram alone loses melodic movement.
struct AudioContext {
    std::array<TaikoSpectrumFrame,8> cells{};
    double confidence=0;
};

inline double AudioCellDistance(const TaikoSpectrumFrame& a,const TaikoSpectrumFrame& b) noexcept {
    double band=0,pitch=0;
    for (std::size_t i=0;i<a.bands.size();++i)
        band+=std::abs(int(a.bands[i])-int(b.bands[i]));
    for (std::size_t i=0;i<a.chroma.size();++i)
        pitch+=std::abs(int(a.chroma[i])-int(b.chroma[i]));
    return std::min(1.0,.30*band/510.0+.45*pitch/255.0+
        .15*std::abs(int(a.level)-int(b.level))/255.0+
        .10*std::abs(int(a.flux)-int(b.flux))/255.0);
}

inline AudioContext DescribeAudioContext(const std::vector<TaikoSpectrumFrame>& frames,
                                           double startMs,double beatMs) noexcept {
    AudioContext result;
    if (!std::isfinite(startMs) || !std::isfinite(beatMs) || beatMs<=0 ||
        startMs-beatMs<0 || startMs+beatMs>frames.size()*double(TaikoSpectrumFrame::windowMs)) return result;
    unsigned peak=0;
    double confidence=0;
    for (std::size_t i=0;i<result.cells.size();++i) {
        std::array<unsigned,6> bands{};
        std::array<unsigned,12> chroma{};
        unsigned level=0,flux=0,weight=0;
        // Fixed work even at very slow tempi; sampling in beat coordinates.
        for (int j=0;j<3;++j) {
            const double t=startMs-beatMs+(i+(j+.5)/3)*beatMs/4;
            const auto index=static_cast<std::size_t>(t/TaikoSpectrumFrame::windowMs);
            const auto& f=frames[index];
            const unsigned w=f.level;
            weight+=w;
            level+=w;
            flux+=f.flux;
            for (std::size_t b=0;b<bands.size();++b) bands[b]+=w*f.bands[b];
            for (std::size_t c=0;c<chroma.size();++c) chroma[c]+=w*f.chroma[c];
        }
        auto& cell=result.cells[i];
        if (weight) {
            for (std::size_t b=0;b<bands.size();++b) cell.bands[b]=bands[b]/weight;
            for (std::size_t c=0;c<chroma.size();++c) cell.chroma[c]=chroma[c]/weight;
        }
        cell.level=level/3;
        cell.flux=flux/3;
        peak=std::max(peak,unsigned(cell.level));
        confidence+=std::min(1.0,cell.level/8.0);
    }
    if (!peak) return {};
    // Compare relative dynamics so the same motif at a different gain can match.
    for (auto& cell:result.cells) cell.level=cell.level*255u/peak;
    double change=0;
    for (std::size_t i=1;i<result.cells.size();++i)
        change+=AudioCellDistance(result.cells[i-1],result.cells[i]);
    // Stationary tones/silence are not distinctive section evidence.
    result.confidence=confidence/result.cells.size()*std::min(1.0,change/1.0);
    return result;
}

// Approximate retrieval via four deterministic, coarse keys. Each bucket
// retains its earliest and seven recent entries; detailed comparison is
// bounded independently of chart length. No all-pairs self-similarity matrix.
class AudioContextIndex {
public:
    struct Match { std::size_t reference; double confidence; };
    std::vector<Match> Find(const AudioContext& context,double start,double beat) const {
        std::vector<Match> result;
        if (context.confidence<=0) return result;
        std::array<std::size_t,32> visited{};
        std::size_t used=0;
        for (const auto& key:Keys(context)) {
            const auto it=index_.find(key);
            if (it==index_.end()) continue;
            const auto& bucket=it->second;
            for (std::size_t j=0;j<bucket.count;++j) {
                const auto id=bucket.ids[j];
                if (std::find(visited.begin(),visited.begin()+used,id)!=visited.begin()+used) continue;
                visited[used++]=id;
                const auto& e=entries_[id];
                if (start-e.start<beat+e.beat) continue; // no overlapping contexts
                double distance=0;
                for (std::size_t i=0;i<context.cells.size();++i)
                    distance+=AudioCellDistance(context.cells[i],e.context.cells[i]);
                distance/=context.cells.size();
                const double score=std::min(context.confidence,e.context.confidence)*
                    std::max(0.0,1.0-distance/.25);
                if (score>0) result.push_back({e.reference,score});
            }
        }
        std::sort(result.begin(),result.end(),[](const auto& a,const auto& b) {
            return a.confidence!=b.confidence ? a.confidence>b.confidence : a.reference<b.reference;
        });
        return result;
    }
    void Remember(const AudioContext& context,double start,double beat,std::size_t reference) {
        if (context.confidence<=0) return;
        const auto id=entries_.size();
        entries_.push_back({context,start,beat,reference});
        for (const auto& key:Keys(context)) {
            auto& bucket=index_[key];
            if (bucket.count<bucket.ids.size()) bucket.ids[bucket.count++]=id;
            else {
                bucket.ids[bucket.next]=id;
                bucket.next=bucket.next%7+1;
            }
        }
    }
private:
    using Key=std::array<int,5>;
    struct Bucket { std::array<std::size_t,8> ids{}; std::size_t count=0,next=1; };
    struct Entry { AudioContext context; double start,beat; std::size_t reference; };
    std::map<Key,Bucket> index_;
    std::vector<Entry> entries_;
    static std::array<Key,4> Keys(const AudioContext& c) noexcept {
        std::array<Key,4> keys{};
        for (int k=0;k<4;++k) {
            keys[k][0]=k;
            for (int j=0;j<4;++j) {
                const auto& cell=c.cells[2*j+k%2];
                const auto dominant=[](const auto& values) {
                    const auto it=std::max_element(values.begin(),values.end());
                    return *it ? static_cast<int>(it-values.begin()) : -1;
                };
                keys[k][j+1]=k<2 ? dominant(cell.chroma) : dominant(cell.bands);
            }
        }
        return keys;
    }
};

// Align source beat positions, not voice labels. The audio evidence is
// insufficient if only a small fraction of either motif actually aligns.
inline std::vector<std::pair<std::size_t,std::size_t>> AlignAudioRhythm(
    const std::vector<int>& query,const std::vector<int>& reference) {
    std::vector<std::pair<std::size_t,std::size_t>> result;
    std::size_t q=0,r=0;
    while (q<query.size() && r<reference.size()) {
        const int a=query[q]/4,b=reference[r]/4;
        if (a==b) result.emplace_back(q++,r++);
        else if (a<b) ++q;
        else ++r;
    }
    if (result.size()<3 || 2*result.size()<std::max(query.size(),reference.size())) result.clear();
    return result;
}

} // namespace locus::core::taiko
