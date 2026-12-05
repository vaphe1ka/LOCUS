#include "core/chart_difficulty.h"
#include "core/input_strain_primitives.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <functional>
#include <vector>

namespace locus::core {
namespace {

constexpr double kInvSqrt2 = 0.707106781186547524400844362104849039;
constexpr double kEpsilon = 1e-9;

struct Point { double x = 0.0, y = 0.0; };
Point Unit(Heading heading) noexcept {
    switch (heading) {
        case Heading::Up: return {0.0, -1.0};
        case Heading::Right: return {1.0, 0.0};
        case Heading::Down: return {0.0, 1.0};
        case Heading::Left: return {-1.0, 0.0};
        case Heading::UpRight: return {kInvSqrt2, -kInvSqrt2};
        case Heading::DownRight: return {kInvSqrt2, kInvSqrt2};
        case Heading::DownLeft: return {-kInvSqrt2, kInvSqrt2};
        case Heading::UpLeft: return {-kInvSqrt2, -kInvSqrt2};
    }
    return {};
}
struct Note {
    double timeMs = 0.0; // Real elapsed milliseconds at the selected rate.
    Point pos;
    Heading heading = Heading::Right;
    unsigned mask = 0;
    int keys = 1;
    double reading = 0.0;
};
double Nonnegative(double value) {
    return std::isfinite(value) ? std::max(0.0, value) : 0.0;
}
int HeadingIndex(Heading h) {
    switch (h) {
        case Heading::Up: return 0;
        case Heading::UpRight: return 1;
        case Heading::Right: return 2;
        case Heading::DownRight: return 3;
        case Heading::Down: return 4;
        case Heading::DownLeft: return 5;
        case Heading::Left: return 6;
        case Heading::UpLeft: return 7;
    }
    return 0;
}
using input_strain::Bits;
Point Sub(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
double Dot(Point a, Point b) { return a.x*b.x + a.y*b.y; }
double Cross(Point a, Point b) { return a.x*b.y - a.y*b.x; }
double Dist(Point a, Point b) { return std::sqrt(Dot(Sub(a,b), Sub(a,b))); }
double PointSegmentDistance(Point p, Point a, Point b) {
    const Point line = Sub(b, a);
    const double lengthSquared = Dot(line, line);
    if (lengthSquared < kEpsilon) return Dist(p, a);
    const double t = std::clamp(Dot(Sub(p, a), line) / lengthSquared, 0.0, 1.0);
    return Dist(p, {a.x + line.x*t, a.y + line.y*t});
}
bool Intersects(Point a, Point b, Point c, Point d) {
    const Point ab = Sub(b,a), cd = Sub(d,c), ac = Sub(c,a);
    const double determinant = Cross(ab,cd);
    if (std::abs(determinant) < kEpsilon) return false;
    const double t = Cross(ac,cd) / determinant;
    const double u = Cross(ac,ab) / determinant;
    // Endpoints count as overlaps, but immediate neighbor segments are skipped.
    return t >= -kEpsilon && t <= 1.0 + kEpsilon &&
           u >= -kEpsilon && u <= 1.0 + kEpsilon;
}
double SegmentDistance(Point a, Point b, Point c, Point d) {
    if (Intersects(a,b,c,d)) return 0.0;
    return std::min({
        PointSegmentDistance(a,c,d), PointSegmentDistance(b,c,d),
        PointSegmentDistance(c,a,b), PointSegmentDistance(d,a,b)});
}
double Percentile(std::vector<double> values, double fraction) {
    if (values.empty()) return 0.0;
    const std::size_t index = static_cast<std::size_t>(std::floor(
        std::clamp(fraction, 0.0, 1.0) * (values.size() - 1)));
    std::nth_element(values.begin(), values.begin() + index, values.end());
    return values[index];
}

// These are chart-only heuristics, not physiological or player-specific
// parameters. Times are elapsed real seconds at the selected rate.
constexpr double kSpeedTau = 0.45;
constexpr double kFingerTau = 0.48;
constexpr double kCoordinationTau = 0.42;
constexpr double kRhythmTau = 0.45;
constexpr double kStaminaTau = 6.0;
constexpr std::int64_t kSectionMs = 400;
enum Skill : std::size_t { Speed, Finger, Coordination, Rhythm, Stamina, SkillCount };
using Skills = std::array<double, SkillCount>;
constexpr double kSkillWeights[]={0.40,0.28,0.12,0.12,0.08};
double PhysicalNorm(const Skills& skills) {
    double sum=0.0;
    for (std::size_t i=0;i<SkillCount;++i) sum+=kSkillWeights[i]*skills[i]*skills[i];
    return std::sqrt(sum);
}

double Decay(double dt, double tau) {
    return std::exp(-dt / tau);
}

// Combine simultaneous skill loads before taking section maxima. Separate
// per-skill peaks are diagnostic only. Fixed normalization preserves hard
// passages when easy sections are appended and rewards sustained load.
double Aggregate(std::vector<double>& values) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(),values.end(),std::greater<double>{});
    double shortSum=0.0,longSum=0.0,shortWeight=1.0,longWeight=1.0;
    for (double v:values) {
        shortSum+=shortWeight*v*v;
        longSum+=longWeight*v*v;
        shortWeight*=0.90;
        longWeight*=0.985;
        if (longWeight<1e-12) break;
    }
    return 0.15*values.front()+0.60*std::sqrt(0.10*shortSum)+
           0.25*std::sqrt(0.015*longSum);
}

class SectionPeaks {
public:
    SectionPeaks(DifficultyTimeline* timeline,double duration,double firstMs,bool diagnostics)
        : timeline_(timeline), durationMs_(duration*1000.0), firstMs_(firstMs), diagnostics_(diagnostics) {}
    void Add(double relativeMs,const Skills& sample) {
        const auto section=static_cast<std::int64_t>(std::floor(relativeMs/kSectionMs));
        if (section!=current_) {
            if (current_>=0) Flush();
            current_=section;
            peak_.fill(0.0);
            combined_=0.0;
        }
        combined_=std::max(combined_,PhysicalNorm(sample));
        if (diagnostics_) for (std::size_t i=0;i<SkillCount;++i)
            peak_[i]=std::max(peak_[i],sample[i]);
    }
    struct Result { Skills skills{}; double combined=0.0; };
    Result Finish() {
        if (current_>=0) Flush();
        Result result;
        result.combined=Aggregate(combinedPeaks_);
        if (!diagnostics_) return result;
        std::vector<double> values;
        values.reserve(peaks_.size());
        for (std::size_t i=0;i<SkillCount;++i) {
            values.clear();
            for (const auto& p:peaks_) if (p[i]>0.0) values.push_back(p[i]);
            result.skills[i]=Aggregate(values);
        }
        return result;
    }
private:
    void Flush() {
        if (diagnostics_) peaks_.push_back(peak_);
        combinedPeaks_.push_back(combined_);
        if (!timeline_ || !std::isfinite(durationMs_) || durationMs_<=0) return;
        const double start=firstMs_+current_*kSectionMs;
        const double end=start+kSectionMs;
        if (end<=0 || start>=durationMs_) return;
        const double count=DifficultyTimeline::kBins;
        const auto lo=static_cast<std::size_t>(std::clamp(
            std::floor(start/durationMs_*count),0.0,count-1));
        const auto hi=static_cast<std::size_t>(std::clamp(
            std::ceil(end/durationMs_*count)-1,0.0,count-1));
        for (auto i=lo;i<=hi;++i)
            timeline_->peaks[i]=std::max(timeline_->peaks[i],combined_);
        timeline_->maximum=std::max(timeline_->maximum,combined_);
    }
    DifficultyTimeline* timeline_;
    double durationMs_;
    double firstMs_;
    bool diagnostics_;
    std::int64_t current_=-1;
    Skills peak_{};
    double combined_=0.0;
    std::vector<Skills> peaks_;
    std::vector<double> combinedPeaks_;
};

// Surprise is change in a sequence, rather than merely change of adjacent
// gaps. A stable alternating rhythm earns a discount after two repetitions.
// The bounded history requires actual evidence, not an accidental match.
double RhythmSurprise(double dt, const std::array<double, 8>& gaps,
                      std::size_t count) {
    if (count == 0) return 0.0;
    using input_strain::RhythmMemory;
    const auto distance = [](double a, double b) {
        // Ignore integer timestamp rounding; soften the upper outlier scale.
        return 2.0*std::tanh(.5*std::max(0.0,std::abs(std::log2(a/b))-0.04));
    };
    const double memory=std::min(RhythmMemory(dt),RhythmMemory(gaps[0]));
    const double adjacent = distance(dt, gaps[0]);
    double novelty = adjacent;
    for (std::size_t period = 2; period <= 4; ++period) {
        if (count < 2 * period - 1) continue;
        double error = distance(dt, gaps[period-1]);
        for (std::size_t j = 0; j < period-1; ++j)
            error += distance(gaps[j], gaps[j+period]);
        error /= static_cast<double>(period);
        double confidence=memory;
        for (std::size_t j=1;j<2*period-1;++j)
            confidence=std::min(confidence,RhythmMemory(gaps[j]));
        novelty = std::min(novelty, adjacent+(error-adjacent)*confidence);
    }
    return memory*(0.20 * adjacent + 0.80 * novelty);
}

class InputStrain {
public:
    Skills Add(const Note& note,const Note* prev) {
        const double dt=prev?(note.timeMs-prev->timeMs)/1000.0:
            std::numeric_limits<double>::infinity();
        // One timing action plus half an action for the second simultaneous key.
        const double executionWeight=1.0+0.5*(note.keys-1);
        speed_=speed_*Decay(dt,kSpeedTau)+executionWeight*(0.20+
            0.65*input_strain::Pressure(dt,0.25,0.8));
        double hardest=0.0,squares=0.0,retrigger=0.0;
        for (std::size_t f=0;f<fingers_.size();++f) {
            auto& finger=fingers_[f];
            finger.strain*=Decay(dt,kFingerTau);
            if (note.mask&(1u<<f)) {
                const double impulse=finger.seen?input_strain::RatingFingerImpulse(
                    (note.timeMs-finger.lastMs)/1000.0):0.0;
                finger.strain+=0.10+impulse;
                retrigger+=impulse;
                finger.lastMs=note.timeMs;
                finger.seen=true;
            }
            hardest=std::max(hardest,finger.strain);
            squares+=finger.strain*finger.strain;
        }
        const double fingerLoad=0.80*hardest+0.20*std::sqrt(squares);
        coordination_=coordination_*Decay(dt,kCoordinationTau)+
            input_strain::RatingCoordinationImpulse(note.mask,prev?prev->mask:0,dt);
        double surprise=0.0;
        if (prev) {
            if (gapCount_)
                surprise=RhythmSurprise(dt,gaps_,gapCount_)*
                    input_strain::Pressure(std::min(dt,gaps_[0]),0.25,0.8);
            for (std::size_t j=gaps_.size()-1;j>0;--j) gaps_[j]=gaps_[j-1];
            gaps_[0]=dt;
            gapCount_=std::min(gapCount_+1,gaps_.size());
        }
        rhythm_=rhythm_*Decay(dt,kRhythmTau)+0.45*surprise;
        endurance_=endurance_*Decay(dt,kStaminaTau)+
            (1.0+0.25*(note.keys-1)+0.35*retrigger)/kStaminaTau;
        return {speed_,fingerLoad,coordination_,rhythm_,input_strain::ReserveLoad(endurance_,2.0,.25)};
    }
private:
    struct FingerState {
        bool seen=false;
        double lastMs=0.0,strain=0.0;
    };
    std::array<FingerState,4> fingers_{};
    std::array<double,8> gaps_{};
    std::size_t gapCount_=0;
    double speed_=0.0,coordination_=0.0,rhythm_=0.0,endurance_=0.0;
};

} // namespace

ChartDifficulty CalculateChartDifficulty(const Chart& chart,
                                         double offsetSeconds,
                                         DifficultyTimeline* timeline,
                                         double durationSeconds,
                                         double clockRate, DifficultyDetail detail) {
    const bool diagnostics=detail==DifficultyDetail::Full;
    if (timeline) *timeline={};
    ChartDifficulty result;
    if (!std::isfinite(chart.bpm) || chart.bpm <= 0.0 ||
        chart.ticksPerBeat <= 0 || !std::isfinite(offsetSeconds) ||
        std::abs(offsetSeconds) > 3600.0 || !std::isfinite(clockRate) ||
        clockRate < 0.5 || clockRate > 1.5)
        return result;

    // Difficulty needs relative distances between exact note timestamps,
    // not the song endpoint. Imported JSON deliberately has lengthBeats=1
    // until the audio is loaded; creating a gameplay route here is incorrect.
    std::vector<Note> notes;
    notes.reserve(chart.turns.size());
    int lastTick = chart.firstBeat;
    Point position{};
    Heading preceding = chart.initialHeading;
    std::int64_t lastTime = std::numeric_limits<std::int64_t>::min();
    std::int64_t firstTime = 0;
    std::size_t totalKeys = 0;
    for (const auto& event : chart.turns) {
        if (!ValidHeading(event.direction) || event.beat < lastTick)
            continue;
        const std::int64_t currentTime =
            EventTimeMs(chart, event, offsetSeconds);
        if (currentTime < -3600000 || currentTime > 86400000 ||
            currentTime <= lastTime)
            continue;
        // Equivalent to the time-indexed gameplay trajectory, but invariant
        // under translation and independent of chart length or audio data.
        if (diagnostics && lastTime != std::numeric_limits<std::int64_t>::min()) {
            // Constant visual-reference units per real second. Neither the
            // authored grid nor any BPM segment affects path readability.
            const double distance = static_cast<double>(currentTime - lastTime)
                / (500.0 * clockRate);
            const Point unit = Unit(preceding);
            position.x += unit.x * distance;
            position.y += unit.y * distance;
        }
        const unsigned mask = HeadingArrowMask(event.direction);
        const int keys = Bits(mask);
        if (keys == 0) continue;
        if (notes.empty()) firstTime = currentTime;
        notes.push_back({static_cast<double>(currentTime - firstTime) / clockRate, position,
                         event.direction, mask, keys});
        totalKeys += static_cast<std::size_t>(keys);
        lastTick = event.beat;
        lastTime = currentTime;
        preceding = event.direction;
    }
    const std::size_t n = notes.size();
    result.notes = n;
    result.keyPresses = totalKeys;
    if (n == 0) return result;

    InputStrain input;
    SectionPeaks peaks(timeline,durationSeconds / clockRate,
                       static_cast<double>(firstTime) / clockRate,diagnostics);
    // Geometry is a separate editor diagnostic. It is deliberately absent
    // from the input strain calculation and final rating.
    for (std::size_t i = 0; i < n; ++i) {
        Note& cur = notes[i];
        const Note* prev = i ? &notes[i-1] : nullptr;
        peaks.Add(cur.timeMs, input.Add(cur, prev));
        if (!diagnostics || !prev) continue;
        const double dt = (cur.timeMs - prev->timeMs) / 1000.0;
        const double activeRatio=dt/1.5;
        result.activeSeconds += dt/std::sqrt(1.0+activeRatio*activeRatio);
        const int angle = std::abs(HeadingIndex(cur.heading) - HeadingIndex(prev->heading));
        const int eighths = std::min(angle, 8-angle);
        const double urgency = 1.0 + 0.8 * Decay(dt,0.40);
        // 135 degrees is now the largest supported authored turn. Keep
        // legacy reversals inspectable, but do not grant them a special
        // reading bonus or let them set the scale for playable charts.
        // Diagonal transitions at 45 degrees are harder to distinguish
        // visually than right-angle corners. This affects READ only.
        constexpr double kTurnLoads[]={0.0,2.0/3.0,1.0/3.0,1.0};
        const double turnLoad=kTurnLoads[std::min(eighths,3)];
        cur.reading = turnLoad * urgency;
        double clutter = 0.0;
        for (std::size_t back = 2; back <= 12 && back < i; ++back) {
            const auto j = i - back;
            if (j == 0) break;
            const double gap = SegmentDistance(prev->pos, cur.pos, notes[j-1].pos, notes[j].pos);
            const double proximity=gap/0.7;
            const double age=(cur.timeMs-notes[j].timeMs)/1000.0;
            clutter += 0.77*Decay(age,1.5)/(1.0+proximity*proximity);
        }
        cur.reading += 1.9*clutter/(1.9+clutter);
    }
    const auto physical=peaks.Finish();
    result.overall=Nonnegative(1.8*std::pow(physical.combined,0.85));
    if (!diagnostics) return result;
    const auto& skills=physical.skills;
    result.speed = skills[Speed];
    result.fingerStrain = skills[Finger];
    result.coordination = skills[Coordination];
    result.rhythm = skills[Rhythm];
    result.stamina = skills[Stamina];

    // Stable 1.8s density telemetry and the separate visual diagnostic.
    // The old active-wide average/percentile cannot dilute the new rating.
    std::vector<double> noteRates, readRates, keyRates;
    noteRates.reserve(n); readRates.reserve(n); keyRates.reserve(n);
    std::size_t first = 0;
    int keys = 0;
    double reading = 0.0;
    constexpr double window = 1.8;
    for (std::size_t i = 0; i < n; ++i) {
        keys += notes[i].keys;
        reading += notes[i].reading;
        while (first < i && notes[i].timeMs - notes[first].timeMs > 1800) {
            keys -= notes[first].keys;
            reading -= notes[first].reading;
            ++first;
        }
        const double nps = static_cast<double>(i - first + 1) / window;
        const double kps = keys / window;
        noteRates.push_back(nps);
        keyRates.push_back(kps);
        readRates.push_back(reading / window);
        result.notesPerSecondPeak = std::max(result.notesPerSecondPeak, nps);
        result.keysPerSecondPeak = std::max(result.keysPerSecondPeak, kps);
    }
    const double n85 = Percentile(noteRates, 0.85);
    result.reading = Nonnegative(
        0.80 * (0.75 * Percentile(readRates, 0.85) + 0.25 * Percentile(readRates, 0.95)) *
        std::sqrt(0.45*0.45+n85/3.0));
    result.peak = Nonnegative(0.58 * input_strain::ReserveLoad(
        0.75 * Percentile(keyRates, 0.99) + 0.25 * result.keysPerSecondPeak,1.0,.15));

    return result;
}

} // namespace locus::core
