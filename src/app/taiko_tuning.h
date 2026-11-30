#pragma once
#include "core/osu_taiko.h"

namespace locus::app {
struct TaikoWeightControl {
    core::TaikoWeight key;
    const char* group;
    const char* label;
    bool musicalOnly=false;
};
inline constexpr TaikoWeightControl kTaikoControls[]={
    {core::TaikoWeight::Stream,"Gesture preferences","Streams"},
    {core::TaikoWeight::Pendulum,"Gesture preferences","Pendulums"},
    {core::TaikoWeight::Echo,"Gesture preferences","Echoes and doublets"},
    {core::TaikoWeight::Anchor,"Gesture preferences","Returning to an anchor"},
    {core::TaikoWeight::Contour,"Gesture preferences","Rhythmic contours"},
    {core::TaikoWeight::Drift,"Gesture preferences","Gradual turns"},
    {core::TaikoWeight::TwoVoices,"Gesture preferences","Two drum voices",true},
    {core::TaikoWeight::Diagonals,"Accent sources","Diagonal accents"},
    {core::TaikoWeight::StrongHits,"Accent sources","Taiko strong hits"},
    {core::TaikoWeight::AudioAttacks,"Accent sources","Audio attacks",true},
    {core::TaikoWeight::Downbeats,"Accent sources","Metrical accents",true},
    {core::TaikoWeight::Texture,"Accent sources","Audio texture",true},
    {core::TaikoWeight::Comfort,"Hand comfort","Overall comfort"},
    {core::TaikoWeight::Retrigger,"Hand comfort","Fast finger reuse"},
    {core::TaikoWeight::Coordination,"Hand comfort","Chord coordination"},
    {core::TaikoWeight::Recovery,"Hand comfort","Recovery after chords",true},
    {core::TaikoWeight::HandAlternation,"Hand comfort","Hand alternation"},
    {core::TaikoWeight::Balance,"Hand comfort","Four-key balance"},
    {core::TaikoWeight::Jacks,"Route readability","Repeated directions"},
    {core::TaikoWeight::Reversals,"Route readability","Immediate reversals"},
    {core::TaikoWeight::Overlap,"Route readability","Crossings and overlaps"},
    {core::TaikoWeight::Motifs,"Phrase structure","Motif resemblance"},
    {core::TaikoWeight::Composition,"Phrase structure","Mid-phrase gesture changes",true},
    {core::TaikoWeight::Guide,"Phrase structure","Easier difficulty guide"}
};
constexpr bool TaikoControlsComplete() {
    if (sizeof(kTaikoControls)/sizeof(*kTaikoControls)!=core::TaikoWeights::count) return false;
    for (int i=0;i<core::TaikoWeights::count;++i)
        if (static_cast<int>(kTaikoControls[i].key)!=i) return false;
    return true;
}
static_assert(TaikoControlsComplete());
inline bool HasTaikoControl(core::TaikoStyle style,int index) {
    return index>=0 && index<core::TaikoWeights::count && style!=core::TaikoStyle::Classic &&
        (style==core::TaikoStyle::Musical || !kTaikoControls[index].musicalOnly);
}

enum class TaikoEditKind { Style, Grid, Repeat, Expand, Reset, Weight, Previous, Next };
struct TaikoEdit {
    TaikoEditKind kind;
    int index=0,percent=100;
};

struct TaikoTuningView {
    bool expanded=false;
    int selected=0; // Compact fallback edits one weight at a time.
    void Apply(core::TaikoOptions& options,TaikoEdit edit) {
        if (edit.kind==TaikoEditKind::Reset) { options={}; selected=0; return; }
        if (edit.kind==TaikoEditKind::Style) {
            switch (options.style) {
                case core::TaikoStyle::Musical: options.style=core::TaikoStyle::Flow; break;
                case core::TaikoStyle::Flow: options.style=core::TaikoStyle::Classic; break;
                case core::TaikoStyle::Classic: options.style=core::TaikoStyle::Musical; break;
            }
            selected=0;
            return;
        }
        if (edit.kind==TaikoEditKind::Grid) {
            options.grid=options.grid==core::TaikoGrid::Automatic ? core::TaikoGrid::HalfSpeed : core::TaikoGrid::Automatic;
            return;
        }
        if (options.style==core::TaikoStyle::Classic) return;
        if (edit.kind==TaikoEditKind::Repeat) {
            options.variation=options.variation==core::TaikoVariation::Transform ?
                core::TaikoVariation::Literal : core::TaikoVariation::Transform;
            return;
        }
        if (edit.kind==TaikoEditKind::Expand) { expanded=!expanded; return; }
        if (!expanded) return;
        if (edit.kind==TaikoEditKind::Weight) {
            if (HasTaikoControl(options.style,edit.index))
                options.weights.Set(kTaikoControls[edit.index].key,edit.percent);
            return;
        }
        const int count=core::TaikoWeights::count;
        do {
            selected=(selected+(edit.kind==TaikoEditKind::Previous ? count-1 : 1))%count;
        } while (!HasTaikoControl(options.style,selected));
    }
};
}
