#include "core/taiko_patterns.h"
#include "core/taiko_motif_index.h"
#include "core/taiko_audio_context.h"
#include "core/taiko_composition.h"
#include "core/taiko_candidates.h"
#include "core/taiko_distribution.h"
#include "core/taiko_grid.h"
#include "core/input_strain_primitives.h"
#include "core/taiko_playability.h"
#include "core/tempo_map.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <functional>
#include <utility>
#include <tuple>

namespace locus::core {

TaikoTransient TaikoAudio::At(std::int64_t ms) const noexcept {
    if (ms < 0 || attacks.empty()) return {};
    const auto bin = static_cast<std::size_t>(ms / windowMs);
    if (bin >= attacks.size()) return {};
    // Allow the attack to land on either side of an integer osu! timestamp.
    const auto begin = bin > 0 ? bin - 1 : 0;
    const auto end = std::min(bin + 3, attacks.size());
    return *std::max_element(attacks.begin()+begin,attacks.begin()+end,
        [](const auto& a,const auto& b){return a.strength<b.strength;});
}

std::vector<std::size_t> FindTaikoThemeLinks(const std::vector<TaikoPhraseSignature>& phrases) {
    std::vector<std::size_t> links(phrases.size(),kNoTaikoThemeLink);
    // Prefer longer non-overlapping matches. Limit the window so repetitive
    // charts have bounded work per phrase instead of an all-pairs comparison.
    constexpr std::size_t maxTheme=8;
    using Key=std::vector<std::pair<std::size_t,int>>;
    for (std::size_t length=std::min(maxTheme,phrases.size()/2);length>=2;--length) {
        std::map<Key,std::size_t> first;
        for (std::size_t start=0;start+length<=phrases.size();++start) {
            Key key;
            key.reserve(length);
            bool distinct=false;
            for (std::size_t j=0;j<length;++j) {
                const auto& phrase=phrases[start+j];
                distinct|=phrase.motif!=phrases[start].motif;
                key.emplace_back(phrase.motif,j ? phrase.entryGap : 0);
            }
            if (!distinct) continue; // a uniform stream is not a new theme
            const auto [it,inserted]=first.emplace(std::move(key),start);
            if (inserted || start<it->second+length) continue;
            for (std::size_t j=1;j<length;++j) {
                const auto reference=it->second+j;
                if (links[reference]==kNoTaikoThemeLink) links[reference]=reference;
                if (links[start+j]==kNoTaikoThemeLink) links[start+j]=links[reference];
            }
        }
    }
    return links;
}

double TaikoLocalPulse(const TaikoBeatmap& map,std::size_t begin,std::size_t end,
                       const TaikoTiming& timing) noexcept {
    // Count consecutive binary intervals by power-of-two subdivision.
    // A single ornamental hit cannot dominate a measure with repeated pulse.
    constexpr std::array<int,6> divisions{{32,16,8,4,2,1}};
    std::array<unsigned,divisions.size()> count{};
    for (std::size_t i=begin+1;i<end;++i) {
        double a=0,b=0,delta=0;
        if (!taiko::BinarySnap(map.notes[i-1].timeMs-timing.startMs,timing.beatMs,a) ||
            !taiko::BinarySnap(map.notes[i].timeMs-timing.startMs,timing.beatMs,b) ||
            !taiko::BinarySnap(static_cast<double>(map.notes[i].timeMs-map.notes[i-1].timeMs),
                               timing.beatMs,delta) || delta<=0 || b<=a) continue;
        for (std::size_t j=0;j<divisions.size();++j) {
            const double step=timing.beatMs/divisions[j];
            if (std::abs(delta-step)<=1e-7*timing.beatMs) { ++count[j]; break; }
        }
    }
    for (std::size_t j=0;j<count.size();++j)
        if (count[j]>=2) return timing.beatMs/divisions[j];
    // Preserve intentional isolated subdivisions when no pulse repeats.
    for (std::size_t j=0;j<count.size();++j)
        if (count[j]) return timing.beatMs/divisions[j];
    return timing.beatMs/2;
}

namespace {
using H = Heading;
using W = TaikoWeight;
constexpr std::size_t maxPhrase = 24;
using Shape = std::vector<H>;

// A motif token describes a hit relative to its predecessor in source beats.
// 48 subdivisions include both binary and triplet rhythms. Exact times stay
// on the hits; quantization is only used for comparing musical gestures.
int Token(const TaikoHit& hit, std::int64_t delta, double beat) {
    const auto ticks = static_cast<int>(std::round(std::min(960.0, delta*48.0/beat)));
    // Strong hits affect articulation evidence, not rhythmic/voice identity.
    return ticks*8 + (hit.rim ? 2 : 0);
}

std::size_t PhraseEnd(const TaikoBeatmap& map, std::size_t start, std::size_t section,
                      double step, TaikoStyle style) {
    const auto& hits = map.notes;
    const auto& t = map.timing[section];
    const double bar = t.beatMs*t.meter;
    const int groups = std::clamp(static_cast<int>(std::round(bar/std::max(t.beatMs,step*8))),1,t.meter);
    const double span = bar/groups;
    const double boundary = t.startMs + (std::floor((hits[start].timeMs-t.startMs+1.0)/span)+1)*span;
    std::size_t end = start+1;
    while (end<hits.size() && end-start<maxPhrase) {
        const auto ms = hits[end].timeMs;
        if ((section+1<map.timing.size() && ms>=map.timing[section+1].startMs) ||
            ms+1.0>=boundary || ms-hits[end-1].timeMs>std::max(t.beatMs,2.5*step)) break;
        ++end;
    }
    // A distinctive repeated cell can start on a pickup or cross beat groups.
    // Uniform streams carry no evidence for imposing an arbitrary 3-note cell.
    for (std::size_t n=3; start+2*n<=end; ++n) {
        bool same=true, distinctive=false;
        int last=-1;
        for (std::size_t j=0;j<n;++j) {
            const auto i=start+j;
            const auto delta=j ? hits[i].timeMs-hits[i-1].timeMs : 0;
            const auto otherDelta=j ? hits[i+n].timeMs-hits[i+n-1].timeMs : 0;
            const auto token=Token(hits[i],delta,t.beatMs);
            if (token!=Token(hits[i+n],otherDelta,t.beatMs)) { same=false; break; }
            if (j && (hits[i].rim!=hits[i-1].rim || (j>1 && token!=last))) distinctive=true;
            last=token;
        }
        if (same && distinctive) {
            // A repeated rhythmic cell is not necessarily the complete
            // musical phrase. Preserve a whole metrical group of exact
            // cells when their beat accents differ. Otherwise the shared
            // articulation can only accent EVERY small cell or none,
            // suppressing musically useful sparse accents in dense runs.
            // Flow retains the shorter rhythm-only identity.
            bool metricalGroup=false;
            if (style==TaikoStyle::Musical && (end-start)%n==0 &&
                std::abs((hits[start].timeMs-t.startMs)-
                    std::round((hits[start].timeMs-t.startMs)/span)*span)<=1.0 &&
                end<hits.size() && std::abs(hits[end].timeMs-boundary)<=1.0) {
                const auto accent=[&](std::size_t i) {
                    return taiko::MetricalAccent((hits[i].timeMs-t.startMs)/t.beatMs,t.meter,0.);
                };
                bool exact=true;
                for (std::size_t j=n;j<end-start && exact;++j) {
                    const auto a=start+j%n,b=start+j;
                    const auto delta=j%n ? hits[a].timeMs-hits[a-1].timeMs : hits[start+n].timeMs-hits[start+n-1].timeMs;
                    exact=Token(hits[a],delta,t.beatMs)==Token(hits[b],hits[b].timeMs-hits[b-1].timeMs,t.beatMs);
                }
                metricalGroup=exact && std::abs(accent(start)-accent(start+n))>1e-6;
            }
            // The final full group has no following hit to prove its
            // boundary; use the local step as the continuation of its pulse.
            if (style==TaikoStyle::Musical && !metricalGroup && end==hits.size() &&
                (end-start)==2*n &&
                std::abs((hits[start].timeMs-t.startMs)-
                    std::round((hits[start].timeMs-t.startMs)/span)*span)<=1.0 &&
                std::abs(hits[end-1].timeMs+step-boundary)<=1.0) {
                const double beat=(hits[start].timeMs-t.startMs)/t.beatMs;
                const double next=(hits[start+n].timeMs-t.startMs)/t.beatMs;
                metricalGroup=std::abs(taiko::MetricalAccent(beat,t.meter,0.)-
                    taiko::MetricalAccent(next,t.meter,0.))>1e-6;
            }
            return metricalGroup ? end : start+n;
        }
    }
    return end;
}

enum class Gesture { Stream, Pendulum, Echo, Anchor, Contour, Drift, TwoVoices };
constexpr std::array<W,7> gestureWeights{{W::Stream,W::Pendulum,W::Echo,W::Anchor,W::Contour,W::Drift,W::TwoVoices}};
struct Phrase {
    explicit Phrase(const TaikoWeights& w) : weights(w) {}
    const TaikoWeights& weights;
    std::size_t begin;
    int entryGap=0;
    std::vector<int> tokens;
    TaikoMotifIndex::Key onsets;
    std::vector<double> accent, explicitAccent;
    std::vector<bool> voice;
    double switches=0, pairs=0, uneven=0;
    TaikoTexture texture;
    double beatMs=0;
    std::size_t minorityHits=0;
    std::vector<bool> echoSecond;
    bool anchorRim=false;
};

Phrase Describe(const TaikoBeatmap& map, std::size_t begin, std::size_t end,
                const TaikoTiming& timing,const TaikoAudio& audio,TaikoStyle style,const TaikoWeights& weights) {
    Phrase p{weights};
    p.begin=begin;
    p.beatMs=timing.beatMs;
    const auto& hits=map.notes;
    if (style==TaikoStyle::Musical && weights.Value(W::Texture)>0)
        p.texture=DescribeTaikoTexture(audio.spectrum,hits[begin].timeMs,hits[end-1].timeMs);
    if (begin) p.entryGap=Token({},hits[begin].timeMs-hits[begin-1].timeMs,timing.beatMs)/8;
    int rim=0, changes=0, pairedHits=0, run=0;
    std::vector<TaikoTransient> transients;
    int dark=0,bright=0;
    bool oneColour=true;
    for (auto i=begin;i<end;++i) {
        const auto onset=audio.At(hits[i].timeMs);
        transients.push_back(onset);
        if (onset.strength>=75) {
            dark+=onset.brightness<-26;
            bright+=onset.brightness>26;
        }
        oneColour &= hits[i].rim==hits[begin].rim;
    }
    // The mapper's colours take precedence. In a monochrome passage,
    // two recurring, distinct attack timbres can supply a second voice.
    const bool useTimbre=style==TaikoStyle::Musical && weights.Value(W::Texture)>0 && oneColour && dark>=2 && bright>=2;
    bool voice=hits[begin].rim;
    std::vector<float> attacks;
    for (auto i=begin;i<end;++i) {
        const auto& h=hits[i];
        const auto dt=i>begin ? h.timeMs-hits[i-1].timeMs : 0;
        const auto onset=transients[i-begin];
        if (!useTimbre) voice=h.rim;
        else if (onset.strength>=75 && std::abs(onset.brightness)>26) voice=onset.brightness>0;
        p.voice.push_back(voice);
        p.tokens.push_back(Token(h,dt,timing.beatMs)+(useTimbre && voice ? 4 : 0));
        // Quantize from the phrase origin, not by summing rounded intervals.
        // Accent strength is decoration, not part of this approximate identity.
        const auto onsetTick=static_cast<int>(std::round(std::min(1000000.0,
            (h.timeMs-hits[begin].timeMs)*48.0/timing.beatMs)));
        p.onsets.push_back(onsetTick*4+(h.rim ? 1 : 0)+(useTimbre && voice ? 2 : 0));
        if (i>begin && voice!=p.voice[i-begin-1]) {
            ++changes;
            if (run==2) pairedHits+=2;
            run=0;
        }
        ++run;
        rim+=voice;
        attacks.push_back(onset.strength/255.f);
        if (i>begin+1 && p.tokens.back()/8!=p.tokens[p.tokens.size()-2]/8) ++p.uneven;
    }
    if (run==2) pairedHits+=2;
    const int n=static_cast<int>(end-begin);
    p.switches=static_cast<double>(changes)/std::max(1,n-1);
    p.pairs=static_cast<double>(pairedHits)/n;
    p.uneven/=std::max(1,n-2);
    p.anchorRim=rim*2>n;
    p.minorityHits=std::min(rim,n-rim);
    // Same-colour hits can form audible pairs even with no colour changes.
    // Count short doublets isolated by longer rests on BOTH sides.
    int rhythmicPairs=0;
    p.echoSecond.resize(n);
    for (int j=0;j<n;++j) {
        const auto i=begin+j;
        if (j+1>=n || p.voice[j]!=p.voice[j+1]) continue;
        const auto dt=hits[i+1].timeMs-hits[i].timeMs;
        if (dt<=0 || dt>timing.beatMs*.55) continue;
        if (i && hits[i].timeMs-hits[i-1].timeMs<dt*1.7) continue;
        if (i+2<hits.size() && hits[i+2].timeMs-hits[i+1].timeMs<dt*1.7) continue;
        p.echoSecond[j+1]=true;
        rhythmicPairs+=2;
    }
    p.pairs=std::max(p.pairs,static_cast<double>(rhythmicPairs)/n);
    auto sorted=attacks;
    std::sort(sorted.begin(),sorted.end());
    const float median=sorted[(n-1)/2];
    for (auto i=begin;i<end;++i) {
        const auto j=i-begin;
        double salience=weights[W::StrongHits]*taiko::AccentReward(hits[i].strong,0,0,true)
                +weights[W::AudioAttacks]*taiko::AccentReward(false,attacks[j],median,style==TaikoStyle::Flow);
        if (style==TaikoStyle::Musical && hits[i].strong) {
            double gap=std::numeric_limits<double>::infinity();
            if (i && hits[i-1].strong) gap=hits[i].timeMs-hits[i-1].timeMs;
            if (i+1<hits.size() && hits[i+1].strong)
                gap=std::min(gap,double(hits[i+1].timeMs-hits[i].timeMs));
            const double beat=(hits[i].timeMs-timing.startMs)/timing.beatMs;
            salience+=weights[W::StrongHits]*weights[W::Downbeats]*taiko::MetricalAccent(beat,timing.meter,gap/timing.beatMs);
        }
        p.explicitAccent.push_back(weights[W::Diagonals]*salience);
        // Use the full source neighbourhood, not the current phrase boundary.
        // Partial neighbourhoods near the chart edges have less evidence.
        if (style==TaikoStyle::Musical) {
            const auto lo=i>4 ? i-4 : 0;
            const auto hi=std::min(i+4,hits.size()-1);
            if (hi>lo) {
                const double span=(hits[hi].timeMs-hits[lo].timeMs)/1000.;
                const double intervals=static_cast<double>(hi-lo);
                const double beat=(hits[i].timeMs-timing.startMs)/timing.beatMs;
                salience=std::max(salience,weights[W::Downbeats]*(intervals/8.)*
                    taiko::DenseBeatAccent(span/intervals,beat,timing.meter));
            }
        }
        p.accent.push_back(weights[W::Diagonals]*salience);
    }
    return p;
}

double BaseMusicalFit(Gesture g,const Phrase& p,TaikoStyle style) {
    const bool flow=style==TaikoStyle::Flow;
    // Texture is independent evidence, not a prescribed key count or
    // difficulty. The existing physical objective can override every bias.
    const auto& texture=p.texture;
    const double confidence=flow ? 0 : p.weights[W::Texture]*texture.confidence;
    const double motion=std::clamp(2*texture.motion+texture.activity,0.0,1.0);
    const double stable=confidence*(1-motion), moving=confidence*motion;
    switch (g) {
        case Gesture::TwoVoices: {
            const auto minority=p.minorityHits;
            // Recurrent, similarly represented voices give more evidence
            // for two direction pairs than one isolated colour change.
            return 3.0*2.0*minority/p.voice.size()*(double(minority)/(minority+1.0));
        }
        case Gesture::Stream: return flow ? 1.2 : .65+.55*stable;
        case Gesture::Drift: return flow ? .3 : .55+.45*stable;
        case Gesture::Pendulum: return 3.5*p.switches-1.1+.45*moving*p.switches;
        case Gesture::Echo: return 5.5*p.pairs-(flow ? 2.8 : .5)+
            .6*confidence*texture.activity*p.pairs;
        case Gesture::Anchor: return 2.2*(1-std::abs(p.switches-.55)*2)-.9+
            .35*stable*texture.bass*p.switches;
        case Gesture::Contour: return 3*p.uneven-.55+.65*moving*p.uneven;
    }
    return 0;
}

double MusicalFit(Gesture g,const Phrase& p,TaikoStyle style) {
    // An additive preference is monotonic even when a poor fit has a negative score.
    const double preference=p.weights[gestureWeights[static_cast<std::size_t>(g)]];
    return BaseMusicalFit(g,p,style)+3.*(preference-1.);
}

Shape Compose(Gesture gesture,const Phrase& phrase) {
    constexpr H stream[]={H::Left,H::Up,H::Down,H::Right};
    constexpr H answers[]={H::Right,H::Up,H::Down};
    constexpr H drift[]={H::Left,H::Up,H::Right,H::Up};
    Shape shape;
    int run=0, voice=0, turn=0;
    std::array<unsigned,2> strokes{};
    for (std::size_t j=0;j<phrase.tokens.size();++j) {
        const bool change=j && phrase.voice[j]!=phrase.voice[j-1];
        if (j && !phrase.echoSecond[j]) {
            const bool colourDouble=!change && (j==1 || phrase.voice[j-2]!=phrase.voice[j]) &&
                (j+1==phrase.tokens.size() || phrase.voice[j+1]!=phrase.voice[j]);
            if (!colourDouble) ++run;
        }
        H h=H::Left;
        switch (gesture) {
            case Gesture::TwoVoices: {
                // Each drum voice travels between two neighbouring headings.
                // Both voices can alternate fingers, including in colour runs.
                constexpr H pairs[2][2]={{H::Left,H::Up},{H::Right,H::Down}};
                const auto v=static_cast<unsigned>(phrase.voice[j]);
                h=pairs[v][strokes[v]++%2];
                break;
            }
            case Gesture::Stream: h=stream[j%4]; break;
            case Gesture::Drift: h=drift[j%4]; break;
            case Gesture::Pendulum: h=phrase.voice[j] ? H::Right : H::Left; break;
            case Gesture::Echo: h=stream[run%4]; break;
            case Gesture::Anchor:
                h=phrase.voice[j]==phrase.anchorRim ? H::Left : answers[voice++%3];
                break;
            case Gesture::Contour:
                if (j) turn+=change || phrase.tokens[j]/8>phrase.tokens[j-1]/8 ? 1 : -1;
                h=RotateHeading(H::Left,2*(turn%4));
                break;
        }
        shape.push_back(h);
    }
    return shape;
}

H Transform(H h,int symmetry) {
    if (symmetry>=4) h=MirrorHeadingVertical(h);
    return RotateHeading(h,2*(symmetry%4));
}

struct Hands {
    const TaikoWeights* weights=&kDefaultTaikoWeights;
    std::array<int,4> count{};
    std::array<std::int64_t,4> last{{-10000,-10000,-10000,-10000}};
    unsigned previous=0;
    std::int64_t lastTime=-10000;
    std::array<double,4> fatigue{};
    taiko::ReadingState reading;
    taiko::CoordinationHistory coordination;
    taiko::PatternHistory patterns;

    double Press(H h,std::int64_t ms,TaikoStyle style) {
        const unsigned keys=HeadingArrowMask(h);
        const double dt=previous ? (ms-lastTime)/1000.0 : 0.0;
        const auto& w=*weights;
        double cost=w[W::Coordination]*1.25*input_strain::CoordinationImpulse(keys,previous,dt);
        if (style==TaikoStyle::Musical)
            cost+=w.Value(W::Recovery)*coordination.Add(previous,keys,dt);
        for (int k=0;k<4;++k) {
            if (!(keys & (1u<<k))) continue;
            if (count[k]) {
                const double gap=(ms-last[k])/1000.0;
                const double impulse=input_strain::SameFingerImpulse(gap);
                cost+=w[W::Retrigger]*((style==TaikoStyle::Flow ? 6.0 : 5.0)*impulse*impulse+1.5*impulse);
                fatigue[k]*=std::exp(-gap/.48);
            }
            cost+=w[W::Retrigger]*.30*fatigue[k];
            fatigue[k]+=1.0;
            ++count[k];
            last[k]=ms;
        }
        if (previous && ((keys|previous)<=3 || ((keys|previous)&3)==0))
            cost+=w.Value(W::HandAlternation)*.125/(dt+.025);
        previous=keys;
        lastTime=ms;
        return cost;
    }

    double Imbalance() const {
        return (*weights)[W::Balance]*taiko::ExcessKeyImbalance(count);
    }
};

struct Motif {
    Shape original; // cardinal skeleton in canonical orientation
    Shape articulation; // complete eight-direction motif, shared by occurrences
    const Motif* parent=nullptr;
    std::vector<std::pair<std::size_t,std::size_t>> aligned;
    int occurrences=0;
    std::size_t uses=0;
    bool reference=false;
    std::size_t fastest=0;
    double beatMs=std::numeric_limits<double>::infinity();
};

struct Choice {
    double cost=std::numeric_limits<double>::infinity();
    double prior=0;
    Shape skeleton,played;
    Hands hands;
};

// Primary objective: satisfy the explicit restrictions. Secondary objective:
// optimize music, input and reading costs. No coefficient can buy a violation.
using SearchRank=std::pair<unsigned,double>;
SearchRank Rank(const Hands& hands,double cost) {
    return {hands.patterns.violations,cost};
}
SearchRank ChoiceRank(const Choice& choice) {
    return std::isfinite(choice.cost) ? Rank(choice.hands,choice.cost) :
        SearchRank{std::numeric_limits<unsigned>::max(),choice.cost};
}
bool BetterChoice(const Choice& a,const Choice& b) {
    return ChoiceRank(a)<ChoiceRank(b);
}

double NoteCost(H h,const Phrase& phrase,std::size_t j,
                const std::vector<TaikoHit>& hits,Hands& hands,TaikoStyle style) {
    const auto i=phrase.begin+j;
    const auto ms=hits[i].timeMs;
    const double inferredExcess=phrase.accent[j]-phrase.explicitAccent[j];
    const double recovered=style==TaikoStyle::Musical && IsDiagonal(h) &&
        inferredExcess>0. && hands.previous ?
        hands.coordination.Recovered((ms-hands.lastTime)/1000.) : 0.;
    double cost=hands.Press(h,ms,style);
    cost+=hands.reading.Add(h,i+1<hits.size() ? hits[i+1].timeMs-ms : 0,phrase.weights);
    if (IsDiagonal(h)) {
        const double before=i ? (ms-hits[i-1].timeMs)/1000.0 :
            std::numeric_limits<double>::infinity();
        const double after=i+1<hits.size() ? (hits[i+1].timeMs-ms)/1000.0 :
            std::numeric_limits<double>::infinity();
        cost+=phrase.weights[W::Coordination]*taiko::ChordContext(before,after);
    }
    cost*=phrase.weights.Value(W::Comfort);
    if (!IsDiagonal(h)) cost+=phrase.accent[j];
    else if (style==TaikoStyle::Musical)
        cost+=taiko::InferredAccentPenalty(inferredExcess,
            phrase.weights[W::Recovery]*recovered);
    if (phrase.weights.HasDistribution()) cost+=hands.patterns.Add(h,phrase.weights);
    return cost;
}

double EvaluatePlayed(const Shape& played,const Phrase& phrase,
                      const std::vector<TaikoHit>& hits,Hands& hands,TaikoStyle style) {
    double cost=0;
    for (std::size_t j=0;j<played.size();++j)
        cost+=NoteCost(played[j],phrase,j,hits,hands,style);
    return cost;
}

// Bounded search over articulation, with the cardinal skeleton intact.
// Evaluate both neighbouring diagonals and the single-key alternative.
constexpr std::size_t articulationWidth=4;
struct ArticulationState {
    Hands hands;
    std::array<H,maxPhrase> played{};
    double cost=0;
};
SearchRank ArticulationRank(const ArticulationState& s) {
    return Rank(s.hands,s.cost+.42*s.hands.Imbalance());
}

void Consider(const Shape& base,int symmetry,const Phrase& phrase,
              const std::vector<TaikoHit>& hits,const Hands& entering,
              TaikoStyle style,double prior,Choice& best) {
    Shape skeleton=base;
    for (auto& h:skeleton) h=Transform(h,symmetry);
    // Common unaccented phrase: no inner search or fixed-size state copies.
    if (std::none_of(phrase.accent.begin(),phrase.accent.end(),[&](double v){return taiko::AllowsDiagonal(phrase.weights,v);})) {
        auto hands=entering;
        const double performed=EvaluatePlayed(skeleton,phrase,hits,hands,style);
        const double cost=prior+performed+.42*hands.Imbalance();
        if (Rank(hands,cost)<ChoiceRank(best)) {
            best.cost=cost;
            best.prior=prior;
            best.hands=hands;
            best.played=skeleton;
            best.skeleton=std::move(skeleton);
        }
        return;
    }
    std::array<ArticulationState,articulationWidth> beam{};
    std::array<ArticulationState,articulationWidth> next{};
    beam[0].hands=entering;
    std::size_t size=1;
    for (std::size_t j=0;j<skeleton.size();++j) {
        std::size_t n=0;
        const int alternatives=taiko::AllowsDiagonal(phrase.weights,phrase.accent[j]) ? 3 : 1;
        for (std::size_t parent=0;parent<size;++parent) {
            for (int k=0;k<alternatives;++k) {
                auto state=beam[parent];
                const H h=RotateHeading(skeleton[j],k==0 ? 0 : k==1 ? 1 : -1);
                state.played[j]=h;
                state.cost+=NoteCost(h,phrase,j,hits,state.hands,style);
                const auto rank=ArticulationRank(state);
                std::size_t pos=0;
                while (pos<n && ArticulationRank(next[pos])<=rank) ++pos;
                if (pos==articulationWidth) continue;
                if (n<articulationWidth) ++n;
                for (std::size_t z=n-1;z>pos;--z) next[z]=next[z-1];
                next[pos]=state;
            }
        }
        size=n;
        beam.swap(next);
    }
    const auto& chosen=beam[0];
    const double cost=prior+ArticulationRank(chosen).second;
    if (Rank(chosen.hands,cost)>=ChoiceRank(best)) return;
    best.cost=cost;
    best.prior=prior;
    best.hands=chosen.hands;
    best.played.assign(chosen.played.begin(),chosen.played.begin()+skeleton.size());
    best.skeleton=std::move(skeleton);
}

// Three skeleton families at most, including the locally selected one.
// Equivalence is independent of the absolute rotation or reflection.
constexpr std::size_t familyWidth=3;
bool EquivalentSkeleton(const Choice& a,const Choice& b) {
    if (a.skeleton.size()!=b.skeleton.size()) return false;
    for (int s=0;s<8;++s) {
        bool equal=true;
        for (std::size_t j=0;j<a.skeleton.size();++j)
            if (Transform(a.skeleton[j],s)!=b.skeleton[j]) { equal=false; break; }
        if (equal) return true;
    }
    return false;
}
void OfferChoice(Choice candidate,Choice& best,std::vector<Choice>* alternatives) {
    if (BetterChoice(candidate,best)) best=candidate;
    if (alternatives)
        taiko::RetainCandidate(*alternatives,std::move(candidate),familyWidth,EquivalentSkeleton,BetterChoice);
}

double GestureCost(const Shape& base,Gesture g,const Phrase& p,const std::vector<TaikoHit>& hits,
                   TaikoStyle style,std::size_t fastest) {
    // Avoid a featureless constant heading on long monochrome runs.
    const bool bends=std::adjacent_find(base.begin(),base.end(),
                                         std::not_equal_to<H>{})!=base.end();
    const double monotone=(base.size()>2 && !bends) ? base.size()*3.0 : 0;
    // Audition a repeated gesture at its fastest occurrence before
    // teaching it to the player in a slower section.
    double speedCost=0;
    if (fastest!=p.begin) {
        Hands fresh;
        fresh.weights=&p.weights;
        for (std::size_t j=0;j<base.size();++j)
            speedCost+=fresh.Press(base[j],hits[fastest+j].timeMs,style);
    }
    double articulation=0;
    for (std::size_t j=1;j<base.size();++j)
        if (p.echoSecond[j] && base[j]==base[j-1]) articulation+=3.0;
    return monotone+.75*p.weights.Value(W::Comfort)*speedCost-MusicalFit(g,p,style)*base.size()
        -(style==TaikoStyle::Musical ? p.weights[W::Echo]*articulation : 0);
}

// A composition uses the very same note evidence as its containing phrase.
// Recompute only the local musical descriptors; keep the original accents,
// voices so all candidates pay the same per-note costs.
Phrase SlicePhrase(const Phrase& p,std::size_t begin,std::size_t end) {
    Phrase part{p.weights};
    part.begin=p.begin+begin;
    part.beatMs=p.beatMs;
    part.texture=p.texture;
    part.tokens.assign(p.tokens.begin()+begin,p.tokens.begin()+end);
    part.tokens[0]%=8;
    part.voice.assign(p.voice.begin()+begin,p.voice.begin()+end);
    part.accent.assign(p.accent.begin()+begin,p.accent.begin()+end);
    part.explicitAccent.assign(p.explicitAccent.begin()+begin,p.explicitAccent.begin()+end);
    part.echoSecond.assign(p.echoSecond.begin()+begin,p.echoSecond.begin()+end);
    part.echoSecond[0]=false;
    const auto n=end-begin;
    std::size_t run=0,changes=0,pairs=0,echoes=0,rim=0,uneven=0;
    for (std::size_t j=0;j<n;++j) {
        if (j && part.voice[j]!=part.voice[j-1]) {
            ++changes;
            if (run==2) pairs+=2;
            run=0;
        }
        ++run;
        rim+=part.voice[j];
        echoes+=2*part.echoSecond[j];
        if (j>1 && part.tokens[j]/8!=part.tokens[j-1]/8) ++uneven;
    }
    if (run==2) pairs+=2;
    part.switches=double(changes)/std::max<std::size_t>(1,n-1);
    part.pairs=double(std::max(pairs,echoes))/n;
    part.uneven=double(uneven)/std::max<std::size_t>(1,n-2);
    part.anchorRim=rim*2>n;
    part.minorityHits=std::min(rim,n-rim);
    return part;
}

constexpr std::array<Gesture,7> gestures{{Gesture::Stream,Gesture::Pendulum,
    Gesture::Echo,Gesture::Anchor,Gesture::Contour,Gesture::Drift,Gesture::TwoVoices}};

double BestMusicalFit(const Phrase& p) {
    double best=-std::numeric_limits<double>::infinity();
    for (auto g:gestures) best=std::max(best,MusicalFit(g,p,TaikoStyle::Musical));
    return best*p.tokens.size();
}

// Compare a composite candidate to the original motif under a single
// square symmetry, not independently rotated fragments.
double InheritanceCost(const Shape& first,const Shape& second,int symmetry,
                       const Motif* related,const TaikoMotifIndex::Match* match,
                       std::size_t prefixSize,double weight) {
    if (!related) return 0;
    const auto headingAt=[&](std::size_t q) {
        return q<first.size() ? first[q] : Transform(second[q-first.size()],symmetry);
    };
    auto minimum=std::numeric_limits<std::size_t>::max();
    for (int s=0;s<8;++s) {
        std::size_t mismatch=0;
        if (match) {
            for (const auto& [q,r]:match->aligned)
                mismatch+=Transform(headingAt(q),s)!=related->original[r];
        } else {
            for (std::size_t j=0;j<prefixSize;++j)
                mismatch+=Transform(headingAt(j),s)!=related->original[j];
        }
        minimum=std::min(minimum,mismatch);
    }
    return weight*minimum;
}

void ConsiderComposition(const Phrase& p,const TaikoBeatmap& map,const TaikoAudio& audio,
                         const Hands& entering,const Motif& motif,
                         const Motif* related,const TaikoMotifIndex::Match* match,
                         std::size_t prefixSize,double inheritanceWeight,Choice& best,
                         std::vector<Choice>* alternatives) {
    const auto n=p.tokens.size();
    // Rank split locations by evidence from the local rhythm, rather than
    // imposing a split on every phrase. Include a central alternative even
    // when both halves have the same timbre or rhythm.
    const auto boundary=[&](std::size_t cut) {
        const auto& hits=map.notes;
        const auto i=p.begin+cut;
        return taiko::PhraseBoundaryEvidence(hits[i-1].timeMs-hits[i-2].timeMs,
            hits[i].timeMs-hits[i-1].timeMs,hits[i+1].timeMs-hits[i].timeMs,p.echoSecond[cut]);
    };
    const auto cuts=taiko::CompositionCuts(n,[&](std::size_t cut) {
        return BestMusicalFit(SlicePhrase(p,0,cut))+BestMusicalFit(SlicePhrase(p,cut,n))+boundary(cut);
    });
    constexpr std::size_t prefixWidth=2;
    const double compositionCost=1.5+4.*(1.-p.weights[W::Composition]);
    for (const auto cut:cuts) {
        if (!cut) continue;
        auto left=SlicePhrase(p,0,cut),right=SlicePhrase(p,cut,n);
        if (p.weights.Value(W::Texture)>0) {
            left.texture=DescribeTaikoTexture(audio.spectrum,map.notes[left.begin].timeMs,
                                          map.notes[left.begin+cut-1].timeMs);
            right.texture=DescribeTaikoTexture(audio.spectrum,map.notes[right.begin].timeMs,
                                           map.notes[p.begin+n-1].timeMs);
        }
        // Keep the best orientation of each left gesture, then the best
        // two distinct left candidates. Never enumerate all pairs of
        // gestures, orientations and chord choices.
        std::vector<Choice> prefixes;
        prefixes.reserve(gestures.size());
        for (auto g:gestures) {
            if (g==Gesture::TwoVoices && left.switches==0) continue;
            const auto base=Compose(g,left);
            const double prior=GestureCost(base,g,left,map.notes,TaikoStyle::Musical,motif.fastest);
            Choice candidate;
            for (int s=0;s<8;++s)
                Consider(base,s,left,map.notes,entering,TaikoStyle::Musical,prior,candidate);
            taiko::RetainCandidate(prefixes,std::move(candidate),prefixWidth,
                [](const Choice& a,const Choice& b) {
                    return a.skeleton==b.skeleton && a.played==b.played;
                },BetterChoice);
        }
        for (const auto& prefix:prefixes) {
            // Imbalance is a terminal term, not a charge for each fragment.
            const double partial=prefix.cost-.42*prefix.hands.Imbalance()+compositionCost-boundary(cut);
            Choice suffix;
            for (auto g:gestures) {
                if (g==Gesture::TwoVoices && right.switches==0) continue;
                const auto base=Compose(g,right);
                const double prior=partial+GestureCost(base,g,right,map.notes,
                    TaikoStyle::Musical,motif.fastest+cut);
                for (int s=0;s<8;++s) {
                    const double inheritance=InheritanceCost(prefix.skeleton,base,s,
                        related,match,prefixSize,inheritanceWeight);
                    Consider(base,s,right,map.notes,prefix.hands,TaikoStyle::Musical,
                             prior+inheritance,suffix);
                }
            }
            if (!alternatives && !BetterChoice(suffix,best)) continue;
            // The suffix prior includes the evaluated prefix. Remove that
            // physical cost before storing the combined musical prior:
            // the chart-wide search will evaluate both parts again.
            suffix.prior+=prefix.prior-(prefix.cost-.42*prefix.hands.Imbalance());
            // Preserve the combined cardinal skeleton for all future exact
            // and approximate occurrences of this musical motif.
            suffix.skeleton.insert(suffix.skeleton.begin(),prefix.skeleton.begin(),prefix.skeleton.end());
            suffix.played.insert(suffix.played.begin(),prefix.played.begin(),prefix.played.end());
            OfferChoice(std::move(suffix),best,alternatives);
        }
    }
}

std::vector<Phrase> AnalyzePhrases(const TaikoBeatmap& map,const TaikoOptions& options,
                                  const TaikoAudio& audio,
                                  std::map<std::vector<int>,Motif>& motifs,
                                  const std::atomic<bool>* cancelled) {
    std::vector<Phrase> phrases;
    std::size_t section=0, pulseEnd=0;
    double pulse=0;
    for (std::size_t start=0;start<map.notes.size();) {
        if (TaikoCancelled(cancelled)) return {};
        while (section+1<map.timing.size() && map.notes[start].timeMs>=map.timing[section+1].startMs)
            ++section;
        const auto& timing=map.timing[section];
        if (start>=pulseEnd) {
            const double bar=timing.beatMs*timing.meter;
            const double boundary=timing.startMs+
                (std::floor((map.notes[start].timeMs-timing.startMs+1.0)/bar)+1)*bar;
            pulseEnd=start+1;
            while (pulseEnd<map.notes.size() &&
                   map.notes[pulseEnd].timeMs+1.0<boundary &&
                   (section+1==map.timing.size() ||
                    map.notes[pulseEnd].timeMs<map.timing[section+1].startMs)) ++pulseEnd;
            pulse=TaikoLocalPulse(map,start,pulseEnd,timing);
        }
        const auto end=PhraseEnd(map,start,section,pulse*(options.grid==TaikoGrid::HalfSpeed ? 2 : 1),options.style);
        phrases.push_back(Describe(map,start,end,map.timing[section],audio,options.style,options.weights));
        auto& motif=motifs[phrases.back().tokens];
        ++motif.uses;
        if (map.timing[section].beatMs<motif.beatMs) {
            motif.fastest=start;
            motif.beatMs=map.timing[section].beatMs;
        }
        start=end;
    }
    return phrases;
}

struct AlternatePhrase {
    Shape played,skeleton;
    double priorDelta=0;
};
struct PlannedPhrase {
    Shape played;
    Shape skeleton;
    Motif* motif=nullptr;
    bool lockedArticulation=false;
    std::vector<AlternatePhrase> alternatives;
};

// A motif is a complete gesture, not a skeleton plus independent accents.
// Normalize all initial proposals, retain a bounded set of representative
// articulations, then score each against every occurrence's actual context.
// This avoids selecting the first (often rested) occurrence as the template.
int ShapeSymmetry(const Shape& canonical,const Shape& occurrence) {
    for (int s=0;s<8;++s) {
        bool equal=canonical.size()==occurrence.size();
        for (std::size_t j=0;equal && j<canonical.size();++j)
            equal=Transform(canonical[j],s)==occurrence[j];
        if (equal) return s;
    }
    return -1;
}

int InverseSymmetry(int symmetry) {
    return symmetry>=4 ? symmetry : (4-symmetry)%4;
}

struct MotifOccurrence {
    std::size_t index;
    int symmetry;
    Hands entering;
};
struct MotifGroup {
    Motif* motif;
    std::vector<MotifOccurrence> occurrences;
};

bool ResolveMotifArticulation(const TaikoBeatmap& map,const std::vector<Phrase>& phrases,
                             TaikoStyle style,std::vector<PlannedPhrase>& plan,
                             const std::atomic<bool>* cancelled) {
    if (plan.empty()) return true;
    std::map<const Motif*,std::size_t> indices;
    std::vector<MotifGroup> groups;
    Hands entering;
    entering.weights=&phrases.front().weights;
    for (std::size_t i=0;i<plan.size();++i) {
        if (TaikoCancelled(cancelled)) return false;
        auto& p=plan[i];
        auto& motif=*p.motif;
        if (p.skeleton.size()>=2 && (motif.uses>1 || motif.reference || motif.parent)) {
            const int s=ShapeSymmetry(motif.original,p.skeleton);
            if (s<0) return false; // exact motifs must be square-symmetric
            const auto [it,inserted]=indices.emplace(&motif,groups.size());
            if (inserted) groups.push_back({&motif,{}});
            groups[it->second].occurrences.push_back({i,s,entering});
        }
        EvaluatePlayed(p.played,phrases[i],map.notes,entering,style);
    }
    // First appearance order is topological: a variation can only refer to
    // an earlier remembered motif. Shared positions inherit full directions,
    // while unmatched positions retain their own musical articulation.
    for (auto& group:groups) {
        if (TaikoCancelled(cancelled)) return false;
        auto& motif=*group.motif;
        auto base=motif.original;
        std::vector<bool> fixed(base.size());
        Shape inherited=base;
        if (motif.parent && !motif.parent->articulation.empty()) {
            const auto& parent=*motif.parent;
            std::size_t bestMismatch=motif.aligned.size()+1;
            int alignment=0;
            for (int s=0;s<8;++s) {
                std::size_t mismatch=0;
                for (const auto& [q,r]:motif.aligned)
                    mismatch+=base[q]!=Transform(parent.original[r],s);
                if (mismatch<bestMismatch) { bestMismatch=mismatch; alignment=s; }
            }
            for (const auto& [q,r]:motif.aligned) {
                fixed[q]=true;
                base[q]=Transform(parent.original[r],alignment);
                inherited[q]=Transform(parent.articulation[r],alignment);
            }
        }
        const auto applyInheritance=[&](Shape& shape) {
            for (std::size_t j=0;j<shape.size();++j)
                if (fixed[j]) shape[j]=inherited[j];
        };
        std::map<Shape,std::size_t> votes;
        for (const auto& occurrence:group.occurrences) {
            Shape canonical=plan[occurrence.index].played;
            for (auto& h:canonical) h=Transform(h,InverseSymmetry(occurrence.symmetry));
            applyInheritance(canonical);
            ++votes[std::move(canonical)];
        }
        // The cardinal alternative remains available even when every local
        // proposal used a chord. Inherited anchors are not optional.
        Shape fallback=base;
        applyInheritance(fallback);
        std::vector<std::pair<Shape,std::size_t>> candidates(votes.begin(),votes.end());
        constexpr std::size_t candidateBudget=6;
        const auto count=std::min(candidateBudget,candidates.size());
        std::partial_sort(candidates.begin(),candidates.begin()+count,candidates.end(),
            [](const auto& a,const auto& b) {
                return a.second!=b.second ? a.second>b.second : a.first<b.first;
            });
        candidates.resize(count);
        const auto offer=[&](Shape candidate) {
            if (std::none_of(candidates.begin(),candidates.end(),[&](const auto& item) {
                    return item.first==candidate;
                })) candidates.emplace_back(std::move(candidate),0);
        };
        offer(fallback);
        // A previous shared articulation is a valid candidate when the
        // final orientations are auditioned. Local winners alone may miss
        // a musically useful chord, especially on repeated dense phrases.
        if (!motif.articulation.empty()) {
            auto prior=motif.articulation;
            applyInheritance(prior);
            offer(std::move(prior));
        }
        // Add both sides of the strongest common accent as proposals, not
        // a prescribed chord quota. All occurrences must support it and the
        // same physical/musical objective may still choose the single tap.
        std::size_t accentPosition=base.size();
        double evidence=0;
        std::vector<double> sharedAccent(base.size());
        for (std::size_t j=0;j<base.size();++j) {
            if (fixed[j]) continue;
            double sum=0,inferred=0;
            std::size_t supporting=0;
            bool eligible=true;
            for (const auto& occurrence:group.occurrences) {
                const auto& phrase=phrases[occurrence.index];
                eligible &= taiko::AllowsDiagonal(phrase.weights,phrase.accent[j]);
                sum+=phrase.accent[j];
                const auto excess=std::max(0.,phrase.accent[j]-phrase.explicitAccent[j]);
                inferred+=excess;
                supporting+=excess>0.;
            }
            const auto uses=group.occurrences.size();
            if (eligible && style==TaikoStyle::Musical)
                sharedAccent[j]=taiko::SharedAccentEvidence(inferred/uses,uses,
                    static_cast<double>(supporting)/uses,
                    phrases[group.occurrences.front().index].weights[W::Motifs]);
            if (eligible && sum+sharedAccent[j]*uses>evidence) {
                evidence=sum+sharedAccent[j]*uses;accentPosition=j;
            }
        }
        if (accentPosition<base.size()) {
            for (int direction:{-1,1}) {
                auto chord=fallback;
                chord[accentPosition]=RotateHeading(base[accentPosition],direction);
                offer(std::move(chord));
            }
        }
        Shape selected;
        std::pair<std::uint64_t,double> best{std::numeric_limits<std::uint64_t>::max(),
            std::numeric_limits<double>::infinity()};
        for (const auto& candidate:candidates) {
            std::uint64_t violations=0;
            double cost=0;
            Hands hands;
            for (std::size_t k=0;k<group.occurrences.size();++k) {
                if (TaikoCancelled(cancelled)) return false;
                const auto& occurrence=group.occurrences[k];
                // Consecutive repetitions are one physical passage, not
                // independent auditions with the OLD chord history reset
                // at each boundary. Carry the candidate's actual hands.
                if (!k || group.occurrences[k-1].index+1!=occurrence.index)
                    hands=occurrence.entering;
                const auto before=hands.patterns.violations;
                const auto& phrase=phrases[occurrence.index];
                for (std::size_t j=0;j<candidate.first.size();++j) {
                    cost+=NoteCost(Transform(candidate.first[j],occurrence.symmetry),
                        phrase,j,map.notes,hands,style);
                    // Shared evidence competes with the full performed
                    // physical cost, not a local per-occurrence override.
                    if (!IsDiagonal(candidate.first[j])) cost+=sharedAccent[j];
                }
                const bool continues=k+1<group.occurrences.size() &&
                    group.occurrences[k+1].index==occurrence.index+1;
                // The next occurrence is scored in full on the next step.
                // Only an actual exit receives one lookahead/balance term.
                if (!continues) {
                    if (occurrence.index+1<plan.size())
                        cost+=NoteCost(plan[occurrence.index+1].played.front(),
                            phrases[occurrence.index+1],0,map.notes,hands,style);
                    cost+=.42*hands.Imbalance();
                }
                violations+=hands.patterns.violations-before;
            }
            const auto rank=std::make_pair(violations,cost);
            if (rank<best) { best=rank; selected=candidate.first; }
        }
        motif.original=std::move(base);
        motif.articulation=std::move(selected);
        for (const auto& occurrence:group.occurrences) {
            auto& phrase=plan[occurrence.index];
            phrase.skeleton=motif.original;
            phrase.played=motif.articulation;
            for (auto& h:phrase.skeleton) h=Transform(h,occurrence.symmetry);
            for (auto& h:phrase.played) h=Transform(h,occurrence.symmetry);
            phrase.lockedArticulation=true;
        }
    }
    return true;
}

struct ThemeTransition {
    std::array<std::array<bool,8>,8> mismatch{};
    bool active=false;
};

unsigned CompatibleTransforms(const Shape& reference,const Shape& candidate,int symmetry) {
    if (reference.size()!=candidate.size()) return 0;
    unsigned compatible=0;
    for (int s=0;s<8;++s) {
        bool equal=true;
        for (std::size_t j=0;j<reference.size();++j)
            if (Transform(reference[j],s)!=Transform(candidate[j],symmetry)) {
                equal=false;
                break;
            }
        if (equal) compatible|=1u<<s;
    }
    return compatible;
}

std::vector<ThemeTransition> ThemeTransitions(const std::vector<Phrase>& phrases,
                                              const std::vector<PlannedPhrase>& plan) {
    std::map<std::vector<int>,std::size_t> ids;
    std::vector<TaikoPhraseSignature> signatures;
    signatures.reserve(phrases.size());
    for (const auto& phrase:phrases) {
        const auto it=ids.emplace(phrase.tokens,ids.size()).first;
        signatures.push_back({it->second,phrase.entryGap});
    }
    const auto links=FindTaikoThemeLinks(signatures);
    std::vector<ThemeTransition> transitions(phrases.size());
    for (std::size_t i=1;i<phrases.size();++i) {
        const auto ref=links[i];
        if (ref==kNoTaikoThemeLink) continue;
        std::array<unsigned,8> before{},after{};
        unsigned anyBefore=0,anyAfter=0;
        for (int s=0;s<8;++s) {
            before[s]=CompatibleTransforms(plan[ref-1].played,plan[i-1].played,s);
            after[s]=CompatibleTransforms(plan[ref].played,plan[i].played,s);
            anyBefore|=before[s];
            anyAfter|=after[s];
        }
        // A changed skeleton (rather than just an accent or orientation) is
        // not a reliable reference. Leave those transitions unconstrained.
        if (!anyBefore || !anyAfter) continue;
        auto& transition=transitions[i];
        for (int a=0;a<8;++a)
            for (int b=0;b<8;++b) {
                transition.mismatch[a][b]=(before[a]&after[b])==0;
                transition.active|=transition.mismatch[a][b];
            }
    }
    return transitions;
}

// Search a bounded lattice of phrase candidates across the entire chart.
// Repeated/reference motifs keep their skeleton; isolated motifs may also
// use locally retained alternative skeletons.
constexpr std::size_t beamWidth=16;
struct BeamState {
    Hands hands;
    double cost=0;
    std::uint8_t parent=0, variant=0;
    unsigned themeBreaks=0;
};
struct BeamTrace {
    std::uint8_t parent=0, variant=0;
};

auto BeamRank(const BeamState& state,double balanceWeight) {
    // Explicit user bans first, recognizable musical themes second, then
    // physical comfort and balance. A cheap local transition cannot buy a
    // broken recurring theme. Other searches leave themeBreaks at zero.
    return std::make_tuple(state.hands.patterns.violations,state.themeBreaks,
        state.cost+balanceWeight*state.hands.Imbalance());
}

bool SameFuture(const Hands& a,const Hands& b) {
    return a.count==b.count && a.last==b.last && a.previous==b.previous &&
        a.lastTime==b.lastTime && a.fatigue==b.fatigue && a.reading==b.reading &&
        a.coordination.load==b.coordination.load && a.patterns==b.patterns;
}

template<std::size_t Width>
void SelectBeam(std::vector<BeamState>& candidates,std::vector<BeamState>& next,
                std::array<BeamTrace,Width>& trace,double weight,bool keepVariant) {
    // Stable tie breaking guarantees reproducibility without random seeds.
    std::stable_sort(candidates.begin(),candidates.end(),[weight](const auto& a,const auto& b) {
        return BeamRank(a,weight)<BeamRank(b,weight);
    });
    next.clear();
    for (const auto& candidate:candidates) {
        if (std::any_of(next.begin(),next.end(),[&](const auto& prior) {
                return (!keepVariant || prior.variant==candidate.variant) &&
                    SameFuture(prior.hands,candidate.hands);
            })) continue;
        trace[next.size()]={candidate.parent,candidate.variant};
        next.push_back(candidate);
        if (next.size()==Width) break;
    }
}

constexpr double prefixBalance=.65, finalBalance=2.0;

void OptimizePlan(const TaikoBeatmap& map,const std::vector<Phrase>& phrases,
                          TaikoStyle style,std::vector<PlannedPhrase>& plan,
                          const std::atomic<bool>* cancelled) {
    if (plan.size()<2) return;
    constexpr double changeCost=1.25;
    // Zero motif preference explicitly opts out of cross-phrase theme links.
    const auto themes=style==TaikoStyle::Musical && phrases.front().weights.Value(W::Motifs)>0. ?
        ThemeTransitions(phrases,plan) :
        std::vector<ThemeTransition>{};
    std::vector<BeamState> beam(1), candidates, next;
    candidates.reserve(beamWidth*8*familyWidth);
    next.reserve(beamWidth);
    std::vector<std::array<BeamTrace,beamWidth>> history;
    history.reserve(plan.size());
    BeamState baseline;
    baseline.hands.weights=beam.front().hands.weights=&phrases.front().weights;
    for (std::size_t i=0;i<plan.size();++i) {
        if (TaikoCancelled(cancelled)) return;
        const auto& p=phrases[i];
        const auto& original=plan[i].played;
        // Retain the complete original solution as a fallback, scored by
        // exactly the same objective as the search.
        baseline.cost+=EvaluatePlayed(original,p,map.notes,baseline.hands,style);
        const bool incomingTheme=!themes.empty() && themes[i].active;
        const bool outgoingTheme=!themes.empty() && i+1<themes.size() && themes[i+1].active;
        if (incomingTheme && themes[i].mismatch[0][0]) ++baseline.themeBreaks;
        candidates.clear();
        const auto& alternatives=plan[i].alternatives;
        const bool allowAlternatives=style==TaikoStyle::Musical &&
            !incomingTheme && !outgoingTheme && !plan[i].lockedArticulation && plan[i].motif &&
            plan[i].motif->uses==1 && !plan[i].motif->reference;
        const auto families=allowAlternatives ? alternatives.size()+1 : std::size_t(1);
        for (std::size_t family=0;family<families;++family) {
            const auto& base=family ? alternatives[family-1].played : original;
            const double priorDelta=family ? alternatives[family-1].priorDelta : 0;
            std::array<Shape,8> variants;
            for (int s=0;s<8;++s) {
                auto& shape=variants[s];
                shape.reserve(base.size());
                for (auto h:base) shape.push_back(Transform(h,s));
                // Preserve symmetry identity when the next theme needs it.
                if (!incomingTheme && !outgoingTheme &&
                    std::find(variants.begin(),variants.begin()+s,shape)!=variants.begin()+s)
                    continue;
                for (std::size_t parent=0;parent<beam.size();++parent) {
                    auto state=beam[parent];
                    state.parent=static_cast<std::uint8_t>(parent);
                    state.variant=static_cast<std::uint8_t>(family*8+s);
                    if (incomingTheme && themes[i].mismatch[beam[parent].variant%8][s])
                        ++state.themeBreaks;
                    state.cost+=EvaluatePlayed(shape,p,map.notes,state.hands,style)+priorDelta;
                    if (state.variant) state.cost+=changeCost;
                    candidates.push_back(state);
                }
            }
        }
        const double weight=i+1==plan.size() ? finalBalance : prefixBalance;
        std::array<BeamTrace,beamWidth> trace{};
        SelectBeam(candidates,next,trace,weight,outgoingTheme);
        history.push_back(trace);
        beam.swap(next);
    }
    if (BeamRank(beam.front(),finalBalance)>=BeamRank(baseline,finalBalance)) return;
    std::size_t selected=0;
    for (std::size_t i=plan.size();i>0;--i) {
        const auto choice=history[i-1][selected];
        auto& phrase=plan[i-1];
        const auto family=choice.variant/8;
        if (family) {
            phrase.played=std::move(phrase.alternatives[family-1].played);
            phrase.skeleton=std::move(phrase.alternatives[family-1].skeleton);
        }
        for (auto& h:phrase.skeleton) h=Transform(h,choice.variant%8);
        for (auto& h:phrase.played) h=Transform(h,choice.variant%8);
        selected=choice.parent;
    }
}

// Refine the chart-wide articulation after orientation. Shared motifs
// may supply independent PROPOSALS, but must be reconciled before any
// route is emitted. A proposal is never the final repeated gesture.
void RefineAccents(const TaikoBeatmap& map,const std::vector<Phrase>& phrases,
                   std::vector<PlannedPhrase>& plan,const std::atomic<bool>* cancelled,
                   bool sharedProposals=false) {
    bool accented=false;
    for (std::size_t i=0;i<phrases.size() && !accented;++i) {
        if (plan[i].lockedArticulation && !sharedProposals) continue;
        const auto& p=phrases[i];
        accented=std::any_of(p.accent.begin(),p.accent.end(),[&](double a){return taiko::AllowsDiagonal(p.weights,a);});
    }
    if (!accented) return;

    std::vector<BeamState> beam(1),next,choices;
    next.reserve(articulationWidth);
    choices.reserve(3*articulationWidth);
    std::vector<std::array<BeamTrace,articulationWidth>> trace(map.notes.size());
    BeamState original;
    original.hands.weights=beam.front().hands.weights=&phrases.front().weights;
    for (std::size_t i=0;i<phrases.size();++i) {
        if (TaikoCancelled(cancelled)) return;
        const auto& p=phrases[i];
        for (std::size_t j=0;j<p.tokens.size();++j) {
            const auto note=p.begin+j;
            const bool locked=plan[i].lockedArticulation && !sharedProposals;
            const auto base=locked ? plan[i].played[j] : plan[i].skeleton[j];
            original.cost+=NoteCost(plan[i].played[j],p,j,map.notes,original.hands,TaikoStyle::Musical);
            const int forms=!locked && taiko::AllowsDiagonal(p.weights,p.accent[j]) ? 3 : 1;
            choices.clear();
            for (int k=0;k<forms;++k) {
                const auto h=RotateHeading(base,k==2 ? -1 : k);
                for (std::size_t parent=0;parent<beam.size();++parent) {
                    auto state=beam[parent];
                    state.cost+=NoteCost(h,p,j,map.notes,state.hands,TaikoStyle::Musical);
                    state.parent=static_cast<std::uint8_t>(parent);
                    state.variant=static_cast<std::uint8_t>(h);
                    choices.push_back(state);
                }
            }
            const double weight=note+1==map.notes.size() ? finalBalance : prefixBalance;
            SelectBeam(choices,next,trace[note],weight,false);
            beam.swap(next);
        }
    }
    if (BeamRank(beam.front(),finalBalance)>=BeamRank(original,finalBalance)) return;
    std::size_t selected=0;
    for (std::size_t i=plan.size();i>0;--i) {
        auto& played=plan[i-1].played;
        for (std::size_t j=played.size();j>0;--j) {
            const auto step=trace[phrases[i-1].begin+j-1][selected];
            played[j-1]=static_cast<H>(step.variant);
            selected=step.parent;
        }
    }
}

// Hard bans take precedence over motif geometry. Usually the preceding
// search already satisfies them. Only if it did not, search all allowed
// single-key headings and eligible diagonals with the same note objective.
// Never publish a route that violates a requested restriction.
bool EnforcePatternBans(const TaikoBeatmap& map,const std::vector<Phrase>& phrases,
                        TaikoStyle style,std::vector<PlannedPhrase>& plan,
                        const std::atomic<bool>* cancelled) {
    const auto& weights=phrases.front().weights;
    const auto forbidden=weights.ForbiddenEvents();
    if (!forbidden) return true;
    taiko::PatternHistory check;
    bool valid=true;
    for (const auto& phrase:plan) for (auto h:phrase.played) {
        valid&=(check.Events(h)&forbidden)==0;
        check.Push(h);
    }
    if (valid) return true;
    std::vector<BeamState> beam(1),choices,next;
    beam.front().hands.weights=&weights;
    choices.reserve(beamWidth*8);
    next.reserve(beamWidth);
    std::vector<std::array<BeamTrace,beamWidth>> trace(map.notes.size());
    constexpr std::array<H,8> headings{{H::Up,H::Right,H::Down,H::Left,
        H::UpRight,H::DownRight,H::DownLeft,H::UpLeft}};
    for (std::size_t i=0;i<phrases.size();++i) {
        if (TaikoCancelled(cancelled)) return false;
        const auto& p=phrases[i];
        for (std::size_t j=0;j<p.tokens.size();++j) {
            const auto note=p.begin+j;
            const auto original=plan[i].played[j];
            choices.clear();
            for (auto h:headings) {
                if (IsDiagonal(h) && !taiko::AllowsDiagonal(weights,p.accent[j])) continue;
                for (std::size_t parent=0;parent<beam.size();++parent) {
                    const auto& prior=beam[parent];
                    if (prior.hands.patterns.Events(h)&forbidden) continue;
                    auto state=prior;
                    // Keep the chosen musical route when it is compatible
                    // with the restrictions; do not make a new hard rule.
                    if (h!=original) state.cost+=2.*weights[W::Motifs];
                    state.cost+=NoteCost(h,p,j,map.notes,state.hands,style);
                    state.parent=static_cast<std::uint8_t>(parent);
                    state.variant=static_cast<std::uint8_t>(h);
                    choices.push_back(state);
                }
            }
            if (choices.empty()) return false;
            const double weight=note+1==map.notes.size() ? finalBalance : prefixBalance;
            SelectBeam(choices,next,trace[note],weight,false);
            beam.swap(next);
        }
    }
    std::size_t selected=0;
    for (std::size_t i=plan.size();i>0;--i) {
        auto& played=plan[i-1].played;
        for (std::size_t j=played.size();j>0;--j) {
            const auto step=trace[phrases[i-1].begin+j-1][selected];
            played[j-1]=static_cast<H>(step.variant);
            selected=step.parent;
        }
    }
    return true;
}

} // namespace

bool GenerateTaikoPatterns(const TaikoBeatmap& map,const TaikoOptions& options,
                           const TaikoAudio& audio,Chart& route,const std::atomic<bool>* cancelled) {
    std::map<std::vector<int>,Motif> motifs;
    // Prefixes refer to stable std::map values. Store one representative to
    // preserve the common opening when a later phrase changes its ending.
    std::map<std::vector<int>,Motif*> prefixes;
    TaikoMotifIndex motifIndex;
    taiko::AudioContextIndex audioIndex;
    std::vector<Motif*> references;
    const auto phrases=AnalyzePhrases(map,options,audio,motifs,cancelled);
    if (TaikoCancelled(cancelled)) return false;

    Hands hands;
    hands.weights=&options.weights;
    std::vector<PlannedPhrase> plan;
    plan.reserve(phrases.size());
    for (const auto& p:phrases) {
        if (TaikoCancelled(cancelled)) return false;
        const auto phraseIndex=plan.size();
        const double startMs=map.notes[p.begin].timeMs;
        const auto context=options.style==TaikoStyle::Musical && options.weights.Value(W::Texture)>0 ?
            taiko::DescribeAudioContext(audio.spectrum,startMs,p.beatMs) :
            taiko::AudioContext{};
        auto& motif=motifs.at(p.tokens);
        Choice best;
        std::vector<Choice> retained;
        auto* alternatives=options.style==TaikoStyle::Musical &&
            options.variation==TaikoVariation::Transform && motif.uses==1 ? &retained : nullptr;
        if (!motif.original.empty() && p.tokens.size()>=2) {
            const int preferred=motif.occurrences%8;
            const int symmetries=options.variation==TaikoVariation::Literal ? 1 : 8;
            for (int s=0;s<symmetries;++s) {
                const double prior=s==preferred ? 0 : 2.5*options.weights[W::Motifs];
                Consider(motif.original,s,p,map.notes,hands,options.style,prior,best);
            }
        } else {
            Motif* related=nullptr;
            auto match=options.style==TaikoStyle::Musical ?
                motifIndex.Find(p.onsets) : std::optional<TaikoMotifIndex::Match>{};
            double inheritanceWeight=2.0*options.weights[W::Motifs];
            if (match) related=references[match->reference];
            // Audio can identify a recurrence even when the mapper changed
            // colours or added more than one hit. Keep rhythm compatibility
            // and let the independent candidate compete with inheritance.
            if (!match && p.onsets.size()>=3) {
                double bestEvidence=0;
                for (const auto& candidate:audioIndex.Find(context,startMs,p.beatMs)) {
                    const auto& ref=phrases[candidate.reference];
                    auto aligned=taiko::AlignAudioRhythm(p.onsets,ref.onsets);
                    if (aligned.empty()) continue;
                    const double evidence=candidate.confidence*aligned.size()/
                        std::max(p.onsets.size(),ref.onsets.size());
                    if (evidence<=bestEvidence) continue;
                    bestEvidence=evidence;
                    related=&motifs.at(ref.tokens);
                    match=TaikoMotifIndex::Match{candidate.reference,std::move(aligned)};
                }
                if (match) inheritanceWeight*=bestEvidence*options.weights[W::Texture];
            }
            auto prefix=p.tokens;
            while (!related && prefix.size()>3) {
                prefix.pop_back();
                const auto it=prefixes.find(prefix);
                if (it!=prefixes.end()) { related=it->second; break; }
            }
            if (related) {
                related->reference=true;
                if (options.weights.Value(W::Motifs)>0.) motif.parent=related;
                if (match) motif.aligned=match->aligned;
                else for (std::size_t j=0;j<prefix.size();++j) motif.aligned.emplace_back(j,j);
            }
            for (auto g:gestures) {
                if (g==Gesture::TwoVoices && (options.style!=TaikoStyle::Musical || p.switches==0)) continue;
                auto composed=Compose(g,p);
                // Align the independent candidate to the reference modulo
                // square symmetry before comparing its matched positions.
                // A rotated copy is not a different musical shape.
                if (match) {
                    std::size_t bestMismatch=match->aligned.size()+1;
                    int alignment=0;
                    for (int s=0;s<8;++s) {
                        std::size_t mismatch=0;
                        for (const auto& [q,r]:match->aligned)
                            mismatch+=Transform(composed[q],s)!=related->original[r];
                        if (mismatch<bestMismatch) {
                            bestMismatch=mismatch;
                            alignment=s;
                        }
                    }
                    for (auto& heading:composed) heading=Transform(heading,alignment);
                }
                const int variants=related ? 2 : 1;
                for (int v=0;v<variants;++v) {
                    auto base=composed;
                    double deviation=0;
                    if (match) {
                        for (const auto& [q,r]:match->aligned) {
                            if (v==0) base[q]=related->original[r];
                            else if (base[q]!=related->original[r]) deviation+=inheritanceWeight;
                        }
                    } else if (related) {
                        for (std::size_t j=0;j<prefix.size();++j) {
                            if (v==0) base[j]=related->original[j];
                            else if (base[j]!=related->original[j]) deviation+=inheritanceWeight;
                        }
                    }
                    const double prior=deviation+GestureCost(base,g,p,map.notes,options.style,motif.fastest);
                    Choice candidate;
                    for (int s=0;s<8;++s)
                        Consider(base,s,p,map.notes,hands,options.style,prior,candidate);
                    OfferChoice(std::move(candidate),best,alternatives);
                }
            }
            if (options.style==TaikoStyle::Musical && options.weights.Value(W::Composition)>0)
                ConsiderComposition(p,map,audio,hands,motif,related,match ? &*match : nullptr,
                                    prefix.size(),inheritanceWeight,best,alternatives);
            motif.original=best.skeleton;
            if (options.style==TaikoStyle::Musical && p.onsets.size()>=4) {
                motifIndex.Remember(p.onsets,references.size());
                references.push_back(&motif);
            }
            prefix=p.tokens;
            while (prefix.size()>3) {
                prefix.pop_back();
                prefixes.emplace(prefix,&motif);
            }
        }
        ++motif.occurrences;
        hands=best.hands;
        PlannedPhrase planned;
        planned.motif=&motif;
        for (auto& candidate:retained)
            if (!EquivalentSkeleton(candidate,best))
                planned.alternatives.push_back({std::move(candidate.played),std::move(candidate.skeleton),candidate.prior-best.prior});
        planned.played=std::move(best.played);
        planned.skeleton=std::move(best.skeleton);
        plan.push_back(std::move(planned));
        if (p.onsets.size()>=3) audioIndex.Remember(context,startMs,p.beatMs,phraseIndex);
    }
    if (!ResolveMotifArticulation(map,phrases,options.style,plan,cancelled)) return false;
    if (options.variation==TaikoVariation::Transform)
        OptimizePlan(map,phrases,options.style,plan,cancelled);
    if (TaikoCancelled(cancelled)) return false;
    if (options.style==TaikoStyle::Musical) {
        // The global orientation search changes the incoming/exit context.
        // Re-audition metrical accents in that context, then reconcile
        // every occurrence before publishing the final directions.
        RefineAccents(map,phrases,plan,cancelled,true);
        if (TaikoCancelled(cancelled) || !ResolveMotifArticulation(map,phrases,options.style,plan,cancelled))
            return false;
    }
    if (TaikoCancelled(cancelled) || !EnforcePatternBans(map,phrases,options.style,plan,cancelled)) return false;
    if (TaikoCancelled(cancelled)) return false;

    const TempoProjection projection(route,0);
    for (std::size_t i=0;i<phrases.size();++i)
        for (std::size_t j=0;j<plan[i].played.size();++j) {
            const auto ms=map.notes[phrases[i].begin+j].timeMs;
            route.turns.push_back({projection.TickAtMs(ms),plan[i].played[j],ms});
        }
    return true;
}
} // namespace locus::core
