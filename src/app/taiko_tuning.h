#pragma once
#include "core/osu_taiko.h"
#include <iomanip>
#include <locale>
#include <sstream>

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
    {core::TaikoWeight::Jacks,"Route readability","Cardinal jacks"},
    {core::TaikoWeight::Reversals,"Route readability","Cardinal reversals"},
    {core::TaikoWeight::Overlap,"Route readability","Crossings and overlaps"},
    {core::TaikoWeight::DiagonalJacks,"Route readability","Diagonal jacks"},
    {core::TaikoWeight::DiagonalReversals,"Route readability","Diagonal reversals"},
    {core::TaikoWeight::Motifs,"Phrase structure","Motif resemblance"},
    {core::TaikoWeight::Composition,"Phrase structure","Mid-phrase gesture changes",true},
    {core::TaikoWeight::RateDiagonals,"Pattern distribution","Diagonal frequency"},
    {core::TaikoWeight::RateJacks,"Pattern distribution","Jack frequency"},
    {core::TaikoWeight::RateReversals,"Pattern distribution","Reversal frequency"},
    {core::TaikoWeight::RateTrills,"Pattern distribution","Trill frequency"},
    {core::TaikoWeight::RateAnchors,"Pattern distribution","Anchor frequency"},
    {core::TaikoWeight::RateStreams,"Pattern distribution","Four-key stream frequency"}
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

// Locale-independent numeric fields; show at least two decimals without
// rounding small manually entered values to zero.
inline std::string FormatTaikoValue(double value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out<<std::setprecision(12)<<value;
    auto text=out.str();
    if (text.find_first_of("eE")==std::string::npos) {
        const auto dot=text.find('.');
        if (dot==std::string::npos) text+=".00";
        else if (text.size()-dot==2) text+='0';
    }
    return text;
}
inline constexpr int kTaikoSliderScale=100;
inline constexpr int kTaikoSliderMax=static_cast<int>(core::TaikoWeights::maxValue*kTaikoSliderScale);

// Range widgets emit integer ticks; convert before checking the shared
// coefficient bound. Manual entry retains arbitrary fractional precision.
inline std::optional<double> ParseTaikoValue(std::string text,bool slider=false) {
    std::replace(text.begin(),text.end(),',','.');
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    double value=0;
    in>>std::noskipws>>value;
    if (!in || !in.eof() || !std::isfinite(value)) return {};
    if (slider) {
        if (value!=std::floor(value)) return {};
        value/=kTaikoSliderScale;
    }
    if (value<0 || value>core::TaikoWeights::maxValue) return {};
    return value;
}
inline int TaikoSliderPosition(double value) {
    return static_cast<int>(std::lround(kTaikoSliderScale*value));
}

enum class TaikoEditKind { Style, Grid, Repeat, Expand, Reset, Weight, Previous, Next };
struct TaikoEdit {
    TaikoEditKind kind;
    int index=0;
    double value=1.;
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
                options.weights.Set(kTaikoControls[edit.index].key,edit.value);
            return;
        }
        const int count=core::TaikoWeights::count;
        do {
            selected=(selected+(edit.kind==TaikoEditKind::Previous ? count-1 : 1))%count;
        } while (!HasTaikoControl(options.style,selected));
    }
};
}
