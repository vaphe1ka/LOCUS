#include "core/osu_taiko.h"
#include "core/taiko_patterns.h"
#include "core/taiko_motif_index.h"
#include "core/taiko_audio_context.h"
#include "core/taiko_composition.h"
#include "core/taiko_candidates.h"
#include "core/taiko_distribution.h"
#include "core/taiko_playability.h"
#include "core/input_strain_primitives.h"
#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>

using namespace locus::core;
#define Check(condition) do { if (!(condition)) throw std::runtime_error("taiko check failed at line " + std::to_string(__LINE__)); } while (false)
namespace {
using H = Heading;

std::vector<H> Convert(const TaikoBeatmap& map,const TaikoOptions& options={},
                       const TaikoAudio& audio={}) {
    LoadedChart chart;
    std::string error;
    Check(ConvertOsuTaiko(map,options,chart,error,audio));
    Check(map.notes.size()==chart.route.turns.size());
    std::vector<H> headings;
    for (std::size_t i=0;i<map.notes.size();++i) {
        Check(chart.route.turns[i].timeMs==map.notes[i].timeMs);
        Check(ValidHeading(chart.route.turns[i].direction));
        headings.push_back(chart.route.turns[i].direction);
    }
    return headings;
}

void Playability() {
    using taiko::ReadingTransition;
    using taiko::ChordContext;
    using taiko::ReadingState;
    Check(taiko::kPlayabilityWeight>1.0);
    Check(ReadingTransition(1,2,.1)<ReadingTransition(1,1,.1));
    Check(ReadingTransition(3,3,.1)>ReadingTransition(1,1,.1));
    Check(ReadingTransition(1,4,.1)>ReadingTransition(1,2,.1));
    Check(ReadingTransition(1,1,.1)>ReadingTransition(1,4,.1));
    Check(ReadingTransition(1,1,.05)>ReadingTransition(1,1,.25));
    Check(ReadingTransition(1,4,.05)>ReadingTransition(1,4,.25));
    Check(ChordContext(.05,.25)>ChordContext(.25,.25));
    Check(ChordContext(.25,.05)>ChordContext(.25,.25));
    Check(ChordContext(.149,.25)>ChordContext(.151,.25));
    Check(ChordContext(.149,.25)-ChordContext(.151,.25)<.1);
    Check(taiko::AccentReward(true,0,0,false)>0);
    Check(taiko::AccentReward(false,.8,.2,false)>0);
    Check(taiko::AccentReward(false,.8,.2,true)==0);
    ReadingState square;
    square.Add(H::Right,125);
    square.Add(H::Down,125);
    square.Add(H::Left,125);
    const double corner=square.Add(H::Up,125);
    Check(corner<ReadingTransition(1,1,.125));
    const double overlap=square.Add(H::Right,125);
    Check(overlap>ReadingTransition(1,2,.125));
    ReadingState straight;
    straight.Add(H::Right,125);
    Check(straight.Add(H::Right,125)>0);
    ReadingState reversal;
    reversal.Add(H::Right,125);
    Check(reversal.Add(H::Left,125)>corner);
    ReadingState trill;
    trill.Add(H::Right,125);
    const auto initial=trill.Add(H::Left,125);
    trill.Add(H::Right,125);
    const auto repeated=trill.Add(H::Left,125);
    Check(repeated>0);
    // The repeated transition discount is bounded, even when geometry adds
    // clutter. A final invisible turn is still scored.
    Check(initial>0 && straight.Add(H::Right,0)>0);

    TaikoBeatmap map;
    map.timing={{0,400,50,4}};
    for (int i=0;i<96;++i) map.notes.push_back({50*i,i%2!=0,true});
    const auto dense=Convert(map);
    auto chords=[](const auto& headings) {
        return std::count_if(headings.begin(),headings.end(),IsDiagonal);
    };
    map.timing={{0,1600,200,4}};
    for (auto& hit:map.notes) hit.timeMs*=4;
    const auto spaced=Convert(map);
    Check(chords(spaced)>chords(dense));
    Check(spaced==Convert(map));

    // Unmarked but sustained 8 NPS source: meter supplies optional accents.
    Check(taiko::DenseBeatAccent(.125,0.,4)>taiko::DenseBeatAccent(.125,1.,4));
    Check(taiko::DenseBeatAccent(.125,.5,4)==0.);
    Check(taiko::DenseBeatAccent(.25,0.,4)>0.);
    Check(taiko::DenseBeatAccent(.125,0.,4)>taiko::DenseBeatAccent(.25,0.,4));
    for (double gap:{1./4.5,1./8.}) {
        const auto low=taiko::DenseBeatAccent(gap-1e-6,0.,4);
        const auto high=taiko::DenseBeatAccent(gap+1e-6,0.,4);
        Check(low>high && low-high<.001);
    }
    Check(taiko::InferredAccentPenalty(5.,0.)==0.);
    Check(taiko::InferredAccentPenalty(5.,2.)>taiko::InferredAccentPenalty(5.,1.));
    Check(taiko::InferredAccentPenalty(5.,2.)<5.);
    Check(taiko::SharedAccentEvidence(5.,1,1.,1.)==0.);
    Check(taiko::SharedAccentEvidence(5.,8,1.,1.)>
          taiko::SharedAccentEvidence(5.,2,1.,1.));
    Check(taiko::SharedAccentEvidence(5.,8,.5,1.)<
          taiko::SharedAccentEvidence(5.,8,1.,1.));
    Check(taiko::SharedAccentEvidence(5.,8,1.,0.)==0.);
    Check(taiko::SharedAccentEvidence(0.,8,1.,1.)==0.);
    TaikoBeatmap sustained;
    sustained.timing={{0,500,125,4}};
    for (int i=0;i<128;++i) sustained.notes.push_back({125*i,i%4>=2,false});
    const auto layout=Convert(sustained);
    Check(layout==Convert(sustained));
    const auto inferredChords=chords(layout);
    if (!(inferredChords>0 && inferredChords<=layout.size()/4))
        throw std::runtime_error("sustained Taiko accent count: "+
            std::to_string(inferredChords)+" / "+std::to_string(layout.size())+
            " (expected 1.."+std::to_string(layout.size()/4)+")");
    Check(inferredChords>0 && inferredChords<=layout.size()/4);
    for (std::size_t i=0;i<layout.size();++i)
        if (IsDiagonal(layout[i])) Check(i%4==0);
    // Repeated 8-hit musical cells keep their complete chord placement,
    // including the first occurrence, rather than independently decorating.
    for (std::size_t i=8;i<layout.size();++i)
        Check(IsDiagonal(layout[i])==IsDiagonal(layout[i%8]));
    TaikoOptions disabled;
    disabled.style=TaikoStyle::Flow;
    Check(chords(Convert(sustained,disabled))==0);
    disabled={};
    disabled.weights.Set(TaikoWeight::Diagonals,0.);
    Check(chords(Convert(sustained,disabled))==0);
    disabled={};
    disabled.weights.Set(TaikoWeight::RateDiagonals,0.);
    Check(chords(Convert(sustained,disabled))==0);
    disabled={};
    disabled.weights.Set(TaikoWeight::Downbeats,0.);
    Check(chords(Convert(sustained,disabled))==0);
}

void PatternDistribution() {
    using namespace taiko;
    PatternHistory h;
    h.Push(H::Left);
    Check(h.Events(H::Left)&EventBit(PatternEvent::Jack));
    Check(h.Events(H::Right)&EventBit(PatternEvent::Reversal));
    Check(h.Events(H::UpRight)&EventBit(PatternEvent::Diagonal));
    h.Push(H::Right); h.Push(H::Left);
    Check(h.Events(H::Right)&EventBit(PatternEvent::Trill));
    Check(h.Events(H::Up)&EventBit(PatternEvent::Anchor));
    h={}; h.Push(H::Up); h.Push(H::Right); h.Push(H::Down);
    Check(h.Events(H::Left)&EventBit(PatternEvent::Stream));
    TaikoOptions options;
    auto& w=options.weights;
    Check(!w.HasDistribution() && !w.ForbiddenEvents());
    w.Set(TaikoWeight::RateJacks,.5);
    Check(w.EventCost(static_cast<int>(PatternEvent::Jack))>0.);
    w.Set(TaikoWeight::RateJacks,2.);
    Check(w.EventCost(static_cast<int>(PatternEvent::Jack))<0.);
    w.Set(TaikoWeight::RateJacks,0.);
    Check(w.ForbiddenEvents()&EventBit(PatternEvent::Jack));
    PatternHistory banned;
    banned.Add(H::Up,w); banned.Add(H::Up,w);
    Check(banned.violations==1 && w.EventCost(static_cast<int>(PatternEvent::Jack))==0.);
    w.Set(TaikoWeight::RateJacks,1.);
    Check(!w.HasDistribution() && !w.ForbiddenEvents());
    TaikoBeatmap map;
    map.timing={{0,800,100,4}};
    for (int i=0;i<32;++i) map.notes.push_back({i*400,i%3==1,false});
    const auto normal=Convert(map);
    Check(std::none_of(normal.begin(),normal.end(),IsDiagonal));
    w.Set(TaikoWeight::RateDiagonals,10.);
    const auto frequent=Convert(map,options);
    Check(std::any_of(frequent.begin(),frequent.end(),IsDiagonal));
    for (auto& hit:map.notes) hit.strong=true;
    for (auto key:{TaikoWeight::RateDiagonals,TaikoWeight::RateJacks,
                  TaikoWeight::RateReversals,TaikoWeight::RateTrills,
                  TaikoWeight::RateAnchors}) w.Set(key,0.);
    for (const auto style:{TaikoStyle::Musical,TaikoStyle::Flow}) {
        options.style=style;
        const auto route=Convert(map,options);
        Check(route==Convert(map,options));
        PatternHistory observed;
        for (auto heading:route) {
            Check(!(observed.Events(heading)&w.ForbiddenEvents()));
            observed.Push(heading);
        }
    }
    w.Set(TaikoWeight::RateStreams,0.);
    LoadedChart impossible;
    std::string error;
    // With no chords, jacks, reversals, alternating patterns or four
    // distinct headings, the four-note vocabulary is exhausted.
    Check(!ConvertOsuTaiko(map,options,impossible,error));
    Check(!error.empty() && impossible.route.turns.empty());
}

void ConversionWeights() {
    TaikoBeatmap map;
    map.timing={{0,800,100,4}};
    for (int i=0;i<32;++i) map.notes.push_back({i*400,i%3==1,true});
    Check(kDefaultTaikoWeights.Value(TaikoWeight::Comfort)==1.2);
    Check(kDefaultTaikoWeights.Value(TaikoWeight::Jacks)==2.0);
    Check(kDefaultTaikoWeights.Value(TaikoWeight::DiagonalJacks)==2.8);
    const auto original=Convert(map);
    Check(std::any_of(original.begin(),original.end(),IsDiagonal));
    TaikoOptions settings;
    for (int i=0;i<TaikoWeights::count;++i) {
        const auto key=static_cast<TaikoWeight>(i);
        settings.weights.Set(key,1000.);
        Check(settings.weights.Value(key)==10.);
        settings.weights.Set(key,-1.);
        Check(settings.weights.Value(key)==0.);
        settings.weights.Set(key,TaikoWeights::Default(key));
    }
    Check(settings.weights==kDefaultTaikoWeights && !settings.weights.HasDistribution());
    settings.weights.Set(TaikoWeight::Diagonals,-1);
    const auto singles=Convert(map,settings);
    Check(std::none_of(singles.begin(),singles.end(),IsDiagonal));
    Check(settings.weights.Value(TaikoWeight::Diagonals)==0);
    settings.weights.Set(TaikoWeight::Diagonals,1.);
    Check(Convert(map,settings)==original);
    for (auto& hit:map.notes) hit.strong=false;
    settings.weights.Set(TaikoWeight::Stream,2.50);
    settings.weights.Set(TaikoWeight::Pendulum,0);
    const auto streams=Convert(map,settings);
    Check(settings.weights.Value(TaikoWeight::Stream)==2.50);
    settings.weights.Set(TaikoWeight::Stream,0);
    settings.weights.Set(TaikoWeight::Pendulum,2.);
    const auto pendulums=Convert(map,settings);
    Check(streams!=pendulums && pendulums==Convert(map,settings));
}

void AccentRecovery() {
    // There is no global balance penalty for a correctly distributed odd
    // number of presses, including the extra key of a single accent.
    for (int remainder=0;remainder<4;++remainder) {
        std::array<int,4> counts{{4,4,4,4}};
        for (int k=0;k<remainder;++k) ++counts[k];
        Check(taiko::ExcessKeyImbalance(counts)==0);
    }
    Check(taiko::ExcessKeyImbalance({5,3,4,4})>0);
    const auto downbeat=taiko::MetricalAccent(0,3,.25);
    Check(downbeat>taiko::MetricalAccent(1,3,.25));
    Check(downbeat==taiko::MetricalAccent(-3,3,.25));
    Check(taiko::MetricalAccent(.5,3,.25)==0);
    Check(downbeat>taiko::MetricalAccent(0,3,4));

    taiko::CoordinationHistory rested;
    Check(rested.Add(0,3,0)==0);
    auto busy=rested;
    auto intervening=rested;
    const double quick=busy.Add(3,12,.2);
    // A stream of ordinary alternating singles also allows recovery, even
    // when those notes belong to the next source measure.
    Check(intervening.Add(3,4,.1)==0);
    const double split=intervening.Add(4,3,.1);
    Check(std::abs(quick-split)<1e-12);
    Check(quick>rested.Add(3,12,1.5));
    auto shared=busy;
    Check(shared.Add(12,4,.1)>busy.Add(12,1,.1));

    TaikoBeatmap map;
    map.timing={{0,1000,250,4}};
    for (int bar=0;bar<8;++bar) {
        for (int j=0;j<8;++j)
            map.notes.push_back({(bar*32+j)*250,j%4>=2,true});
        map.notes.push_back({(bar*32+16)*250,false,true});
        map.notes.push_back({(bar*32+24)*250,true,true});
    }
    const auto layout=Convert(map);
    Check(layout==Convert(map));
    int clustered=0,isolated=0,adjacentChords=0;
    for (std::size_t i=0;i<layout.size();++i) {
        if (!IsDiagonal(layout[i])) continue;
        if (i%10>=8) ++isolated;
        else {
            ++clustered;
            if (i%10 && IsDiagonal(layout[i-1])) ++adjacentChords;
        }
    }
    // Same source accents, different preparation/recovery. Both single
    // taps and chords should survive inside the run, with room to release.
    Check(isolated==16 && clustered>0 && clustered<48 && adjacentChords<16);
}

void CandidateRetention() {
    struct Candidate { int family,orientation; double cost; };
    std::vector<Candidate> candidates;
    const auto offer=[&](Candidate c) {
        taiko::RetainCandidate(candidates,c,3,[](const auto& a,const auto& b) {
            return a.family==b.family;
        });
    };
    offer({1,0,5}); offer({2,0,4}); offer({3,0,6});
    offer({1,1,3}); offer({4,0,4}); offer({2,2,4});
    Check(candidates.size()==3);
    Check(candidates[0].family==1 && candidates[0].orientation==1);
    Check(candidates[1].family==2 && candidates[1].orientation==0);
    Check(candidates[2].family==4);
    offer({5,0,8});
    Check(candidates[2].family==4);
    offer({5,0,2});
    Check(candidates[0].family==5 && candidates[2].family==2);
}

// Match every heading under one square symmetry, including chord side.
// Comparing only the cardinal skeleton would miss the original regression.
bool EquivalentGesture(const std::vector<H>& reference,const std::vector<H>& candidate) {
    if (reference.size()!=candidate.size()) return false;
    for (int mirror=0;mirror<2;++mirror)
        for (int rotation=0;rotation<4;++rotation) {
            bool equal=true;
            for (std::size_t j=0;j<reference.size();++j) {
                auto h=reference[j];
                if (mirror) h=MirrorHeadingVertical(h);
                equal &= RotateHeading(h,2*rotation)==candidate[j];
            }
            if (equal) return true;
        }
    return false;
}

void SharedArticulation() {
    TaikoBeatmap map;
    map.timing={{0,1000,250,4}};
    constexpr int offsets[]={0,250,750,1000,1500};
    for (int repeat=0;repeat<12;++repeat)
        for (int j=0;j<5;++j)
            map.notes.push_back({repeat*4000+offsets[j],j==2 || j==4,
                j==4 || (j==2 && repeat%3==0)});
    // The source strong flag changes on the second accent, but the
    // rhythmic/voice identity and the final accent are shared.
    for (auto style:{TaikoStyle::Musical,TaikoStyle::Flow}) {
        for (auto variation:{TaikoVariation::Transform,TaikoVariation::Literal}) {
            TaikoOptions options{TaikoGrid::Automatic,style,variation};
            const auto layout=Convert(map,options);
            const std::vector<H> first(layout.begin(),layout.begin()+5);
            Check(std::any_of(first.begin(),first.end(),IsDiagonal));
            for (std::size_t i=5;i<layout.size();i+=5) {
                const std::vector<H> current(layout.begin()+i,layout.begin()+i+5);
                Check(EquivalentGesture(first,current));
                if (variation==TaikoVariation::Literal) Check(first==current);
            }
            Check(layout==Convert(map,options));
            options.weights.Set(TaikoWeight::RateDiagonals,0.);
            const auto single=Convert(map,options);
            Check(std::none_of(single.begin(),single.end(),IsDiagonal));
        }
    }
}

void CompositionCandidates() {
    using taiko::PhraseBoundaryEvidence;
    Check(PhraseBoundaryEvidence(100,100,100,false)==0);
    Check(PhraseBoundaryEvidence(80,240,80,false)==PhraseBoundaryEvidence(160,480,160,false));
    Check(PhraseBoundaryEvidence(80,240,80,false)>0);
    Check(PhraseBoundaryEvidence(240,80,240,true)<PhraseBoundaryEvidence(240,80,240,false));
    using taiko::CompositionCuts;
    auto flat=[](std::size_t){return 0.;};
    Check(CompositionCuts(5,flat)==(std::array<std::size_t,2>{0,0}));
    Check(CompositionCuts(6,flat)==(std::array<std::size_t,2>{3,0}));
    Check(CompositionCuts(12,flat)==(std::array<std::size_t,2>{6,0}));
    Check(CompositionCuts(12,[](std::size_t i){return i==4 ? 2. : 0.;})==
          (std::array<std::size_t,2>{4,6}));
    TaikoBeatmap map;
    map.timing={{0,800,100,4}};
    // Repeated multi-voice opening, slower doublets and a stream in each bar.
    for (int bar=0;bar<8;++bar) {
        const int offsets[]={0,100,200,300,500,700,1000,1100,1200,1300,1400,1500};
        for (int j=0;j<12;++j)
            map.notes.push_back({bar*3200+offsets[j],j<4 && j%2!=0,j==7});
    }
    const auto converted=Convert(map);
    Check(converted==Convert(map));
    for (std::size_t i=0;i<converted.size();++i)
        if (!map.notes[i].strong && IsDiagonal(converted[i])) {
            const double beat=(map.notes[i].timeMs-map.timing[0].startMs)/map.timing[0].beatMs;
            Check(taiko::DenseBeatAccent(.125,beat,map.timing[0].meter)>0.);
        }
}

void LocalPulse() {
    TaikoBeatmap map;
    map.timing={{0,480,30,4}};
    // One fast subdivision does not define the repeated eighth-note pulse.
    map.notes={{0},{30},{240},{480},{720},{960},{1200},
               {1920},{1950},{1980},{2010},{2040}};
    Check(TaikoLocalPulse(map,0,7,map.timing[0])==240);
    Check(TaikoLocalPulse(map,7,map.notes.size(),map.timing[0])==30);
    map.notes={{0},{160},{320},{480}};
    Check(TaikoLocalPulse(map,0,map.notes.size(),map.timing[0])==240);
    map.notes={{0},{60}};
    Check(TaikoLocalPulse(map,0,map.notes.size(),map.timing[0])==60);
}

void AudioRhythmAlignment() {
    using taiko::AlignAudioRhythm;
    // Different voices and an extra hit, same source beat positions.
    const auto match=AlignAudioRhythm({0,48,97,144,193},{0,50,74,98,145,195});
    Check(match.size()==5);
    Check(match[2]==std::make_pair(std::size_t(2),std::size_t(3)));
    Check(AlignAudioRhythm({0,48,96},{0,20,40,60,80,100}).empty());
    Check(AlignAudioRhythm({0,48},{0,48}).empty());
}

void MotifVariations() {
    TaikoMotifIndex index;
    const TaikoMotifIndex::Key original{0,48,97,144,193};
    index.Remember(original,7);
    auto match=index.Find({0,48,72,97,144,193});
    Check(match && match->reference==7 && match->aligned.size()==5);
    Check(match->aligned[2]==std::make_pair(std::size_t(3),std::size_t(2)));
    match=index.Find({0,48,144,193});
    Check(match && match->aligned.size()==4);
    Check(match->aligned[2]==std::make_pair(std::size_t(2),std::size_t(3)));
    match=index.Find({0,48,98,144,193});
    Check(match && match->aligned.size()==4);
    Check(match->aligned[2]==std::make_pair(std::size_t(3),std::size_t(3)));
    Check(!index.Find({0,50,98,144,193}));
    Check(!index.Find({1,48,97,144,193})); // stable opening
    Check(!index.Find({0,48,97})); // insufficient evidence
    index.Remember({0,48,72,97,144,193},8);
    Check(index.Find({0,48,72,97,144,193})->reference==8);

    TaikoBeatmap map;
    map.timing={{0,500,125,4}};
    for (int bar=0;bar<8;++bar) {
        const int base=bar*2000;
        map.notes.push_back({base,false,false});
        map.notes.push_back({base+250,false,false});
        map.notes.push_back({base+500,true,false});
        if (bar%2) map.notes.push_back({base+625,false,false});
        map.notes.push_back({base+750,false,false});
        map.notes.push_back({base+1000,true,true});
    }
    const auto converted=Convert(map);
    Check(converted==Convert(map));
    const std::vector<H> first{converted[0],converted[1],converted[2],converted[3]};
    for (std::size_t start=0,bar=0;bar<8;++bar) {
        const auto extra=bar%2;
        const std::vector<H> aligned{converted[start],converted[start+1],
            converted[start+2],converted[start+3+extra]};
        Check(EquivalentGesture(first,aligned));
        start+=5+extra;
    }
    for (std::size_t i=0;i<converted.size();++i)
        if (!map.notes[i].strong && IsDiagonal(converted[i])) {
            const double beat=(map.notes[i].timeMs-map.timing[0].startMs)/map.timing[0].beatMs;
            Check(taiko::DenseBeatAccent(.125,beat,map.timing[0].meter)>0.);
        }
}

void ThemeRecognition() {
    const auto none=kNoTaikoThemeLink;
    // A B C, bridge, A B C. The gap before A may differ; internal gaps may not.
    const std::vector<TaikoPhraseSignature> theme{
        {0,0},{1,12},{2,24},{3,48},{0,96},{1,12},{2,24}};
    Check(FindTaikoThemeLinks(theme)==std::vector<std::size_t>({none,1,2,none,none,1,2}));
    auto changed=theme;
    changed.back().entryGap=36;
    Check(FindTaikoThemeLinks(changed)==std::vector<std::size_t>({none,1,none,none,none,1,none}));
    Check(FindTaikoThemeLinks({{0,0},{0,12},{0,12},{0,12}})==
        std::vector<std::size_t>({none,none,none,none}));
    Check(FindTaikoThemeLinks({{0,0},{1,12},{0,12}})==
        std::vector<std::size_t>({none,none,none}));
    Check(FindTaikoThemeLinks({}).empty());

    TaikoBeatmap map;
    map.timing={{0,500,125,4}};
    for (int repeat=0;repeat<8;++repeat) {
        const int base=repeat*8000;
        for (int j=0;j<5;++j) map.notes.push_back({base+125*j,j>=3,j==4});
        for (int j=0;j<7;++j) map.notes.push_back({base+2000+125*j,j%2!=0,false});
        for (int j=0;j<4;++j) map.notes.push_back({base+4000+250*j,false,j==0});
    }
    const auto converted=Convert(map);
    Check(converted==Convert(map));
    constexpr std::size_t themeSize=16;
    const std::vector<H> first(converted.begin(),converted.begin()+themeSize);
    for (std::size_t start=themeSize;start<converted.size();start+=themeSize) {
        const std::vector<H> current(converted.begin()+start,converted.begin()+start+themeSize);
        Check(EquivalentGesture(first,current));
    }
    for (std::size_t i=0;i<converted.size();++i)
        if (!map.notes[i].strong && IsDiagonal(converted[i])) {
            const double beat=(map.notes[i].timeMs-map.timing[0].startMs)/map.timing[0].beatMs;
            Check(taiko::DenseBeatAccent(.125,beat,map.timing[0].meter)>0.);
        }
}

void OrientationSearch() {
    // Dense groups start/end on different beat-group boundaries. There is
    // room to rotate each phrase without adding notes or changing its pulse.
    TaikoBeatmap map;
    map.timing={{0,400,50,4}};
    for (int bar=0;bar<24;++bar) {
        for (int j=0;j<13;++j) map.notes.push_back({bar*1600+50*j,false,false});
        for (int j=0;j<9;++j) map.notes.push_back({bar*1600+800+50*j,false,false});
    }
    const TaikoOptions options{TaikoGrid::Automatic,TaikoStyle::Flow,TaikoVariation::Transform};
    const auto headings=Convert(map,options);
    Check(headings==Convert(map,options));
    std::array<int,4> counts{};
    for (std::size_t i=0;i<headings.size();++i) {
        const auto mask=HeadingArrowMask(headings[i]);
        for (int k=0;k<4;++k) counts[k]+=(mask>>k)&1;
        if (i && map.notes[i].timeMs-map.notes[i-1].timeMs==50)
            Check(!(mask&HeadingArrowMask(headings[i-1])));
    }
    Check(*std::max_element(counts.begin(),counts.end())-*std::min_element(counts.begin(),counts.end())<=8);

    // A single phrase needs no search and retains its established output.
    TaikoBeatmap single;
    single.timing=map.timing;
    single.notes={{0,false,false},{50,false,false},{100,false,false}};
    Check(Convert(single,options)==Convert(single,{TaikoGrid::Automatic,TaikoStyle::Flow,TaikoVariation::Literal}));
}

void MusicalPatterns() {
    TaikoBeatmap map;
    map.timing={{0,500,125,4}};
    for (int bar=0;bar<32;++bar) {
        // Isolated doublets separated by rests, with a rim ending.
        const int offsets[]={0,125,500,625,750};
        for (int j=0;j<5;++j) map.notes.push_back({bar*2000+offsets[j],j>=2,false});
    }
    const auto musical=Convert(map);
    Check(musical==Convert(map));
    // Both drum colours recur in this phrase. Each should be recognisable
    // from its pair of headings even after the whole phrase rotates.
    for (std::size_t start=0;start<musical.size();start+=5) {
        unsigned don=0,kat=0;
        for (std::size_t i=start;i<start+5;++i) {
            auto& group=map.notes[i].rim ? kat : don;
            group|=HeadingArrowMask(musical[i]);
        }
        Check((don&kat)==0 && don!=0 && kat!=0);
    }
    const auto literal=Convert(map,{TaikoGrid::Automatic,TaikoStyle::Musical,TaikoVariation::Literal});
    for (std::size_t i=5;i<literal.size();++i) Check(literal[i]==literal[i%5]);
    Check(musical!=literal);
    bool quarter=false, reflected=false;
    for (std::size_t start=5;start<musical.size();start+=5) {
        bool equivalent=false;
        for (int mirror=0;mirror<2;++mirror) for (int turn=0;turn<4;++turn) {
            bool match=true;
            for (std::size_t j=0;j<5;++j) {
                auto h=musical[j];
                if (mirror) h=MirrorHeadingVertical(h);
                match &= RotateHeading(h,2*turn)==musical[start+j];
            }
            if (match) {
                equivalent=true;
                quarter|=!mirror && turn==1;
                reflected|=mirror!=0;
            }
        }
        Check(equivalent);
    }
    Check(quarter || reflected);
    std::array<int,4> count{};
    for (auto h:musical) for (int k=0;k<4;++k) count[k]+=(HeadingArrowMask(h)>>k)&1;
    Check(*std::max_element(count.begin(),count.end())-*std::min_element(count.begin(),count.end())<=6);
    // Jacks are candidates, not a mandatory result.

    TaikoBeatmap stream;
    stream.timing={{0,400,50,4}};
    for (int i=0;i<96;++i) stream.notes.push_back({50*i,false,false});
    const auto fast=Convert(stream,{TaikoGrid::Automatic,TaikoStyle::Flow});
    for (std::size_t i=1;i<fast.size();++i)
        Check(!(HeadingArrowMask(fast[i])&HeadingArrowMask(fast[i-1])));
    for (auto& hit:map.notes) { hit.rim=false; hit.strong=false; }
    Check(Convert(map)!=musical);
    const auto dry=Convert(map);
    TaikoAudio audio;
    audio.attacks.resize(125);
    audio.attacks[50]={250,0};
    const auto wet=Convert(map,{},audio);
    Check(!IsDiagonal(dry[2]));
    Check(wet==Convert(map,{},audio));
    TaikoBeatmap spaced;
    spaced.timing={{0,800,200,4}};
    spaced.notes={{0,false,false},{250,false,false},{500,false,false},{750,false,false}};
    Check(!IsDiagonal(Convert(spaced)[2]));
    Check(IsDiagonal(Convert(spaced,{},audio)[2]));
    Check(Convert(map,{TaikoGrid::Automatic,TaikoStyle::Flow},audio)==
          Convert(map,{TaikoGrid::Automatic,TaikoStyle::Flow}));
    // Grid changes the grouping pulse. A uniform stream can legitimately
    // select the same four-key cycle in both modes. Compare a syncopated
    // 5-slot figure that crosses the automatic and half-grid boundaries.
    TaikoBeatmap syncopated;
    syncopated.timing=stream.timing;
    for (int i=0;i<32;++i)
        if (i%5!=2) syncopated.notes.push_back({50*i,false,false});
    const auto autoGrid=Convert(syncopated,{TaikoGrid::Automatic,TaikoStyle::Flow});
    const auto halfGrid=Convert(syncopated,{TaikoGrid::HalfSpeed,TaikoStyle::Flow});
    Check(autoGrid!=halfGrid);

    TaikoBeatmap mono;
    mono.timing={{0,500,125,4}};
    TaikoAudio voices;
    voices.attacks.resize(100);
    for (int i=0;i<8;++i) {
        mono.notes.push_back({125*i,false,false});
        voices.attacks[125*i/10]={180,static_cast<std::int8_t>(i%2 ? 90 : -90)};
    }
    const auto twoVoices=Convert(mono,{},voices);
    Check(twoVoices!=Convert(mono));
    Check(twoVoices==Convert(mono,{},voices));


}
} // namespace

int main() {
    MusicalPatterns();
    OrientationSearch();
    ThemeRecognition();
    MotifVariations();
    SharedArticulation();
    AudioRhythmAlignment();
    LocalPulse();
    CompositionCandidates();
    CandidateRetention();
    Playability();
    ConversionWeights();
    PatternDistribution();
    AccentRecovery();
    const std::string header="osu file format v14\n[General]\nMode:1\n[Metadata]\nVersion:鬼\n";
    const std::string map=header+
        "[TimingPoints]\n100,600,4,2,0,100,1,0\n"
        "400,-50,4,2,0,100,0,0\n1900,400,4,2,0,100,1,0\n"
        "[HitObjects]\n0,0,100,1,0\n0,0,200,1,0\n0,0,250,1,0\n"
        "0,0,400,1,0\n0,0,700,2,0,L|1:1,1,100\n"
        "0,0,1000,8,0,1200\n0,0,1900,1,0\n0,0,2000,1,0\n"
        "0,0,2100,1,0\n0,0,2300,1,0\n";
    TaikoBeatmap source;
    std::string error;
    Check(ParseOsuTaiko(map,source,error));
    Check(source.title=="鬼" && source.notes.size()==10 && source.timing.size()==2);
    std::atomic<bool> stop{true};
    for (auto style:{TaikoStyle::Musical,TaikoStyle::Flow,TaikoStyle::Classic}) {
        TaikoOptions options; options.style=style;
        LoadedChart untouched; untouched.title="unchanged";
        Check(!ConvertOsuTaiko(source,options,untouched,error,{},&stop));
        Check(untouched.title=="unchanged" && untouched.route.turns.empty());
    }
    // 100 and 200 are triplet positions; 250 and 400 establish 150 ms
    // only when both endpoints are binary. Here 250 and 400 are binary.
    Check(source.timing[0].eighthMs==150 && source.timing[1].eighthMs==100);
    LoadedChart fast,slow;
    Check(ConvertOsuTaiko(source,{TaikoGrid::Automatic,TaikoStyle::Classic},fast,error));
    Check(ConvertOsuTaiko(source,{TaikoGrid::HalfSpeed,TaikoStyle::Classic},slow,error));
    const Heading expected[]={Heading::UpRight,Heading::UpRight,Heading::Left,
        Heading::DownRight,Heading::DownLeft,Heading::UpLeft,Heading::UpRight,
        Heading::Left,Heading::DownRight,Heading::DownLeft};
    for (std::size_t i=0;i<source.notes.size();++i) {
        Check(fast.route.turns[i].timeMs==source.notes[i].timeMs);
        Check(slow.route.turns[i].timeMs==source.notes[i].timeMs);
        Check(fast.route.turns[i].direction==expected[i]);
    }
    Check(slow.route.turns[2].direction==Heading::UpRight);
    Check(slow.route.turns[8].direction==Heading::Left);
    TaikoBeatmap coloured;
    Check(ParseOsuTaiko(header+"[TimingPoints]\n0,500,3,0,0,100,1,0\n"
          "[HitObjects]\n0,0,900,1,12\n0,0,100,1,0\n0,0,350,1,2\n0,0,450,8,4\n",coloured,error));
    Check(coloured.timing.front().meter==3 && !coloured.notes[0].rim && coloured.notes[1].rim);
    Check(!coloured.notes[2].strong && coloured.notes[3].rim && coloured.notes[3].strong);
    TaikoBeatmap sparse;
    Check(ParseOsuTaiko(header+"[TimingPoints]\n100,600,4,0,0,100,1,0\n"
        "[HitObjects]\n0,0,200,1,0\n0,0,300,1,0\n",sparse,error));
    Check(sparse.timing[0].eighthMs==300);
    Check(!ParseOsuTaiko(map+"0,0,2300,1,0\n",source,error));
    Check(source.notes.size()==10);
    auto wrong=map; wrong.replace(wrong.find("Mode:1"),6,"Mode:0");
    Check(!ParseOsuTaiko(wrong,source,error));
    std::cout<<"Taiko conversion checks passed\n";
}
