#include "app/song_library_cache.h"
#include "app/atomic_text_file.h"
#include "app/chart_file_fingerprint.h"
#include "core/utf8.h"
#include <nlohmann/json.hpp>
#include <array>
#include <cmath>
#include <fstream>
#include <string>
#include <utility>

namespace locus::app::detail {
namespace {
namespace fs=std::filesystem;
using Json=nlohmann::json;
// Bump on chart parsing/gameplay revision, diagnostic formulas or cache schema changes.
// v3 refreshes READ after swapping 45/90-degree weights; V7 stars are unchanged.
constexpr int kCacheVersion=3;
constexpr std::size_t kMaxCacheBytes=32U*1024U*1024U;
constexpr std::size_t kMaxCachedCharts=100000;
constexpr const wchar_t* kFilename=L".locus-index";
constexpr std::array<double core::ChartDifficulty::*,11> metrics{{
    &core::ChartDifficulty::overall,&core::ChartDifficulty::speed,
    &core::ChartDifficulty::fingerStrain,&core::ChartDifficulty::rhythm,
    &core::ChartDifficulty::coordination,&core::ChartDifficulty::reading,
    &core::ChartDifficulty::stamina,&core::ChartDifficulty::peak,
    &core::ChartDifficulty::notesPerSecondPeak,&core::ChartDifficulty::keysPerSecondPeak,
    &core::ChartDifficulty::activeSeconds
}};
bool RelativePath(const fs::path& root,const std::string& value,fs::path& result) {
    if (value.empty() || value.size()>32768 || !core::ValidChartAudioPath(value)) return false;
    result=root/fs::u8path(value);
    return true;
}
bool ReadChart(const fs::path& root,const Json& item,const std::string& setId,LibraryChart& chart) {
    if (!item.is_array() || item.size()!=11 ||
        !item[4].is_number_unsigned() || !item[6].is_number_unsigned() ||
        !item[7].is_number_integer() || !item[8].is_number_unsigned() ||
        !item[9].is_number_unsigned() || !item[10].is_array() ||
        item[10].size()!=metrics.size()) return false;
    if (!RelativePath(root,item[0].get<std::string>(),chart.file) ||
        !RelativePath(root,item[1].get<std::string>(),chart.audioFile)) return false;
    chart.metadata.title=item[2].get<std::string>();
    chart.metadata.difficultyId=item[3].get<std::string>();
    const auto notes=item[4].get<std::uint64_t>();
    chart.gameplayRevision=item[5].get<std::string>();
    chart.indexedFileSize=item[6].get<std::uint64_t>();
    const auto time=item[7].get<std::int64_t>();
    chart.indexedContentFingerprint=item[8].get<std::uint64_t>();
    const auto keys=item[9].get<std::uint64_t>();
    if (!core::utf8::ValidName(chart.metadata.title,100,1024) ||
        !core::ValidDifficultyId(chart.metadata.difficultyId) ||
        !core::ValidDifficultyId(chart.gameplayRevision) || notes>65536 ||
        keys<notes || keys>2*notes || !chart.indexedFileSize ||
        chart.indexedFileSize>kMaxChartFileBytes) return false;
    using Duration=fs::file_time_type::duration;
    chart.indexedWriteTime=fs::file_time_type(Duration(time));
    chart.metadata.noteCount=static_cast<std::size_t>(notes);
    chart.difficulty.notes=chart.metadata.noteCount;
    chart.difficulty.keyPresses=static_cast<std::size_t>(keys);
    for (std::size_t i=0;i<metrics.size();++i) {
        if (!item[10][i].is_number()) return false;
        const double value=item[10][i].get<double>();
        if (!std::isfinite(value) || value<0) return false;
        chart.difficulty.*metrics[i]=value;
    }
    chart.songSetId=setId;
    chart.indexedFingerprintValid=true;
    return true;
}
} // namespace

std::vector<LibrarySong> ReadLibraryCache(const fs::path& root) noexcept {
    try {
        const auto path=root/kFilename;
        std::error_code ec;
        const auto bytes=fs::file_size(path,ec);
        if (ec || !bytes || bytes>kMaxCacheBytes) return {};
        std::ifstream input(path,std::ios::binary);
        std::string data(static_cast<std::size_t>(bytes),'\0');
        if (!input.read(data.data(),static_cast<std::streamsize>(data.size()))) return {};
        const auto newline=data.find('\n');
        if (newline==std::string::npos || newline>20) return {};
        const std::string_view payload(data.data()+newline+1,data.size()-newline-1);
        // Detect accidental corruption; this is not authentication.
        if (data.substr(0,newline)!=std::to_string(ChartContentFingerprint(payload))) return {};
        const auto doc=Json::parse(payload.begin(),payload.end());
        if (doc.at("version")!=kCacheVersion ||
            doc.at("difficultyVersion")!=core::kChartDifficultyVersion ||
            !doc.at("sets").is_array()) return {};
        std::vector<LibrarySong> songs;
        std::size_t count=0;
        for (const auto& group:doc.at("sets")) {
            LibrarySong song;
            song.id=group.at("id").get<std::string>();
            const auto& timing=group.at("tempo");
            const auto& charts=group.at("charts");
            if (song.id.empty() || song.id.size()>1024 || !timing.is_array() ||
                timing.empty() || timing.size()>256 || !charts.is_array() ||
                charts.size()>kMaxCachedCharts-count) return {};
            for (const auto& marker:timing) {
                if (!marker.is_array() || marker.size()!=2 || !marker[0].is_number_integer() ||
                    !marker[1].is_number()) return {};
                song.tempoMap.push_back({marker[0].get<std::int64_t>(),marker[1].get<double>()});
            }
            std::string error;
            if (!core::ValidTempoMap(song.tempoMap,error)) return {};
            song.charts.reserve(charts.size());
            for (const auto& entry:charts) {
                LibraryChart chart;
                if (!ReadChart(root,entry,song.id,chart)) return {};
                song.charts.push_back(std::move(chart));
            }
            count+=charts.size();
            if (!song.charts.empty()) songs.push_back(std::move(song));
        }
        return songs;
    } catch (...) { return {}; }
}

void WriteLibraryCache(const fs::path& root,const std::vector<LibrarySong>& songs) noexcept {
    try {
        auto groups=Json::array();
        std::size_t count=0;
        for (const auto& song:songs) {
            if (song.charts.size()>kMaxCachedCharts-count) return;
            count+=song.charts.size();
            auto tempo=Json::array(),charts=Json::array();
            for (const auto& marker:song.tempoMap)
                tempo.push_back({marker.timeMs,marker.bpm});
            for (const auto& chart:song.charts) {
                if (!chart.HasPayload() || chart.difficulty.notes!=chart.metadata.noteCount ||
                    chart.difficulty.keyPresses<chart.difficulty.notes ||
                    chart.difficulty.keyPresses>2*chart.difficulty.notes) continue;
                const auto file=chart.file.lexically_relative(root).generic_u8string();
                const auto audio=chart.audioFile.lexically_relative(root).generic_u8string();
                if (!core::ValidChartAudioPath(file) || !core::ValidChartAudioPath(audio)) continue;
                auto rating=Json::array();
                for (const auto metric:metrics) rating.push_back(chart.difficulty.*metric);
                charts.push_back(Json::array({file,audio,chart.metadata.title,chart.metadata.difficultyId,
                    chart.metadata.noteCount,chart.gameplayRevision,chart.indexedFileSize,
                    chart.indexedWriteTime.time_since_epoch().count(),chart.indexedContentFingerprint,
                    chart.difficulty.keyPresses,std::move(rating)}));
            }
            if (!charts.empty()) groups.push_back({{"id",song.id},{"tempo",std::move(tempo)},
                                                   {"charts",std::move(charts)}});
        }
        auto data=Json{{"version",kCacheVersion},{"difficultyVersion",core::kChartDifficultyVersion},
                       {"sets",std::move(groups)}}.dump();
        if (data.size()>kMaxCacheBytes-32) return;
        data.insert(0,std::to_string(ChartContentFingerprint(data))+"\n");
        std::string error;
        (void)AtomicReplaceTextFile(root/kFilename,data,error);
    } catch (...) { /* Derived cache is optional. */ }
}
} // namespace locus::app::detail
