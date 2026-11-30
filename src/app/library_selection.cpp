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
    metadata.clear(); titles.clear(); artists.clear(); mappers.clear(); tags.clear();
    chartTitles.clear();
    const auto count=library.Songs().size();
    metadata.reserve(count); titles.reserve(count); artists.reserve(count);
    mappers.reserve(count); tags.reserve(count); chartTitles.reserve(count);
    for (const auto& song : library.Songs()) {
        titles.push_back(core::NormalizedSearchKey(song.title));
        artists.push_back(core::NormalizedSearchKey(song.artist));
        mappers.push_back(core::NormalizedSearchKey(song.mapper));
        std::string tagKey;
        for (const auto& tag : song.tags) AppendSearchField(tagKey,tag);
        tags.push_back(std::move(tagKey));
        std::string key=titles.back();
        AppendSearchField(key,song.artist);
        AppendSearchField(key,song.mapper);
        for (const auto& tag : song.tags) AppendSearchField(key,tag);
        metadata.push_back(std::move(key));
        auto& names=chartTitles.emplace_back();
        names.reserve(song.charts.size());
        for (const auto& chart : song.charts)
            names.push_back(core::NormalizedSearchKey(chart.metadata.title));
    }
    source=&library;
    sourceRevision=library.Revision();
    queryValid=false;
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
    std::vector<LibrarySearchMatch> next;
    next.reserve(songs.size()+1);
    const auto add=[&](int song, bool parentMatch, const auto& names, const auto& rating) {
        LibrarySearchMatch match;
        match.song=song;
        for (std::size_t i=0;i<names.size();++i) {
            const double value=rating(i);
            if ((parentMatch ||
                 ((settings.field==LibrarySearchField::All || settings.field==LibrarySearchField::DifficultyName) &&
                  ContainsSearchKey(names[i],needle))) && inRange(value)) {
                match.charts.push_back(static_cast<int>(i));
                match.highestDifficulty=std::max(match.highestDifficulty,value);
            }
        }
        if (settings.sort==LibrarySort::Difficulty)
            std::stable_sort(match.charts.begin(),match.charts.end(),[&](int a,int b){
                return settings.descending?rating(a)>rating(b):rating(a)<rating(b);
            });
        if (!match.charts.empty()) next.push_back(std::move(match));
    };
    static const std::vector<std::string> demoNames{core::NormalizedSearchKey("ORIGINAL")};
    const auto fieldMatch=[&](std::size_t i) {
        if (needle.empty()) return true;
        switch (settings.field) {
        case LibrarySearchField::Title: return ContainsSearchKey(titles[i],needle);
        case LibrarySearchField::Artist: return ContainsSearchKey(artists[i],needle);
        case LibrarySearchField::Mapper: return ContainsSearchKey(mappers[i],needle);
        case LibrarySearchField::Tags: return ContainsSearchKey(tags[i],needle);
        case LibrarySearchField::DifficultyName: return false;
        default: return ContainsSearchKey(metadata[i],needle);
        }
    };
    const bool demoMatch=needle.empty() ||
        ((settings.field==LibrarySearchField::All || settings.field==LibrarySearchField::Title) &&
         ContainsSearchKey("built-in demo",needle)) ||
        ((settings.field==LibrarySearchField::All || settings.field==LibrarySearchField::Artist) &&
         ContainsSearchKey("locus",needle));
    add(0,demoMatch,demoNames,[](std::size_t){return DemoChartDifficulty().overall;});
    for (std::size_t i=0;i<songs.size();++i)
        add(static_cast<int>(i)+1,fieldMatch(i),chartTitles[i],
            [&](std::size_t chart){return songs[i].charts[chart].difficulty.overall;});
    const auto titleKey=[&](int song)->const std::string& {
        static const std::string demo="built-in demo";
        return song==0?demo:titles[static_cast<std::size_t>(song-1)];
    };
    const auto textKey=[&](int song,const std::vector<std::string>& keys)->const std::string& {
        static const std::string empty;
        return song==0?empty:keys[static_cast<std::size_t>(song-1)];
    };
    const auto bpm=[&](int song){return song==0?120.0:songs[static_cast<std::size_t>(song-1)].bpm;};
    std::sort(next.begin(),next.end(),[&](const auto& a,const auto& b) {
        int order=0;
        const auto compare=[](const auto& x,const auto& y){return x<y?-1:y<x?1:0;};
        switch(settings.sort) {
        case LibrarySort::Artist: order=compare(textKey(a.song,artists),textKey(b.song,artists)); break;
        case LibrarySort::Mapper: order=compare(textKey(a.song,mappers),textKey(b.song,mappers)); break;
        case LibrarySort::Difficulty: order=compare(a.highestDifficulty,b.highestDifficulty); break;
        case LibrarySort::Bpm: order=compare(bpm(a.song),bpm(b.song)); break;
        default: order=compare(titleKey(a.song),titleKey(b.song)); break;
        }
        if (order) return settings.descending?order>0:order<0;
        if (const int tie=compare(titleKey(a.song),titleKey(b.song));tie) return tie<0;
        return a.song<b.song;
    });
    matches.swap(next);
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
    const auto& rows=LibraryTreeRows(songs,*this);
    const auto parent=treeCache.Find(selectedSong,-1);
    if (parent<rows.size() && parent+1<rows.size() && rows[parent+1].song==selectedSong)
        selectedChart=rows[parent+1].chart;
}
void SongSelectUi::MoveSong(int delta,const SongLibrary& songs) {
    if (!delta) return;
    const auto& matches=searchCache.Match(songs,search,filter);
    if (matches.empty()) return;
    const auto at=std::find_if(matches.begin(),matches.end(),[&](const auto& match){
        return match.song==selectedSong;
    });
    const auto next=at==matches.end()?(delta>0?0:static_cast<int>(matches.size())-1):
        std::clamp(static_cast<int>(at-matches.begin())+delta,0,static_cast<int>(matches.size())-1);
    SelectSong(matches[static_cast<std::size_t>(next)].song,songs);
}
void SongSelectUi::SelectChart(int index,const SongLibrary& songs) {
    const auto* song=selectedSong>0 && selectedSong<=static_cast<int>(songs.Songs().size())
        ? &songs.Songs()[static_cast<std::size_t>(selectedSong-1)]:nullptr;
    const int count=song?static_cast<int>(song->charts.size()):1;
    selectedChart=std::clamp(index,0,std::max(0,count-1));
    treeChartFocused=true;
}
bool SongSelectUi::ReconcileFilteredSelection(const SongLibrary& songs) {
    const auto& rows=LibraryTreeRows(songs,*this);
    if (rows.empty()) return false;
    if (treeCache.Find(selectedSong,selectedChart)>=rows.size()) {
        const auto parent=treeCache.Find(selectedSong,-1);
        SelectSong(parent<rows.size()?selectedSong:rows.front().song,songs);
    }
    treeChartFocused=true;
    return true;
}
void SongSelectUi::MoveChart(int delta,const SongLibrary& songs) {
    if (!delta || !ReconcileFilteredSelection(songs)) return;
    const auto& rows=LibraryTreeRows(songs,*this);
    const auto current=treeCache.Find(selectedSong,selectedChart);
    const int next=std::clamp(static_cast<int>(current)+delta,0,static_cast<int>(rows.size())-1);
    if (rows[static_cast<std::size_t>(next)].song==selectedSong &&
        rows[static_cast<std::size_t>(next)].chart>=0)
        SelectChart(rows[static_cast<std::size_t>(next)].chart,songs);
}
void SongSelectUi::MoveTree(int delta,const SongLibrary& songs) {
    if (!delta) return;
    const auto& initial=LibraryTreeRows(songs,*this);
    if (initial.empty()) return;
    if (treeCache.Find(selectedSong,selectedChart)>=initial.size()) {
        SelectSong(delta>0?initial.front().song:initial.back().song,songs);
        return;
    }
    const int step=delta>0?1:-1;
    for (int i=0;i!=delta;i+=step) {
        const auto& rows=LibraryTreeRows(songs,*this);
        const auto current=treeCache.Find(selectedSong,selectedChart);
        int next=static_cast<int>(current)+step;
        if (next>=0 && next<static_cast<int>(rows.size()) &&
            rows[static_cast<std::size_t>(next)].song==selectedSong &&
            rows[static_cast<std::size_t>(next)].chart<0) next+=step;
        if (next<0 || next>=static_cast<int>(rows.size())) break;
        const auto target=rows[static_cast<std::size_t>(next)];
        if (target.song!=selectedSong) SelectSong(target.song,songs);
        else if (target.chart>=0) SelectChart(target.chart,songs);
    }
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
