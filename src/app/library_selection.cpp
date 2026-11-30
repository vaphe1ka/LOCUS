#include "app/library_selection.h"
#include "core/unicode_search.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace locus::app {
namespace {
bool ContainsSearchKey(const std::string& normalized, const std::string& needle) {
    return normalized.find(needle) != std::string::npos;
}
void AppendSearchField(std::string& key, const std::string& field) {
    if (!key.empty()) key.push_back('\0');
    key += core::NormalizedSearchKey(field);
}
} // namespace

void LibrarySearchCache::Refresh(const SongLibrary& library) {
    if (source == &library && sourceRevision == library.Revision()) return;
    index.clear();
    index.reserve(library.Songs().size()+1);
    index.push_back({"built-in demo","locus",{}, {},{"original"}});
    for (const auto& song : library.Songs()) {
        auto& entry=index.emplace_back();
        entry.title=core::NormalizedSearchKey(song.title);
        entry.artist=core::NormalizedSearchKey(song.artist);
        entry.mapper=core::NormalizedSearchKey(song.mapper);
        for (const auto& tag : song.tags) AppendSearchField(entry.tags,tag);
        entry.chartTitles.reserve(song.charts.size());
        for (const auto& chart : song.charts)
            entry.chartTitles.push_back(core::NormalizedSearchKey(chart.metadata.title));
    }
    source=&library;
    sourceRevision=library.Revision();
    queryValid=false;
}

std::size_t LibrarySearchCache::Position(int song) const noexcept {
    return song>=0 && static_cast<std::size_t>(song)<matchPositions.size()
        ? matchPositions[static_cast<std::size_t>(song)] : matches.size();
}

const LibrarySearchMatch* LibrarySearchCache::Find(int song) const noexcept {
    const auto at=Position(song);
    return at<matches.size()?&matches[at]:nullptr;
}

const std::vector<LibrarySearchMatch>& LibrarySearchCache::Match(
        const SongLibrary& library,const std::string& text,const LibraryFilter& settings) {
    Refresh(library);
    if (queryValid && query==text && filter==settings) return matches;
    const auto needle=core::NormalizedSearchKey(text);
    if (queryValid && normalizedQuery==needle && filter==settings) {
        query=text;
        return matches;
    }
    const auto inRange=[&](double rating) {
        return (!settings.minimumDifficulty || rating>=*settings.minimumDifficulty) &&
               (!settings.maximumDifficulty || rating<=*settings.maximumDifficulty);
    };
    const auto& songs=library.Songs();
    const auto rating=[&](int song,int chart) {
        return song==0?DemoChartDifficulty().overall:
            songs[static_cast<std::size_t>(song-1)].charts[static_cast<std::size_t>(chart)].difficulty.overall;
    };
    const auto fieldMatch=[&](const SearchEntry& entry) {
        if (needle.empty()) return true;
        const auto contains=[&](const std::string& key){return ContainsSearchKey(key,needle);};
        switch (settings.field) {
        case LibrarySearchField::Title: return contains(entry.title);
        case LibrarySearchField::Artist: return contains(entry.artist);
        case LibrarySearchField::Mapper: return contains(entry.mapper);
        case LibrarySearchField::Tags: return contains(entry.tags);
        case LibrarySearchField::DifficultyName: return false;
        default: return contains(entry.title)||contains(entry.artist)||
                        contains(entry.mapper)||contains(entry.tags);
        }
    };
    std::vector<LibrarySearchMatch> next;
    next.reserve(index.size());
    std::size_t chartCount=0;
    for (std::size_t i=0;i<index.size();++i) {
        const auto& entry=index[i];
        const bool parentMatch=fieldMatch(entry);
        LibrarySearchMatch match;
        match.song=static_cast<int>(i);
        for (std::size_t chart=0;chart<entry.chartTitles.size();++chart) {
            if (!parentMatch &&
                !((settings.field==LibrarySearchField::All || settings.field==LibrarySearchField::DifficultyName) &&
                  ContainsSearchKey(entry.chartTitles[chart],needle))) continue;
            const double value=rating(match.song,static_cast<int>(chart));
            if (!inRange(value)) continue;
            match.charts.push_back(static_cast<int>(chart));
            match.highestDifficulty=std::max(match.highestDifficulty,value);
        }
        if (match.charts.empty()) continue;
        if (settings.sort==LibrarySort::Difficulty)
            std::stable_sort(match.charts.begin(),match.charts.end(),[&](int a,int b){
                return settings.descending?rating(match.song,a)>rating(match.song,b):
                                           rating(match.song,a)<rating(match.song,b);
            });
        chartCount+=match.charts.size();
        next.push_back(std::move(match));
    }
    const auto bpm=[&](int song){return song==0?120.0:songs[static_cast<std::size_t>(song-1)].bpm;};
    std::sort(next.begin(),next.end(),[&](const auto& a,const auto& b) {
        const auto& left=index[static_cast<std::size_t>(a.song)];
        const auto& right=index[static_cast<std::size_t>(b.song)];
        int order=0;
        const auto compare=[](const auto& x,const auto& y){return x<y?-1:y<x?1:0;};
        switch(settings.sort) {
        case LibrarySort::Artist: order=compare(left.artist,right.artist); break;
        case LibrarySort::Mapper: order=compare(left.mapper,right.mapper); break;
        case LibrarySort::Difficulty: order=compare(a.highestDifficulty,b.highestDifficulty); break;
        case LibrarySort::Bpm: order=compare(bpm(a.song),bpm(b.song)); break;
        default: order=compare(left.title,right.title); break;
        }
        if (order) return settings.descending?order>0:order<0;
        if (const int tie=compare(left.title,right.title);tie) return tie<0;
        return a.song<b.song;
    });
    matches.swap(next);
    matchPositions.assign(index.size(),matches.size());
    for (std::size_t i=0;i<matches.size();++i)
        matchPositions[static_cast<std::size_t>(matches[i].song)]=i;
    matchedChartCount=chartCount;
    query=text;
    normalizedQuery=needle;
    filter=settings;
    queryValid=true;
    ++matchGeneration;
    return matches;
}

std::size_t LibraryTreeCache::Find(int song,int chart) const noexcept {
    if (song<0 || static_cast<std::size_t>(song)>=parents.size()) return rows.size();
    if (chart<0) return parents[static_cast<std::size_t>(song)];
    if (song!=expandedSong || static_cast<std::size_t>(chart)>=children.size()) return rows.size();
    return children[static_cast<std::size_t>(chart)];
}

const std::vector<LibraryTreeEntry>& LibraryTreeRows(const SongLibrary& songs,
                                                     const SongSelectUi& ui) {
    auto& cache=ui.treeCache;
    const auto& matches=ui.searchCache.Match(songs,ui.search,ui.filter);
    if (cache.source==&songs && cache.sourceRevision==songs.Revision() &&
        cache.expandedSong==ui.selectedSong && cache.matchGeneration==ui.searchCache.matchGeneration)
        return cache.rows;
    std::vector<LibraryTreeEntry> entries;
    entries.reserve(matches.size()+20);
    cache.matchedCounts.assign(songs.Songs().size()+1,0);
    for (const auto& match : matches) {
        cache.matchedCounts[static_cast<std::size_t>(match.song)]=match.charts.size();
        entries.push_back({match.song,-1});
        if (match.song==ui.selectedSong)
            for (const int chart : match.charts) entries.push_back({match.song,chart});
    }
    cache.rows.swap(entries);
    cache.parents.assign(songs.Songs().size()+1,cache.rows.size());
    const auto count=ui.selectedSong==0?std::size_t{1}:
        ui.selectedSong>0 && static_cast<std::size_t>(ui.selectedSong)<=songs.Songs().size()
            ? songs.Songs()[static_cast<std::size_t>(ui.selectedSong-1)].charts.size():std::size_t{0};
    cache.children.assign(count,cache.rows.size());
    for (std::size_t i=0;i<cache.rows.size();++i) {
        const auto& row=cache.rows[i];
        if (row.chart<0) cache.parents[static_cast<std::size_t>(row.song)]=i;
        else cache.children[static_cast<std::size_t>(row.chart)]=i;
    }
    cache.source=&songs;
    cache.sourceRevision=songs.Revision();
    cache.expandedSong=ui.selectedSong;
    cache.matchGeneration=ui.searchCache.matchGeneration;
    ++cache.generation;
    return cache.rows;
}

std::size_t FindLibraryTreeRow(const std::vector<LibraryTreeEntry>& rows,
                               int song,int chart) noexcept {
    const auto found=std::find_if(rows.begin(),rows.end(),[&](const auto& row){
        return row.song==song && row.chart==chart;
    });
    return static_cast<std::size_t>(found-rows.begin());
}

void SongSelectUi::ReplaceResults(RunKey key,
                                  std::vector<RunResult> loaded,
                                  std::string gameplayRevision) {
    resultKey = std::move(key);
    resultGameplayRevision = std::move(gameplayRevision);
    results = std::move(loaded);
    ++resultsRevision;
}

void SongSelectUi::SelectSong(int index,const SongLibrary& songs) {
    selectedSong=std::clamp(index,0,static_cast<int>(songs.Songs().size()));
    selectedChart=0;
    treeChartFocused=true;
    searchCache.Match(songs,search,filter);
    if (const auto* match=searchCache.Find(selectedSong))
        selectedChart=match->charts.front();
}
void SongSelectUi::MoveSong(int delta,const SongLibrary& songs) {
    if (!delta) return;
    const auto& matches=searchCache.Match(songs,search,filter);
    if (matches.empty()) return;
    const auto at=searchCache.Position(selectedSong);
    const auto next=at==matches.size()?(delta>0?0:static_cast<long long>(matches.size())-1):
        std::clamp(static_cast<long long>(at)+delta,0LL,static_cast<long long>(matches.size())-1);
    if (at==static_cast<std::size_t>(next)) return;
    selectedSong=matches[static_cast<std::size_t>(next)].song;
    selectedChart=matches[static_cast<std::size_t>(next)].charts.front();
    treeChartFocused=true;
}
void SongSelectUi::SelectChart(int index,const SongLibrary& songs) {
    const auto* song=selectedSong>0 && selectedSong<=static_cast<int>(songs.Songs().size())
        ? &songs.Songs()[static_cast<std::size_t>(selectedSong-1)]:nullptr;
    const int count=song?static_cast<int>(song->charts.size()):1;
    selectedChart=std::clamp(index,0,std::max(0,count-1));
    treeChartFocused=true;
}
bool SongSelectUi::ReconcileFilteredSelection(const SongLibrary& songs) {
    const auto& matches=searchCache.Match(songs,search,filter);
    if (matches.empty()) return false;
    const auto* match=searchCache.Find(selectedSong);
    if (!match) {
        match=&matches.front();
        selectedSong=match->song;
        selectedChart=match->charts.front();
    }
    if (std::find(match->charts.begin(),match->charts.end(),selectedChart)==match->charts.end())
        selectedChart=match->charts.front();
    treeChartFocused=true;
    return true;
}
void SongSelectUi::MoveChart(int delta,const SongLibrary& songs) {
    if (!delta || !ReconcileFilteredSelection(songs)) return;
    const auto& charts=searchCache.Find(selectedSong)->charts;
    const auto at=std::find(charts.begin(),charts.end(),selectedChart);
    const auto next=std::clamp(static_cast<long long>(at-charts.begin())+delta,
                               0LL,static_cast<long long>(charts.size())-1);
    selectedChart=charts[static_cast<std::size_t>(next)];
}
void SongSelectUi::MoveTree(int delta,const SongLibrary& songs) {
    if (!delta) return;
    const auto& matches=searchCache.Match(songs,search,filter);
    if (matches.empty()) return;
    std::size_t pack=searchCache.Position(selectedSong);
    if (pack==matches.size()) {
        const auto& match=delta>0?matches.front():matches.back();
        selectedSong=match.song;
        selectedChart=delta>0?match.charts.front():match.charts.back();
        treeChartFocused=true;
        return;
    }
    const auto& charts=matches[pack].charts;
    const auto at=std::find(charts.begin(),charts.end(),selectedChart);
    long long position=at==charts.end()?(delta>0?-1:static_cast<long long>(charts.size())):
        static_cast<long long>(at-charts.begin());
    position+=delta;
    while (position<0 && pack>0) {
        --pack;
        position+=static_cast<long long>(matches[pack].charts.size());
    }
    while (position>=static_cast<long long>(matches[pack].charts.size()) && pack+1<matches.size()) {
        position-=static_cast<long long>(matches[pack].charts.size());
        ++pack;
    }
    const auto& match=matches[pack];
    position=std::clamp(position,0LL,static_cast<long long>(match.charts.size())-1);
    selectedSong=match.song;
    selectedChart=match.charts[static_cast<std::size_t>(position)];
    treeChartFocused=true;
}
const LibraryChart* SongSelectUi::Selected(const SongLibrary& songs) const {
    if (selectedSong <= 0 ||
        selectedSong > static_cast<int>(songs.Songs().size())) return nullptr;
    const auto& charts = songs.Songs()[static_cast<std::size_t>(selectedSong - 1)].charts;
    if (selectedChart < 0 ||
        selectedChart >= static_cast<int>(charts.size())) return nullptr;
    return &charts[static_cast<std::size_t>(selectedChart)];
}

void SongSelectUi::ToggleMod(core::PlayMod mod) noexcept {
    mods.Toggle(mod);
    if (mod==core::PlayMod::Random && core::HasMod(mods.flags,mod))
        mods.randomSeed=static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
}

const core::ChartDifficulty& DemoChartDifficulty() {
    static const auto rating = core::CalculateChartDifficulty(core::MakeDemoChart());
    return rating;
}

std::optional<core::ChartDifficulty> SongSelectUi::SelectedDifficulty(
        const SongLibrary& songs) const {
    const auto* selected = Selected(songs);
    auto& cache = rateDifficulty;
    const int rate = mods.RatePercent();
    const auto transforms=mods.flags & (core::ModBit(core::PlayMod::Mirror)|core::ModBit(core::PlayMod::Random));
    const auto seed=core::HasMod(transforms,core::PlayMod::Random)?mods.randomSeed:0;
    if (cache.source != &songs || cache.revision != songs.Revision() ||
        cache.song != selectedSong || cache.chart != selectedChart) {
        cache = {};
        cache.source = &songs;
        cache.revision = songs.Revision();
        cache.song = selectedSong;
        cache.chart = selectedChart;
    }
    if (rate == 100 && !transforms) {
        if (selected) return selected->difficulty;
        if (selectedSong != 0) return std::nullopt;
        return DemoChartDifficulty();
    }
    return EvaluateSelectedRateDifficulty(cache,selected,selectedSong==0,rate,transforms,seed);
}

std::optional<core::ChartDifficulty> EvaluateSelectedRateDifficulty(
    SelectedRateDifficultyCache& cache,const LibraryChart* selected,bool demo,
    int rate,core::ModFlags transforms,std::uint32_t seed) {
    if (cache.rate == rate && cache.transforms==transforms && cache.seed==seed) return cache.rating;
    cache.rate = rate;
    cache.transforms=transforms;
    cache.seed=seed;
    cache.rating.reset();
    if (!cache.attemptedLoad) {
        cache.attemptedLoad = true;
        core::LoadedChart payload;
        if (demo) {
            payload.route = core::MakeDemoChart();
            cache.payload = std::move(payload);
        } else if (selected) {
            std::string error;
            if (selected->CopyPayload(payload,error)) cache.payload = std::move(payload);
        }
    }
    if (cache.payload) {
        if (transforms) {
            const auto transformed=core::TransformModChart(cache.payload->route,transforms,seed);
            cache.rating=core::CalculateChartDifficulty(transformed,cache.payload->offsetSeconds,nullptr,0.0,rate/100.0);
        } else cache.rating=core::CalculateChartDifficulty(cache.payload->route,cache.payload->offsetSeconds,nullptr,0.0,rate/100.0);
    }
    return cache.rating;
}

LibrarySelectionBookmark CaptureLibrarySelection(
    const SongLibrary& library, const SongSelectUi& ui) {
    LibrarySelectionBookmark result;
    if (const auto* selected = ui.Selected(library)) {
        result.file = selected->file;
        result.difficultyId = selected->metadata.difficultyId;
        if (ui.selectedSong > 0 &&
            ui.selectedSong <= static_cast<int>(library.Songs().size()))
            result.songSetId = library.Songs()[
                static_cast<std::size_t>(ui.selectedSong - 1)].id;
    }
    result.song = ui.selectedSong;
    result.chart = ui.selectedChart;
    return result;
}

void RestoreLibrarySelection(SongLibrary& library, SongSelectUi& ui,
    const LibrarySelectionBookmark& bookmark, std::string notice,
    std::string& menuStatus) {
    int song = -1, chart = -1;
    // The durable chart identity survives a real filesystem rename. Match
    // that first; matching the old path is only a fallback for legacy drafts.
    if (!bookmark.songSetId.empty() && !bookmark.difficultyId.empty()) {
        for (std::size_t s = 0; s < library.Songs().size(); ++s) {
            const auto& set = library.Songs()[s];
            if (set.id != bookmark.songSetId) continue;
            for (std::size_t c = 0; c < set.charts.size(); ++c) {
                if (set.charts[c].metadata.difficultyId == bookmark.difficultyId) {
                    song = static_cast<int>(s);
                    chart = static_cast<int>(c);
                    break;
                }
            }
            break;
        }
    }
    if (song < 0 && !bookmark.file.empty())
        library.FindChart(bookmark.file, song, chart);
    if (song >= 0 && chart >= 0) {
        ui.SelectSong(song + 1, library);
        ui.SelectChart(chart, library);
    } else {
        ui.SelectSong(bookmark.song, library);
        ui.SelectChart(bookmark.chart, library);
    }
    ui.notice = std::move(notice);
    menuStatus = ui.notice;
}

} // namespace locus::app
