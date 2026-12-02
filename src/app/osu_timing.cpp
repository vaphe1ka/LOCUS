#include "app/osu_timing.h"
#include "app/song_set_manifest.h"
#include "core/tempo_map.h"
#include "core/utf8.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <locale>
#include <sstream>

namespace locus::app {
namespace {
std::string_view Trim(std::string_view value) {
    const auto first=value.find_first_not_of(" \t\r");
    if (first==value.npos) return {};
    return value.substr(first,value.find_last_not_of(" \t\r")-first+1);
}
std::string_view Take(std::string_view& line,char separator) {
    const auto at=line.find(separator);
    const auto item=Trim(line.substr(0,at));
    line=at==line.npos?std::string_view{}:line.substr(at+1);
    return item;
}
bool Integer(std::string_view value,int& output) {
    if (value.empty()) return false;
    const auto parsed=std::from_chars(value.data(),value.data()+value.size(),output);
    return parsed.ec==std::errc{} && parsed.ptr==value.data()+value.size();
}
bool Real(std::string_view value,double& output) {
    std::istringstream stream{std::string(value)};
    stream.imbue(std::locale::classic());
    stream>>std::noskipws>>output;
    return stream && stream.eof() && std::isfinite(output);
}
} // namespace

bool ParseOsuTiming(std::string_view text,OsuTiming& result,std::string& error) {
    const auto fail=[&](const char* reason){ error=reason; return false; };
    if (text.substr(0,3)=="\xef\xbb\xbf") text.remove_prefix(3);
    std::vector<std::pair<double,double>> points;
    OsuTiming parsed;
    std::string_view section;
    bool header=false;
    while (!text.empty()) {
        auto line=Take(text,'\n');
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
            section=line;
            continue;
        }
        if (section=="[General]") {
            const auto key=Take(line,':');
            if (key=="AudioFilename") parsed.audioFile=std::string(Trim(line));
            if (key=="PreviewTime") {
                int preview=0;
                if (Integer(Trim(line),preview))
                    parsed.previewMs=std::clamp(preview,0,kMaxSongPreviewStartMs);
            }
        } else if (section=="[TimingPoints]") {
            double at=0,beat=0;
            if (!Real(Take(line,','),at) || !Real(Take(line,','),beat))
                return fail("Invalid osu! timing point.");
            for (int i=0;i<4;++i) Take(line,',');
            int uninherited=beat>0;
            if (!line.empty() && (!Integer(Take(line,','),uninherited) ||
                (uninherited!=0 && uninherited!=1))) return fail("Invalid osu! timing flag.");
            if (!uninherited) continue;
            if (at < -3600000 || at > 86400000 || beat<=0 || points.size()>=65536)
                return fail("Unsupported osu! timing point.");
            points.emplace_back(at,beat);
        }
    }
    if (!header || parsed.audioFile.empty() || !core::utf8::Valid(parsed.audioFile) ||
        parsed.audioFile.find('\0')!=parsed.audioFile.npos) return fail("Missing or invalid AudioFilename.");
    std::stable_sort(points.begin(),points.end(),[](const auto& a,const auto& b){return a.first<b.first;});
    for (const auto& point:points) {
        const core::TempoMarker marker{static_cast<std::int64_t>(std::llround(point.first)),
                                      60000.0/point.second};
        if (!parsed.tempoMap.empty() && parsed.tempoMap.back().timeMs==marker.timeMs)
            parsed.tempoMap.back()=marker;
        else parsed.tempoMap.push_back(marker);
    }
    if (!core::ValidTempoMap(parsed.tempoMap,error)) return false;
    result=std::move(parsed);
    error.clear();
    return true;
}
} // namespace locus::app
