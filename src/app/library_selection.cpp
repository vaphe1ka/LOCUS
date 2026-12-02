#include "app/library_selection.h"
#include "core/unicode_search.h"
#include "core/chart_revision.h"

#include <algorithm>
#include <chrono>
#include <string_view>
#include <utility>
#include <random>

namespace locus::app {
namespace {
bool ContainsSearchKey(std::string_view normalized,std::string_view needle) {
    return normalized.find(needle)!=std::string_view::npos;
}
// NFKC maps Unicode spaces (including full-width) to ASCII spaces.
// Treat whitespace as AND between independent partial-match terms.
std::vector<std::string_view> SearchTerms(std::string_view key) {
    std::vector<std::string_view> terms;
    while (!key.empty()) {
        const auto first=key.find_first_not_of(" \t\r\n\f\v");
        if (first==std::string_view::npos) break;
        key.remove_prefix(first);
        const auto end=key.find_first_of(" \t\r\n\f\v");
        terms.push_back(key.substr(0,end));
        if (end==std::string_view::npos) break;
        key.remove_prefix(end);
    }
    return terms;
}
void AppendSearchField(std::string& key, const std::string& field) {
    if (!key.empty()) key.push_back('\0');
    key += core::NormalizedSearchKey(field);
}
} // namespace

const core::ChartDifficulty* LibraryRatings::Find(const SongLibrary& library,int song,int chart) const {
    if (song<0 || chart<0) return nullptr;
    if (source==&library && catalogRevision==library.Revision() && modified) {
        if (static_cast<std::size_t>(song)>=values.size() ||
            static_cast<std::size_t>(chart)>=values[static_cast<std::size_t>(song)].size()) return nullptr;
        const auto& value=values[static_cast<std::size_t>(song)][static_cast<std::size_t>(chart)];
        return value?&*value:nullptr;
    }
    // Use the indexed base rating when no compatible publication exists.
    if (song==0) return chart==0?&DemoChartDifficulty():nullptr;
    if (static_cast<std::size_t>(song)>library.Songs().size()) return nullptr;
    const auto& charts=library.Songs()[static_cast<std::size_t>(song-1)].charts;
    return static_cast<std::size_t>(chart)<charts.size()?&charts[static_cast<std::size_t>(chart)].difficulty:nullptr;
}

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

std::size_t LibrarySearchCache::ChartPosition(int song,int chart) const noexcept {
    if (song<0 || chart<0 || static_cast<std::size_t>(song)>=chartPositions.size() ||
        static_cast<std::size_t>(chart)>=chartPositions[static_cast<std::size_t>(song)].size())
        return orderedCharts.size();
    return chartPositions[static_cast<std::size_t>(song)][static_cast<std::size_t>(chart)];
}

const LibrarySearchMatch* LibrarySearchCache::Find(int song) const noexcept {
    const auto at=Position(song);
    return at<matches.size()?&matches[at]:nullptr;
}

const std::vector<LibrarySearchMatch>& LibrarySearchCache::Match(
        const SongLibrary& library,const std::string& text,const LibraryFilter& settings,const LibraryRatings* ratings) {
    Refresh(library);
    const auto revision=ratings?ratings->generation:0;
    if (queryValid && query==text && filter==settings && ratingGeneration==revision) return matches;
    const auto needle=core::NormalizedSearchKey(text);
    if (queryValid && normalizedQuery==needle && filter==settings && ratingGeneration==revision) {
        query=text;
        return matches;
    }
    const auto inRange=[&](const std::optional<double>& rating) {
        if (!rating) return !settings.minimumDifficulty && !settings.maximumDifficulty;
        return (!settings.minimumDifficulty || *rating>=*settings.minimumDifficulty) &&
               (!settings.maximumDifficulty || *rating<=*settings.maximumDifficulty);
    };
    const auto& songs=library.Songs();
    const auto rating=[&](int song,int chart)->std::optional<double> {
        if (ratings) {
            if (const auto* value=ratings->Find(library,song,chart)) return value->overall;
            return std::nullopt;
        }
        return song==0?DemoChartDifficulty().overall:
            songs[static_cast<std::size_t>(song-1)].charts[static_cast<std::size_t>(chart)].difficulty.overall;
    };
    const auto terms=SearchTerms(needle);
    const auto sharedContains=[](const SearchEntry& entry,std::string_view term) {
        return ContainsSearchKey(entry.title,term) || ContainsSearchKey(entry.artist,term) ||
            ContainsSearchKey(entry.mapper,term) || ContainsSearchKey(entry.tags,term);
    };
    std::vector<LibrarySearchMatch> next;
    next.reserve(index.size());
    std::size_t chartCount=0;
    std::vector<std::string_view> remaining;
    remaining.reserve(terms.size());
    for (std::size_t i=0;i<index.size();++i) {
        const auto& entry=index[i];
        // A shared metadata hit applies to every difficulty. Remaining
        // terms must match the SAME chart, never unrelated siblings.
        remaining.clear();
        for (const auto term:terms)
            if (!sharedContains(entry,term)) remaining.push_back(term);
        LibrarySearchMatch match;
        match.song=static_cast<int>(i);
        for (std::size_t chart=0;chart<entry.chartTitles.size();++chart) {
            if (!std::all_of(remaining.begin(),remaining.end(),[&](std::string_view term) {
                    return ContainsSearchKey(entry.chartTitles[chart],term);
                })) continue;
            const auto value=rating(match.song,static_cast<int>(chart));
            if (!inRange(value)) continue;
            match.charts.push_back(static_cast<int>(chart));
        }
        if (match.charts.empty()) continue;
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
    orderedCharts.clear();
    orderedCharts.reserve(chartCount);
    for (const auto& match:matches)
        for (const int chart:match.charts) orderedCharts.push_back({match.song,chart});
    if (settings.Flat()) {
        const auto compare=[](const auto& x,const auto& y){return x<y?-1:y<x?1:0;};
        std::sort(orderedCharts.begin(),orderedCharts.end(),[&](const auto& a,const auto& b) {
            const auto& left=index[static_cast<std::size_t>(a.song)];
            const auto& right=index[static_cast<std::size_t>(b.song)];
            const auto& leftName=left.chartTitles[static_cast<std::size_t>(a.chart)];
            const auto& rightName=right.chartTitles[static_cast<std::size_t>(b.chart)];
            int order=0;
            switch(settings.sort) {
            case LibrarySort::Difficulty: {
                const auto x=rating(a.song,a.chart),y=rating(b.song,b.chart);
                if (x.has_value()!=y.has_value()) return x.has_value(); // unknown last in either direction
                order=compare(x,y);
                break;
            }
            case LibrarySort::DifficultyName: order=compare(leftName,rightName); break;
            case LibrarySort::Artist: order=compare(left.artist,right.artist); break;
            case LibrarySort::Mapper: order=compare(left.mapper,right.mapper); break;
            case LibrarySort::Bpm: order=compare(bpm(a.song),bpm(b.song)); break;
            default: order=compare(left.title,right.title); break;
            }
            if (order) return settings.descending?order>0:order<0;
            if (const int tie=compare(left.title,right.title);tie) return tie<0;
            if (const int tie=compare(leftName,rightName);tie) return tie<0;
            return std::tie(a.song,a.chart)<std::tie(b.song,b.chart);
        });
    }
    chartPositions.resize(index.size());
    for (std::size_t i=0;i<index.size();++i)
        chartPositions[i].assign(index[i].chartTitles.size(),orderedCharts.size());
    for (std::size_t i=0;i<orderedCharts.size();++i) {
        const auto& row=orderedCharts[i];
        chartPositions[static_cast<std::size_t>(row.song)][static_cast<std::size_t>(row.chart)]=i;
    }
    matchedChartCount=chartCount;
    query=text;
    normalizedQuery=needle;
    filter=settings;
    ratingGeneration=revision;
    queryValid=true;
    ++matchGeneration;
    return matches;
}

std::size_t LibraryTreeCache::Find(int song,int chart) const noexcept {
    if (song<0 || static_cast<std::size_t>(song)>=parents.size()) return rows.size();
    if (chart<0) return parents[static_cast<std::size_t>(song)];
    if (flat) {
        const auto& positions=flatPositions[static_cast<std::size_t>(song)];
        return static_cast<std::size_t>(chart)<positions.size()?positions[static_cast<std::size_t>(chart)]:rows.size();
    }
    if (song!=expandedSong || static_cast<std::size_t>(chart)>=children.size()) return rows.size();
    return children[static_cast<std::size_t>(chart)];
}

const std::vector<LibraryTreeEntry>& LibraryTreeRows(const SongLibrary& songs,
                                                     const SongSelectUi& ui) {
    auto& cache=ui.treeCache;
    const auto& matches=ui.searchCache.Match(songs,ui.search,ui.filter,&ui.ratings);
    if (cache.source==&songs && cache.sourceRevision==songs.Revision() &&
        (cache.flat || cache.expandedSong==ui.selectedSong) && cache.matchGeneration==ui.searchCache.matchGeneration)
        return cache.rows;
    cache.flat=ui.filter.Flat();
    std::vector<LibraryTreeEntry> entries;
    entries.reserve(cache.flat?ui.searchCache.orderedCharts.size():matches.size()+20);
    cache.matchedCounts.assign(songs.Songs().size()+1,0);
    for (const auto& match : matches) {
        cache.matchedCounts[static_cast<std::size_t>(match.song)]=match.charts.size();
        if (cache.flat) continue;
        entries.push_back({match.song,-1});
        if (match.song==ui.selectedSong)
            for (const int chart : match.charts) entries.push_back({match.song,chart});
    }
    if (cache.flat) entries=ui.searchCache.orderedCharts;
    cache.rows.swap(entries);
    if (cache.flat) cache.flatPositions=ui.searchCache.chartPositions;
    else cache.flatPositions.clear();
    cache.parents.assign(songs.Songs().size()+1,cache.rows.size());
    const auto count=ui.selectedSong==0?std::size_t{1}:
        ui.selectedSong>0 && static_cast<std::size_t>(ui.selectedSong)<=songs.Songs().size()
            ? songs.Songs()[static_cast<std::size_t>(ui.selectedSong-1)].charts.size():std::size_t{0};
    cache.children.assign(count,cache.rows.size());
    for (std::size_t i=0;i<cache.rows.size();++i) {
        const auto& row=cache.rows[i];
        if (row.chart<0) cache.parents[static_cast<std::size_t>(row.song)]=i;
        else if (!cache.flat) cache.children[static_cast<std::size_t>(row.chart)]=i;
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
    searchCache.Match(songs,search,filter,&ratings);
    if (const auto* match=searchCache.Find(selectedSong))
        selectedChart=match->charts.front();
}
void SongSelectUi::MoveSong(int delta,const SongLibrary& songs) {
    if (!delta) return;
    const auto& matches=searchCache.Match(songs,search,filter,&ratings);
    if (matches.empty()) return;
    const auto at=searchCache.Position(selectedSong);
    const auto next=at==matches.size()?(delta>0?0:static_cast<long long>(matches.size())-1):
        std::clamp(static_cast<long long>(at)+delta,0LL,static_cast<long long>(matches.size())-1);
    if (at==static_cast<std::size_t>(next)) return;
    selectedSong=matches[static_cast<std::size_t>(next)].song;
    selectedChart=matches[static_cast<std::size_t>(next)].charts.front();
}
void SongSelectUi::SelectChart(int index,const SongLibrary& songs) {
    const auto* song=selectedSong>0 && selectedSong<=static_cast<int>(songs.Songs().size())
        ? &songs.Songs()[static_cast<std::size_t>(selectedSong-1)]:nullptr;
    const int count=song?static_cast<int>(song->charts.size()):1;
    selectedChart=std::clamp(index,0,std::max(0,count-1));
}
bool SongSelectUi::ReconcileFilteredSelection(const SongLibrary& songs) {
    const auto& matches=searchCache.Match(songs,search,filter,&ratings);
    if (matches.empty()) return false;
    if (searchCache.ChartPosition(selectedSong,selectedChart)<searchCache.orderedCharts.size())
        return true;
    if (!filter.Flat())
        if (const auto* match=searchCache.Find(selectedSong)) {
            selectedChart=match->charts.front();
            return true;
        }
    const auto first=searchCache.orderedCharts.front();
    selectedSong=first.song;
    selectedChart=first.chart;
    return true;
}
void SongSelectUi::MoveChart(int delta,const SongLibrary& songs) {
    if (!delta || !ReconcileFilteredSelection(songs)) return;
    if (filter.Flat()) { MoveTree(delta,songs); return; }
    const auto& charts=searchCache.Find(selectedSong)->charts;
    const auto at=std::find(charts.begin(),charts.end(),selectedChart);
    const auto next=std::clamp(static_cast<long long>(at-charts.begin())+delta,
                               0LL,static_cast<long long>(charts.size())-1);
    selectedChart=charts[static_cast<std::size_t>(next)];
}
void SongSelectUi::MoveTree(int delta,const SongLibrary& songs) {
    if (!delta) return;
    searchCache.Match(songs,search,filter,&ratings);
    const auto& ordered=searchCache.orderedCharts;
    if (ordered.empty()) return;
    const auto at=searchCache.ChartPosition(selectedSong,selectedChart);
    const auto next=at==ordered.size()?(delta>0?0LL:static_cast<long long>(ordered.size())-1):
        std::clamp(static_cast<long long>(at)+delta,0LL,static_cast<long long>(ordered.size())-1);
    const auto target=ordered[static_cast<std::size_t>(next)];
    selectedSong=target.song;
    selectedChart=target.chart;
}
bool SongSelectUi::HasFilteredSelection(const SongLibrary& songs) const {
    searchCache.Match(songs,search,filter,&ratings);
    return searchCache.ChartPosition(selectedSong,selectedChart)<searchCache.orderedCharts.size();
}

LibraryChartIdentity ChartIdentity(const SongLibrary& library,int song,int chart) {
    if (song<0 || chart<0) return {};
    if (song==0) return chart==0?LibraryChartIdentity{"builtin-demo",
        "00000000000000000000000000000001",DemoGameplayRevision()}:LibraryChartIdentity{};
    if (static_cast<std::size_t>(song)>library.Songs().size()) return {};
    const auto& set=library.Songs()[static_cast<std::size_t>(song-1)];
    if (static_cast<std::size_t>(chart)>=set.charts.size()) return {};
    const auto& difficulty=set.charts[static_cast<std::size_t>(chart)];
    return {set.id,difficulty.metadata.difficultyId,difficulty.gameplayRevision};
}

LibraryChartIdentity SongSelectUi::VisibleIdentity(const SongLibrary& songs) const {
    return HasFilteredSelection(songs)?ChartIdentity(songs,selectedSong,selectedChart):LibraryChartIdentity{};
}

RunKey SongSelectUi::VisibleRunKey(const SongLibrary& songs) const {
    return VisibleIdentity(songs).Key();
}

bool SongSelectUi::HistoryMatchesSelection(const SongLibrary& songs) const {
    const auto identity=VisibleIdentity(songs);
    return !identity.Empty() && identity.Matches(resultKey) &&
           identity.revision==std::string_view(resultGameplayRevision);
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

core::ResultRank SongSelectUi::BestRank(const SongLibrary& library,int song,int chart) const {
    if (!bestRanks) return core::ResultRank::None;
    const auto identity=ChartIdentity(library,song,chart);
    return identity.Empty()?core::ResultRank::None:
        bestRanks->Find(identity.set,identity.chart,identity.revision);
}

bool SelectStartupSong(const SongLibrary& library,SongSelectUi& ui,std::uint32_t seed) {
    if (ui.selectedSong!=0 || !ui.search.empty() || library.Songs().empty()) return false;
    std::mt19937 random(seed);
    std::vector<int> playable;
    for(std::size_t i=0;i<library.Songs().size();++i)
        if(!library.Songs()[i].installed)playable.push_back(static_cast<int>(i+1));
    if(playable.empty())return false;
    const auto index=std::uniform_int_distribution<std::size_t>(0,playable.size()-1)(random);
    ui.SelectSong(playable[index],library);
    return true;
}

const LibrarySong* SelectedMenuSong(const SongLibrary& library,
        const SongSelectUi& ui,bool requireVisible) {
    if (ui.selectedSong<=0 || static_cast<std::size_t>(ui.selectedSong)>library.Songs().size() ||
        (requireVisible && !ui.HasFilteredSelection(library))) return nullptr;
    const auto& selected=library.Songs()[static_cast<std::size_t>(ui.selectedSong-1)];
    return selected.installed?nullptr:&selected;
}

const std::string& DemoGameplayRevision() {
    static const auto revision=[] {
        core::LoadedChart chart;
        chart.route=core::MakeDemoChart();
        return core::ChartGameplayRevision(chart);
    }();
    return revision;
}

const core::ChartDifficulty& DemoChartDifficulty() {
    static const auto rating = core::CalculateChartDifficulty(core::MakeDemoChart());
    return rating;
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
    if (!bookmark.songSetId.empty() && !bookmark.difficultyId.empty())
        library.FindChartById(bookmark.songSetId,bookmark.difficultyId,song,chart);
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
