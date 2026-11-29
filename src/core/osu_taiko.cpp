#include "core/osu_taiko.h"
#include "core/tempo_map.h"
#include "core/taiko_patterns.h"
#include "core/utf8.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <locale>
#include <sstream>

namespace locus::core {
namespace {
std::string_view Trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r");
    if (first == s.npos) return {};
    return s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
}
std::vector<std::string_view> Split(std::string_view s) {
    std::vector<std::string_view> fields;
    for (;;) {
        const auto comma = s.find(',');
        fields.push_back(Trim(s.substr(0, comma)));
        if (comma == s.npos) return fields;
        s.remove_prefix(comma + 1);
    }
}
template<class T> bool Integer(std::string_view s, T& value) {
    if (s.empty()) return false;
    const auto r = std::from_chars(s.data(), s.data()+s.size(), value);
    return r.ec == std::errc{} && r.ptr == s.data()+s.size();
}
bool Real(std::string_view s, double& value) {
    std::istringstream in{std::string(s)};
    in.imbue(std::locale::classic());
    in >> std::noskipws >> value;
    return in && in.eof() && std::isfinite(value);
}

// Identify conventional binary and triplet snaps in source-beat units.
// Prefer the coarsest matching subdivision; integer osu! timestamps can
// differ from the ideal grid by about a millisecond.
bool BinarySnap(double ms, double beatMs, double& snappedMs) {
    constexpr int divisions[] = {1,2,3,4,6,8,12,16,24,32};
    const double tolerance = std::min(1.1, beatMs / 64.0);
    for (const int d : divisions) {
        const double step = beatMs / d;
        const double nearest = std::round(ms / step) * step;
        if (std::abs(ms-nearest) <= tolerance) {
            if ((d & (d-1)) != 0) return false;
            snappedMs = nearest;
            return true;
        }
    }
    return false;
}

void InferGrid(TaikoBeatmap& map) {
    std::size_t section = 0;
    for (std::size_t i=1; i<map.notes.size(); ++i) {
        while (section+1<map.timing.size() &&
               map.notes[i].timeMs >= map.timing[section+1].startMs) ++section;
        auto& t = map.timing[section];
        if (section && map.notes[i-1].timeMs < t.startMs) continue;
        double a=0,b=0,delta=0;
        if (!BinarySnap(map.notes[i-1].timeMs-t.startMs,t.beatMs,a) ||
            !BinarySnap(map.notes[i].timeMs-t.startMs,t.beatMs,b) ||
            !BinarySnap(static_cast<double>(map.notes[i].timeMs-map.notes[i-1].timeMs),t.beatMs,delta) ||
            delta <= 0 || b <= a) continue;
        if (t.eighthMs == 0 || delta < t.eighthMs) t.eighthMs = delta;
    }
    // A sparse or entirely triplet-based section has no binary evidence.
    for (auto& t : map.timing)
        if (t.eighthMs == 0) t.eighthMs = t.beatMs / 2;
}
} // namespace

bool ParseOsuTaiko(std::string_view text, TaikoBeatmap& result, std::string& error) {
    const auto fail = [&](const char* reason) { error=reason; return false; };
    if (text.size()>kMaxTaikoFileBytes) return fail("osu! file is too large.");
    if (text.substr(0,3)=="\xef\xbb\xbf") text.remove_prefix(3);
    if (!utf8::Valid(text)) return fail("osu! file is not valid UTF-8.");
    TaikoBeatmap map;
    int mode=-1;
    bool header=false;
    std::string section;
    while (!text.empty()) {
        const auto end=text.find('\n');
        const auto line=Trim(text.substr(0,end));
        if (end==text.npos) text={}; else text.remove_prefix(end+1);
        if (line.empty() || line.substr(0,2)=="//") continue;
        if (!header) {
            constexpr std::string_view prefix="osu file format v";
            int version=0;
            if (line.substr(0,prefix.size())!=prefix ||
                !Integer(line.substr(prefix.size()),version) || version<=0)
                return fail("Invalid osu! file header.");
            header=true;
            continue;
        }
        if (line.front()=='[' && line.back()==']') {
            section=std::string(line); continue;
        }
        if (section=="[General]" || section=="[Metadata]") {
            const auto colon=line.find(':');
            if (colon==line.npos) continue;
            const auto key=Trim(line.substr(0,colon));
            const auto value=Trim(line.substr(colon+1));
            if (section=="[General]" && key=="Mode" && !Integer(value,mode))
                return fail("Invalid osu! game mode.");
            if (section=="[General]" && key=="AudioFilename") map.audioFile=std::string(value);
            if (section=="[General]" && key=="PreviewTime") {
                if (!Integer(value,map.previewMs)) map.previewMs=-1;
            }
            if (section=="[Metadata]") {
                if (key=="Version") map.title=std::string(value);
                if (key=="Title" && map.songTitle.empty()) map.songTitle=std::string(value);
                if (key=="TitleUnicode" && !value.empty()) map.songTitle=std::string(value);
                if (key=="Artist" && map.artist.empty()) map.artist=std::string(value);
                if (key=="ArtistUnicode" && !value.empty()) map.artist=std::string(value);
                if (key=="Creator") map.creator=std::string(value);
                if (key=="Tags") map.tags=std::string(value);
            }
        } else if (section=="[Events]" && map.backgroundFile.empty()) {
            const auto comma=line.find(',');
            if (comma!=line.npos && (Trim(line.substr(0,comma))=="0" ||
                                      Trim(line.substr(0,comma))=="Background")) {
                auto rest=line.substr(comma+1);
                const auto second=rest.find(',');
                if (second!=rest.npos) {
                    rest=Trim(rest.substr(second+1));
                    if (!rest.empty() && rest.front()=='"') {
                        const auto close=rest.find('"',1);
                        if (close!=rest.npos) map.backgroundFile=std::string(rest.substr(1,close-1));
                    } else map.backgroundFile=std::string(Trim(rest.substr(0,rest.find(','))));
                }
            }
        } else if (section=="[TimingPoints]" && mode==1) {
            const auto f=Split(line);
            double start=0,beat=0;
            int red=1;
            if (f.size()<2 || !Real(f[0],start) || !Real(f[1],beat) ||
                (f.size()>=7 && (!Integer(f[6],red) || (red!=0 && red!=1))))
                return fail("Invalid osu! timing point.");
            if (f.size()<7 && beat<0) red=0;
            if (!red) continue;
            if (start < -3600000 || start > 86400000 ||
                beat < 6 || beat > 86400000)
                return fail("Unsupported osu! timing point.");
            int meter=4;
            if (f.size()>=3 && (!Integer(f[2],meter) || meter<1 || meter>255))
                return fail("Invalid osu! time signature.");
            map.timing.push_back({start,beat,0,meter});
        } else if (section=="[HitObjects]" && mode==1) {
            const auto f=Split(line);
            std::int64_t ms=0;
            int type=0,sound=0;
            if (f.size()<5 || !Integer(f[2],ms) || !Integer(f[3],type) || !Integer(f[4],sound) ||
                ms<0 || ms>86400000 || !(type & (1|2|8)))
                return fail("Invalid or unsupported taiko hit object.");
            if (map.notes.size()>=65536) return fail("Too many taiko hit objects.");
            const bool circle=(type & 1)!=0;
            map.notes.push_back({ms,circle && (sound & (2|8))!=0,circle && (sound & 4)!=0});
        }
    }
    if (!header || mode!=1) return fail("Select a native osu!taiko (Mode: 1) map.");
    if (!utf8::ValidName(map.title,1024,1024)) return fail("Invalid osu! difficulty name.");
    if (map.timing.empty() || map.notes.empty()) return fail("Map has no timing points or hit objects.");
    std::stable_sort(map.timing.begin(),map.timing.end(),
        [](const auto& a,const auto& b){return a.startMs<b.startMs;});
    // A later uninherited point at the same offset supersedes the earlier one.
    std::vector<TaikoTiming> sections;
    for (const auto& t:map.timing) {
        if (!sections.empty() && sections.back().startMs==t.startMs) sections.back()=t;
        else sections.push_back(t);
    }
    map.timing=std::move(sections);
    std::sort(map.notes.begin(),map.notes.end(),
        [](const auto& a,const auto& b){return a.timeMs<b.timeMs;});
    if (std::adjacent_find(map.notes.begin(),map.notes.end(),
        [](const auto& a,const auto& b){return a.timeMs==b.timeMs;})!=map.notes.end())
        return fail("Simultaneous taiko objects cannot be represented as separate LOCUS notes.");
    InferGrid(map);
    result=std::move(map);
    error.clear();
    return true;
}

bool ConvertOsuTaiko(const TaikoBeatmap& source, const TaikoOptions& options,
                     LoadedChart& result, std::string& error, const TaikoAudio& audio,
                     const TaikoGuide& guide) {
    if (source.timing.empty() || source.notes.empty()) {
        error="Taiko analysis is empty."; return false;
    }
    constexpr std::array<Heading,8> headings{Heading::UpRight,Heading::Left,
        Heading::DownRight,Heading::Up,Heading::DownLeft,Heading::Right,
        Heading::UpLeft,Heading::Down};
    LoadedChart chart;
    chart.title=source.title;
    // Neutral editor projection; the existing library save path applies
    // the actual Song Set tempo while retaining every absolute timestamp.
    chart.route.ticksPerBeat=48;
    chart.route.snapDivision=4;
    chart.route.turns.reserve(source.notes.size());
    std::size_t section=0;
    for (const auto& t:source.timing) {
        if (!std::isfinite(t.startMs) || !std::isfinite(t.eighthMs) || t.eighthMs<=0 ||
            !std::isfinite(t.beatMs) || t.beatMs<=0 || t.meter<1) {
            error="Invalid inferred taiko grid."; return false;
        }
    }
    if (options.style!=TaikoStyle::Classic) {
        GenerateTaikoPatterns(source,options,audio,guide,chart.route);
        result=std::move(chart);
        error.clear();
        return true;
    }
    for (const auto& hit:source.notes) {
        const auto ms=hit.timeMs;
        while (section+1<source.timing.size() &&
               ms>=source.timing[section+1].startMs) ++section;
        const auto& t=source.timing[section];
        const double step=t.eighthMs*(options.grid==TaikoGrid::HalfSpeed?2:1);
        double phase=(ms-t.startMs)/step;
        const double rounded=std::round(phase);
        // Correct millisecond quantization only for positions near a
        // virtual grid boundary. All other notes inherit the preceding slot.
        if (std::abs(phase-rounded)*step<=std::min(1.1,step/8)) phase=rounded;
        const auto slot=static_cast<int>(std::fmod(std::floor(phase),8.0));
        const auto heading=headings[static_cast<std::size_t>((slot+8)%8)];
        chart.route.turns.push_back({TempoTickAtMs(chart.route,0,ms),heading,ms});
    }
    result=std::move(chart);
    error.clear();
    return true;
}
} // namespace locus::core
