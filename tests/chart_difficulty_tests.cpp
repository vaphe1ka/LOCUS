#include "core/chart_difficulty.h"
#include "core/input_strain_primitives.h"
#include "core/chart_editor.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>

using namespace locus::core;

namespace {
bool Check(bool condition, const char* label) {
    if (!condition) std::cerr << "DIFFICULTY_FAIL " << label << '\n';
    return condition;
}
Chart Sequence(std::size_t n, const std::vector<int>& gaps,
               const std::vector<Heading>& headings) {
    Chart chart;
    chart.bpm = 120.0;
    chart.ticksPerBeat = 24;
    chart.initialHeading = Heading::Right;
    int ms = 5000;
    for (std::size_t i = 0; i < n; ++i) {
        if (i) ms += gaps[(i-1) % gaps.size()];
        chart.turns.push_back({
            TickAtTimeMs(chart.bpm, chart.ticksPerBeat, 0, ms),
            headings[i % headings.size()], ms
        });
    }
    chart.lengthBeats = chart.turns.empty() ? 48 : chart.turns.back().beat + 48;
    return chart;
}
// Anonymized calibration input sequences: only relative gaps and physical
// headings, no song assets, metadata, absolute offsets or authored IDs.
// Each pair consists of a gap-table index (a..z) and heading index (0..7).
template<std::size_t N,std::size_t M>
Chart ReferencePattern(const int (&gaps)[N],const char (&events)[M]) {
    static_assert((M-1)%2==0,"reference pattern encoding");
    constexpr Heading headings[]={Heading::Up,Heading::Right,Heading::Down,Heading::Left,
        Heading::UpRight,Heading::DownRight,Heading::DownLeft,Heading::UpLeft};
    Chart chart;
    int ms=5000;
    for (std::size_t i=0;i<M-1;i+=2) {
        const auto gap=static_cast<std::size_t>(events[i]-'a');
        const auto key=static_cast<std::size_t>(events[i+1]-'0');
        if (gap>=N || key>=8) return {};
        ms+=gaps[gap];
        chart.turns.push_back({static_cast<int>(i/2+1),headings[key],ms});
    }
    chart.lengthBeats=static_cast<int>(chart.turns.size()+1);
    return chart;
}
Chart SparseReference() {
    constexpr int gaps[]={0,342,343,353,363,364,387,400,514,515,685,686,718,754,755,857,
        1028,1029,1049,1371,1372,2400,2742,2743,7771,10971};
    return ReferencePattern(gaps,
"a3q0c5r3c0q1c6r0b3j2i1c2i1p0j3i0c1i2p1r2c7q1c2r3b4r2c1i0i3c0j3p2x2i1i7c1r2b3j0i1c7q3c0j1i2c3i0p3i2j1"
"c2i3p0i1j6b1r0c3i0i5c0r3c2i1i2c1i0j3c0w3x2x1x1t3c0c0c2c1l2k3l2l1k0l3l0l1k2c1c0l3c0b3c2c0c3c2t5v5c3l0"
"l3b3c0c3c2r1b6r1c6q1c2r1c0k1l0c3c1c0c3k2l1c1c2c1b6r0c6l0b3c4l2l3c2b1c2c4r0c3b3c0c3c2r1b2c2c1c2c1c0i3"
"i0j3i0c6k1c2c3c3c2c3c0q1c1c0c2c1b0r0c1c2c2b0c3l0l1k0l3i2j1i2i1c2c7v7c1l2k2c1c3c2c7q0c5r0c6q1c7r2b3c0"
"j1i2i1i2c7c2i1j0i3i0c5r1c0k1c0c5l3k0c3c2c3c0z1u2q1c2u3q0c3i2j1b2j1p0i3i0c1l2c1c2t3r0c3t0r3b2j1i2c1i0"
"p3j0i3c2k1c2c3x0x1x1t3c0c4c2c1k0l3l0k1l2l1l2k3l0c3c2k1c2c3c3c0c3c0t4v5c3l0k0c3c1c0c5q2c3r1c7q1c6r2b4"
"l2l1c1c2b1c0l3l0c1b3c0c3r2c1k2c1c6l0k1c0c3c0c6q2c1c0c2c1c6q0c3c3c0c3c2q1c2c3c1c2b4r0c3c3c0b3c2r2c1c1"
"b2c1c7r0c3b2c2c0c1l2k1l0l3i0i3j0i3c0c5v4c3k2l2c3c1c2b4r2c4q2c7r3c0q3c2c1i0j3i0i3c0c3i2i1j2i3c5s3d0m1"
"e1f6n1o2g2g3h3h0y4");
}
Chart StreamReference() {
    constexpr int gaps[]={0,125,187,188,250,281,375,562,625,750,1125,1500,1875,3375};
    return ReferencePattern(gaps,
"a0g1c2g3d0g3c0g1d2g3c0d1g0c3g2d1g2c1g0d3g2c1d2g3c0d1c1d2g1c2d3c3g0d1c2d3g2c1d2c3d0c3d0g1g2g1g0j3g0g3"
"g3g2g2g1g1g2g2g1g1g0j1g1g0g0g3g3g0g0g3g3g0g0g3g3g2j3g3g5j4j2g1g2g2g1g1g2g2g3j0g0g3g3g0g0g3g3g0g0g1g1"
"g2g2g3g3g0g1g2g1k0g3e0b3g3g2g2e1b2g2g4j3e0e1e2g1e2b1g0e3b0g3g0g1e2b1g2e3b0g1e2b1j7j0g3g0g3g3g2e2b1g0"
"g0g3e3b0g1e2b1l5g3g0g1e2b1g2g3g2e1b2g1g2g3g0g3g0j3g0g1j0g1g2j1g2g3j2g3g0f1f0d3f0f3d2f3f2d1f2f1d2f3f2"
"d1f2f1d2g3g0j3g3g0g3g0g0g1g0g1g1g2g1g0g0g3f0f2d3g2g1g2g3g2g1g2g3g3g0g3g0g1g2j1g1g2g1g2g3g0g3g0g0g3g3"
"g0g1g2f1f0d3g2g1g2g1g0g3g0g1g0g3g0g3g2g1g2g1h2d2h3d0h3d3j0g1c2d1g0c3d0g1c2d3g0g3g2c1d2g3c0d3g2c1d2g1"
"c0d3g2c1d2g3c0d3g0c1d2j3g2c1d2g3c0d3g2c1d2g3c0d1g0c3d0g1c2d1g0c3d0g1g2g2g1g2g4g0g1g0n5g2g1g3g0b3e2g1"
"b2i7g1g1g2g1b2e3g0b3i7g3g2g0g3b0e1g2b1i7g2g2g1g0g3g0g6g0g0g3g1g2b1e0g3b0i5g3g3g0g3b0e1g2b1i5g1g0g2g1"
"b2e3g0b3i0g0g1g1m4g2c1d2g3g2g1c2d1j2g3c0d3g0g3g2c1d2j3g0c3d0g1g2g1c2d1j3g0g0g1g2g1g2g7g1g0c3d0g3g2g3"
"c0d3j2g1c2d1g0g3g0g1j2g3c0d3g0g3g2c1d2j7g2g1g2g4g3g2g7g4");
}

bool Finite(const ChartDifficulty& d) {
    for (double value : {d.overall,d.speed,d.fingerStrain,d.rhythm,d.coordination,d.reading,
                         d.stamina,d.peak,d.notesPerSecondPeak,
                         d.keysPerSecondPeak,d.activeSeconds})
        if (!std::isfinite(value) || value < 0.0) return false;
    return true;
}
bool SameDimensions(const ChartDifficulty& a, const ChartDifficulty& b) {
    for (const auto diff : {a.overall-b.overall, a.speed-b.speed, a.fingerStrain-b.fingerStrain,
                           a.rhythm-b.rhythm, a.coordination-b.coordination,
                           a.reading-b.reading, a.stamina-b.stamina,
                           a.peak-b.peak})
        if (std::abs(diff) > 1e-8) return false;
    return true;
}
}
int main() {
    bool ok = true;
    using input_strain::RhythmMemory;
    using input_strain::ReserveLoad;
    ok &= Check(RhythmMemory(1.499)>RhythmMemory(1.501) &&
                RhythmMemory(1.499)-RhythmMemory(1.501)<.01 &&
                RhythmMemory(10.)<.001,"rhythm history fades continuously across pauses");
    ok &= Check(ReserveLoad(0.,2.,.25)==0. &&
                ReserveLoad(1.99,2.,.25)>0. &&
                ReserveLoad(2.01,2.,.25)>ReserveLoad(1.99,2.,.25) &&
                ReserveLoad(2.01,2.,.25)-ReserveLoad(1.99,2.,.25)<.02,
                "endurance has a smooth reserve rather than an activation cutoff");
    Chart empty;
    const auto blank = CalculateChartDifficulty(empty);
    ok &= Check(blank.overall == 0 && blank.notes == 0 &&
                blank.keyPresses == 0, "empty chart has zero difficulty");

    const auto stream = Sequence(128,{100},{Heading::Right,Heading::Up});
    const auto normal = CalculateChartDifficulty(stream);
    const auto half = CalculateChartDifficulty(stream,0,nullptr,0,0.75);
    const auto modFast = CalculateChartDifficulty(stream,0,nullptr,0,1.25);
    ok &= Check(half.overall < normal.overall && normal.overall < modFast.overall &&
                half.keyPresses == modFast.keyPresses && half.notes == modFast.notes &&
                half.activeSeconds > modFast.activeSeconds,
                "rate mods recalculate physical strain on real elapsed time");
    ok &= Check(SameDimensions(normal,CalculateChartDifficulty(stream,0,nullptr,0,1.0)) &&
                CalculateChartDifficulty(stream,0,nullptr,0,0).notes == 0,
                "default is native difficulty; invalid rate rejected");
    const auto equivalent = Sequence(128,{80},{Heading::Right,Heading::Up});
    ok &= Check(SameDimensions(modFast,CalculateChartDifficulty(equivalent)),
                "125 percent is equivalent to actually shortening every gap by 20 percent");

    auto modShifted = stream;
    for (auto& note : modShifted.turns) note.timeMs += 123456;
    ok &= Check(SameDimensions(CalculateChartDifficulty(stream,0,nullptr,0,1.01),
                               CalculateChartDifficulty(modShifted,0,nullptr,0,1.01)),
                "fractional rate is invariant under a shift of exact timestamps");

    DifficultyTimeline graph;
    const auto timelineChart=Sequence(40,{100},{Heading::Right,Heading::Up});
    const auto withGraph=CalculateChartDifficulty(timelineChart,0,&graph,20);
    ok &= Check(SameDimensions(withGraph,CalculateChartDifficulty(timelineChart)) &&
                graph.maximum>0 && graph.peaks.front()==0 && graph.peaks.back()==0 &&
                *std::max_element(graph.peaks.begin(),graph.peaks.end())==graph.maximum,
                "timeline preserves rating and song-time silence");
    CalculateChartDifficulty(empty,0,&graph,20);
    ok &= Check(graph.maximum==0,"empty chart clears timeline");

    // Imported library difficulties have not yet decoded their song file.
    // Their chart length stays at its default until play activation.
    Chart unprepared = Sequence(60, {200}, {Heading::Right, Heading::Up});
    unprepared.lengthBeats = 32;
    const auto indexed = CalculateChartDifficulty(unprepared);
    ok &= Check(indexed.notes == unprepared.turns.size() &&
                indexed.overall > 0.0 && indexed.reading > 0.0,
                "valid imported chart is rated before audio duration is known");

    // Imported multi-minute charts have no decoded duration. The parser
    // deliberately leaves lengthBeats=1. Reproduce the sizes, tempos and
    // offsets of all four Eviternity-package difficulties.
    struct ImportedProfile {
        int ticks;
        int count;
        int firstMs;
        int spacingMs;
    };
    for (const ImportedProfile p : {
            ImportedProfile{12, 228, 19413, 240},
            ImportedProfile{24, 127, 165333, 120},
            ImportedProfile{24, 79, 149973, 240},
            ImportedProfile{12, 271, 19413, 240}}) {
        Chart imported;
        imported.bpm = 250.0;
        imported.ticksPerBeat = p.ticks;
        imported.lengthBeats = 1; // ParseChartJson before audio loading.
        imported.start = {0, 0};
        for (int i = 0; i < p.count; ++i) {
            const auto time = static_cast<std::int64_t>(p.firstMs) +
                              static_cast<std::int64_t>(i) * p.spacingMs;
            imported.turns.push_back({
                TickAtTimeMs(imported.bpm, imported.ticksPerBeat, 1.173, time),
                (i % 2 == 0) ? Heading::UpRight : Heading::Left, time});
        }
        const auto actual = CalculateChartDifficulty(imported, 1.173);
        ok &= Check(actual.notes == imported.turns.size() &&
                    actual.overall > 0.0 && actual.speed > 0.0 &&
                    actual.reading > 0.0,
                    "dense imported chart has nonzero difficulty before audio");
    }

    const auto easyChart = Sequence(45, {500}, {Heading::Right});
    const auto fastChart = Sequence(45, {100}, {Heading::Right});
    const auto easy = CalculateChartDifficulty(easyChart);
    const auto fast = CalculateChartDifficulty(fastChart);
    ok &= Check(Finite(easy) && Finite(fast) && fast.speed > easy.speed &&
                fast.overall > easy.overall && fast.notes == 45 &&
                fast.keyPresses == 45,
                "more notes per second raises speed and rating, not BPM alone");

    const auto denser = CalculateChartDifficulty(
        Sequence(180, {55}, {Heading::Right}));
    const auto extreme = CalculateChartDifficulty(
        Sequence(180, {35}, {Heading::Right}));
    ok &= Check(Finite(extreme) && denser.speed > fast.speed &&
                extreme.speed > denser.speed &&
                extreme.overall > denser.overall &&
                extreme.overall > 10.0 && extreme.speed > denser.speed,
                "difficulty grows past ten without saturating on dense streams");

    const auto sustained = CalculateChartDifficulty(
        Sequence(180, {100}, {Heading::Right}));
    const auto fragmented = CalculateChartDifficulty(
        Sequence(180, {100,100,100,100,100,100,100,100,100,100,3000},
                 {Heading::Right}));
    ok &= Check(sustained.notes == fragmented.notes &&
                sustained.speed > fragmented.speed &&
                sustained.overall > fragmented.overall,
                "whole-chart sustained density matters beyond isolated bursts");

    const auto diagonal = CalculateChartDifficulty(
        Sequence(45, {100}, {Heading::UpRight}));
    ok &= Check(diagonal.keyPresses == 90 &&
                std::abs(diagonal.speed-1.5*fast.speed)<1e-9 &&
                diagonal.coordination > fast.coordination &&
                diagonal.keysPerSecondPeak > fast.keysPerSecondPeak &&
                diagonal.overall > fast.overall,
                "diagonal is one note but two physical keys and greater strain");

    // The difficult case is NOT merely a chord: the next note reuses a
    // physical key from that chord, so the finger must reattack quickly.
    // Compare equally dense sequences with identical note/key totals.
    const auto sharedChordToSingle = CalculateChartDifficulty(
        Sequence(80, {100}, {Heading::UpRight, Heading::Right}));
    const auto freshChordToSingle = CalculateChartDifficulty(
        Sequence(80, {100}, {Heading::UpRight, Heading::Down}));
    ok &= Check(sharedChordToSingle.notes == freshChordToSingle.notes &&
                sharedChordToSingle.keyPresses == freshChordToSingle.keyPresses &&
                sharedChordToSingle.coordination >
                    freshChordToSingle.coordination &&
                sharedChordToSingle.overall > freshChordToSingle.overall,
                "diagonal followed by its shared cardinal key is harder");

    const auto sharedChordToChord = CalculateChartDifficulty(
        Sequence(80, {100}, {Heading::UpRight, Heading::DownRight}));
    const auto freshChordToChord = CalculateChartDifficulty(
        Sequence(80, {100}, {Heading::UpRight, Heading::DownLeft}));
    ok &= Check(sharedChordToChord.keyPresses == freshChordToChord.keyPresses &&
                sharedChordToChord.coordination >
                    freshChordToChord.coordination &&
                sharedChordToChord.overall > freshChordToChord.overall,
                "rapid overlapping diagonal doubles carry extra coordination strain");

    // All of these transitions are playable without direct reversals.
    // Equal-density 45/135 degree chord-to-single patterns already have
    // a physically meaningful ordering: rapid shared-key reuse is harder.
    for (double rate : {0.75,1.0,1.25,1.5}) {
        const auto shared=Sequence(120,{125},{Heading::UpRight,Heading::Right});
        const auto fresh=Sequence(120,{125},{Heading::UpRight,Heading::Down});
        const auto adjacentChords=Sequence(120,{125},{Heading::UpRight,Heading::DownRight});
        const auto chordRoll=Sequence(120,{125},{Heading::UpRight,Heading::DownRight,
            Heading::DownLeft,Heading::UpLeft});
        ok &= Check(!FirstReversal(shared) && !FirstReversal(fresh) &&
                    !FirstReversal(adjacentChords) && !FirstReversal(chordRoll),
                    "calibration patterns satisfy the new authoring rule");
        const auto a=CalculateChartDifficulty(shared,0,nullptr,0,rate);
        const auto b=CalculateChartDifficulty(fresh,0,nullptr,0,rate);
        const auto c=CalculateChartDifficulty(adjacentChords,0,nullptr,0,rate);
        const auto d=CalculateChartDifficulty(chordRoll,0,nullptr,0,rate);
        ok &= Check(a.keyPresses==b.keyPresses && a.overall>b.overall &&
                    c.keyPresses==d.keyPresses && c.overall>d.overall,
                    "legal shared-key patterns and repeated chord anchors remain harder at every rate");
    }
    {
        // Three notes isolate a single angular transition from clutter and
        // give the percentile diagnostic enough samples to observe it.
        const auto read=[&](Heading h) {
            return CalculateChartDifficulty(Sequence(3,{125},{Heading::Right,h,h})).reading;
        };
        const double r0=read(Heading::Right),r45=read(Heading::UpRight),
            r90=read(Heading::Up),r135=read(Heading::UpLeft),r180=read(Heading::Left);
        ok &= Check(r0==0 && r90>r0 && r45>r90 && r135>r45 &&
                    std::abs(r135-r180)<1e-12 && std::abs(r135-3*r90)<1e-12 &&
                    std::abs(r45-2*r90)<1e-12,
                    "READ rates 45-degree turns above 90-degree turns without a reversal surcharge");
        ok &= Check(std::abs(read(Heading::DownRight)-r45)<1e-12 &&
                    std::abs(read(Heading::Down)-r90)<1e-12,
                    "left and right 45/90-degree turns have identical isolated READ");
        ok &= Check(std::abs(read(Heading::DownLeft)-r135)<1e-12,
                    "left and right 135-degree turns have identical isolated READ");
    }

    const auto relaxedChordReuse = CalculateChartDifficulty(
        Sequence(80, {650}, {Heading::UpRight, Heading::Right}));
    ok &= Check(sharedChordToSingle.coordination >
                relaxedChordReuse.coordination &&
                sharedChordToSingle.overall > relaxedChordReuse.overall,
                "shared-key retrigger pressure falls as intervals get longer");

    const auto steady = CalculateChartDifficulty(
        Sequence(60, {220}, {Heading::Right}));
    const auto swing = CalculateChartDifficulty(
        Sequence(60, {130,310}, {Heading::Right}));
    ok &= Check(swing.rhythm > steady.rhythm &&
                swing.notes == steady.notes,
                "irregular intervals increase rhythm complexity at equal average tempo");

    const auto loops = CalculateChartDifficulty(
        Sequence(60, {220}, {Heading::Right,Heading::Left}));
    ok &= Check(loops.reading > steady.reading &&
                loops.fingerStrain < steady.fingerStrain &&
                loops.overall < steady.overall,
                "alternating fingers are easier than jacks despite route overlap");
    const auto roll = CalculateChartDifficulty(Sequence(80, {100},
        {Heading::Up, Heading::Right, Heading::Down, Heading::Left}));
    const auto trill = CalculateChartDifficulty(Sequence(80, {100},
        {Heading::Up, Heading::Right}));
    const auto jack = CalculateChartDifficulty(Sequence(80, {100}, {Heading::Up}));
    ok &= Check(roll.keyPresses == jack.keyPresses && trill.keyPresses == jack.keyPresses &&
                roll.fingerStrain < trill.fingerStrain && trill.fingerStrain < jack.fingerStrain &&
                roll.overall < trill.overall && trill.overall < jack.overall,
                "same NPS: distributed roll < trill < one-finger jack");
    const auto chordJack = CalculateChartDifficulty(Sequence(80, {100}, {Heading::UpRight}));
    ok &= Check(chordJack.overall > jack.overall &&
                chordJack.coordination > jack.coordination,
                "two-finger chordjack is harder than single jack");
    // Same physical workload (one-to-one remapping of all four keys)
    // may change route crossings and turn angles. It must not change score.
    const auto routeA = CalculateChartDifficulty(Sequence(120, {100,140},
        {Heading::Up,Heading::Right,Heading::Down,Heading::Left}));
    const auto routeB = CalculateChartDifficulty(Sequence(120, {100,140},
        {Heading::Up,Heading::Down,Heading::Right,Heading::Left}));
    ok &= Check(std::abs(routeA.overall - routeB.overall) < 1e-8 &&
                std::abs(routeA.reading - routeB.reading) > 1e-3,
                "geometry cannot change difficulty for equivalent input");
    const auto irregular = CalculateChartDifficulty(Sequence(80, {75,150,50,125,110,190,90},
        {Heading::Right}));
    const auto repeating = CalculateChartDifficulty(Sequence(80, {75,150},
        {Heading::Right}));
    ok &= Check(irregular.rhythm > repeating.rhythm,
                "repeating rhythm is discounted relative to irregular gaps");
    auto padded = Sequence(80, {100}, {Heading::Right});
    const auto burst = CalculateChartDifficulty(padded);
    auto tail = Sequence(500, {800}, {Heading::Right});
    for (auto e : tail.turns) {
        e.timeMs += 30000;
        e.beat = TickAtTimeMs(padded.bpm, padded.ticksPerBeat, 0, e.timeMs);
        padded.turns.push_back(e);
    }
    ok &= Check(CalculateChartDifficulty(padded).overall + 1e-8 >= burst.overall,
                "padding a hard passage with easy notes cannot dilute rating");

    const auto shortStream = CalculateChartDifficulty(
        Sequence(18, {190}, {Heading::Right,Heading::Down}));
    const auto longStream = CalculateChartDifficulty(
        Sequence(180, {190}, {Heading::Right,Heading::Down}));
    ok &= Check(longStream.stamina > shortStream.stamina &&
                longStream.activeSeconds > shortStream.activeSeconds,
                "long sustained patterns require more stamina");

    Chart pauseChart = Sequence(3, {30000}, {Heading::Right});
    const auto pauses = CalculateChartDifficulty(pauseChart);
    ok &= Check(pauses.activeSeconds <= 3.01 && pauses.stamina < 0.4,
                "silent song gaps do not inflate stamina");

    Chart transformed = Sequence(
        50, {160,260,180}, {Heading::Right,Heading::Up,
                            Heading::DownLeft,Heading::UpRight});
    const auto reference = CalculateChartDifficulty(transformed);
    Chart reflected = transformed;
    reflected.initialHeading = MirrorHeadingHorizontal(reflected.initialHeading);
    for (auto& e : reflected.turns)
        e.direction = MirrorHeadingHorizontal(e.direction);
    const auto mirror = CalculateChartDifficulty(reflected);
    ok &= Check(SameDimensions(reference, mirror),
                "left-right reflection does not change intrinsic chart difficulty");

    Chart rotated = transformed;
    rotated.initialHeading = RotateHeading(rotated.initialHeading, 2);
    for (auto& e : rotated.turns)
        e.direction = RotateHeading(e.direction, 2);
    ok &= Check(SameDimensions(reference, CalculateChartDifficulty(rotated)),
                "90-degree rotation has the same difficulty");

    Chart reticked = transformed;
    reticked.ticksPerBeat *= 2;
    for (auto& e : reticked.turns) e.beat *= 2;
    reticked.lengthBeats *= 2;
    ok &= Check(SameDimensions(reference, CalculateChartDifficulty(reticked)),
                "increasing snap resolution alone cannot change difficulty");

    // A BPM map is editor notation. Identical song-time inputs and headings
    // must produce identical rating dimensions, even with tempo changes.
    Chart slowerGrid = transformed;
    slowerGrid.bpm = 60.0;
    ok &= Check(SameDimensions(reference,
                               CalculateChartDifficulty(slowerGrid)),
                "changing only BPM does not change any difficulty component");
    Chart variableGrid = transformed;
    variableGrid.bpm = 180.0;
    variableGrid.tempoMap = {{0, 180.0}, {7200, 73.0}, {11000, 260.0}};
    ok &= Check(SameDimensions(reference,
                               CalculateChartDifficulty(variableGrid)),
                "changing tempo map without note timestamps is rating-invariant");

    Chart shifted = transformed;
    for (auto& e : shifted.turns) e.timeMs += 10000;
    ok &= Check(SameDimensions(reference,
                CalculateChartDifficulty(shifted, 10.0)),
                "shifting all timestamps and offset together is rating-invariant");

    Chart single = Sequence(1, {200}, {Heading::Up});
    const auto lone = CalculateChartDifficulty(single);
    ok &= Check(Finite(lone) && lone.notes == 1 && lone.overall < 2.0,
                "one isolated note is not classified as an extreme chart");

    // Calibrated continuous families: no per-chart constants or star floor.
    for (const auto gap : {1000,500,375,250,187,125,100,55}) {
        const auto roll=CalculateChartDifficulty(Sequence(120,{gap},
            {Heading::Up,Heading::Right,Heading::Down,Heading::Left}));
        const auto trill=CalculateChartDifficulty(Sequence(120,{gap},{Heading::Up,Heading::Right}));
        const auto jack=CalculateChartDifficulty(Sequence(120,{gap},{Heading::Up}));
        const auto chord=CalculateChartDifficulty(Sequence(120,{gap},{Heading::UpRight}));
        ok &= Check(roll.overall<trill.overall && trill.overall<jack.overall && jack.overall<chord.overall,
                    "V7 calibrated pattern ordering at equal event speed");
        if (gap==1000) ok &= Check(roll.overall<0.8 && chord.overall<1.0,"slow actions remain beginner level");
        if (gap==125) ok &= Check(roll.overall>4.3 && roll.overall<4.8 &&
            chord.overall>8.0 && chord.overall<8.6,"125ms reference pattern calibration");
    }
    const auto slowRhythm=CalculateChartDifficulty(Sequence(100,{500,1000},{Heading::Right,Heading::Up}));
    const auto fastRhythm=CalculateChartDifficulty(Sequence(100,{100,200},{Heading::Right,Heading::Up}));
    ok &= Check(slowRhythm.rhythm<fastRhythm.rhythm,"same ratio costs more at fast absolute tempo");
    const auto rounding=CalculateChartDifficulty(Sequence(120,{187,188},{Heading::Up,Heading::Right}));
    ok &= Check(rounding.rhythm<1e-8,"millisecond rounding creates no artificial rhythm strain");
    const auto beginner=CalculateChartDifficulty(Sequence(400,{343,1029,343,514,514},
        {Heading::Right,Heading::UpRight,Heading::Down,Heading::Left,Heading::Up}));
    const auto intermediate=CalculateChartDifficulty(Sequence(480,{375,187,188,375,125,250},
        {Heading::Right,Heading::Up,Heading::Left,Heading::Down}));
    ok &= Check(beginner.overall<2.0 && intermediate.overall>beginner.overall*1.35,
                "sparse chord chart cannot rival dense variable streams");
    const auto sparseReference=SparseReference();
    const auto streamReference=StreamReference();
    ok &= Check(sparseReference.turns.size()==409 && streamReference.turns.size()==478,
                "reference fixture event counts");
    double priorSparse=0,priorStream=0;
    for (double rate:{0.75,1.0,1.25,1.5}) {
        const auto sparse=CalculateChartDifficulty(sparseReference,0,nullptr,0,rate);
        const auto stream=CalculateChartDifficulty(streamReference,0,nullptr,0,rate);
        ok &= Check(Finite(sparse) && Finite(stream) && sparse.notes==409 && stream.notes==478 &&
                    sparse.keyPresses==455 && stream.keyPresses==497 &&
                    sparse.overall>priorSparse && stream.overall>priorStream &&
                    stream.overall>sparse.overall*1.35,"reference patterns separate consistently across rates");
        const auto sparseFast=CalculateChartDifficulty(sparseReference,0,nullptr,0,rate,DifficultyDetail::StarsOnly);
        const auto streamFast=CalculateChartDifficulty(streamReference,0,nullptr,0,rate,DifficultyDetail::StarsOnly);
        ok &= Check(sparseFast.overall==sparse.overall && streamFast.overall==stream.overall &&
                    sparseFast.keyPresses==sparse.keyPresses && streamFast.notes==stream.notes &&
                    streamFast.reading==0 && streamFast.speed==0,
                    "stars-only PP path is identical without unused diagnostics");
        if (rate==1.0) ok &= Check(std::abs(sparse.overall-1.7294)<0.035 &&
            std::abs(stream.overall-2.6040)<0.035,"V7 supplied chart calibration anchors");
        priorSparse=sparse.overall; priorStream=stream.overall;
    }
    Chart invalid = transformed;
    invalid.bpm = 0.0;
    ok &= Check(CalculateChartDifficulty(invalid).notes == 0,
                "invalid tempo never produces NaN or undefined rating");

    // Editor exposes revision-cached difficulty without altering dirty state.
    ChartEditor editor;
    const auto before = editor.Difficulty();
    editor.SelectBeat(3);
    editor.PutTurn(Heading::UpRight);
    const auto changed = editor.Difficulty();
    ok &= Check(changed.notes == 1 && before.notes == 0 &&
                editor.Difficulty().notes == 1,
                "editor rating refreshes after modifying notes");
    ok &= Check(editor.Undo() && editor.Difficulty().notes == 0 &&
                editor.Redo() && editor.Difficulty().notes == 1,
                "editor rating refreshes after undo/redo");
    editor.NewDraft();
    ok &= Check(editor.Difficulty().notes == 0,
                "new blank editor does not reuse previous cached score");

    if (!ok) return 1;
    std::cout << "DIFFICULTY_V7_PASS physical key strain and recovery\n";
    return 0;
}
