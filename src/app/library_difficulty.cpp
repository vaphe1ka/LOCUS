#include "app/library_difficulty.h"
#include "app/song_library_internal.h"
#include "app/online_revision.h"
#include "app/song_set_manifest.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace locus::app {

DifficultyModifiers DifficultyModifiers::From(const core::PlayMods& mods) noexcept {
    // Reflection permutes the four keys and preserves every diagnostic.
    const auto flags=mods.flags & core::ModBit(core::PlayMod::Random);
    return {mods.RatePercent(),flags,
        core::HasMod(flags,core::PlayMod::Random)?mods.randomSeed:0};
}

namespace {
std::optional<core::ChartDifficulty> RatePayload(const core::LoadedChart& payload,DifficultyModifiers modifiers) {
    const auto calculate=[&](const core::Chart& route) {
        return core::CalculateChartDifficulty(route,payload.offsetSeconds,nullptr,0.0,modifiers.rate/100.0);
    };
    auto rating=modifiers.transforms?
        calculate(core::TransformModChart(payload.route,modifiers.transforms,modifiers.seed)):calculate(payload.route);
    return std::isfinite(rating.overall)?std::optional<core::ChartDifficulty>(rating):std::nullopt;
}
std::optional<core::ChartDifficulty> Calculate(const LibraryChart* selected,bool demo,
                                               DifficultyModifiers modifiers,
                                               const SongSetManifest* manifest=nullptr) {
    core::LoadedChart payload;
    if (demo) payload.route=core::MakeDemoChart();
    else {
        std::string error;
        if (!selected) return std::nullopt;
        const bool loaded=manifest?detail::MaterializeIndexedChart(*selected,*manifest,payload,error)
                                  :selected->CopyPayload(payload,error);
        if (!loaded) return std::nullopt;
    }
    return RatePayload(payload,modifiers);
}
}

std::optional<core::ChartDifficulty> SongSelectUi::SelectedDifficulty(const SongLibrary& songs) const {
    const auto modifiers=DifficultyModifiers::From(mods);
    if (modifiers.IsBase()) {
        if (const auto* chart=Selected(songs)) return chart->difficulty;
        return selectedSong==0?std::optional<core::ChartDifficulty>(DemoChartDifficulty()):std::nullopt;
    }
    return Calculate(Selected(songs),selectedSong==0,modifiers);
}

LibraryDifficultyWorker::~LibraryDifficultyWorker() {
    // Destruction may join, but never drain an entire obsolete catalog.
    if (cancel_) cancel_->store(true,std::memory_order_relaxed);
}

void LibraryDifficultyWorker::Retire(LibraryRatings& ratings) {
    if (!published_ || !ratings.modified || ratings.failed || ratings.values.empty()) return;
    try {
        if (cache_.size()==3) cache_.erase(cache_.begin());
        cache_.reserve(3); // Allocate before moving the currently displayed matrix.
        cache_.push_back({*published_,{std::move(ratings.values),0}});
    } catch (...) { /* A cache miss is harmless; rating publication is authoritative. */ }
}

bool LibraryDifficultyWorker::Restore(const Key& key,LibraryRatings& ratings) {
    const auto found=std::find_if(cache_.begin(),cache_.end(),[&](const auto& entry) {
        return entry.key==key;
    });
    if (found==cache_.end()) return false;
    auto values=std::move(found->result.values);
    cache_.erase(found);
    Retire(ratings);
    ratings.values=std::move(values);
    ratings.failed=0;
    ratings.modified=true;
    ratings.pending=false;
    published_=key;
    ++ratings.generation;
    return true;
}

bool LibraryDifficultyWorker::Sync(const SongLibrary& library,SongSelectUi& ui) {
    if (ui.modsOpen) return false;
    const auto modifiers=DifficultyModifiers::From(ui.mods);
    const Key key{&library,library.Revision(),modifiers};
    bool changed=desired_!=key || ui.ratings.source!=&library ||
        ui.ratings.catalogRevision!=library.Revision();
    if (changed) {
        desired_=key;
        if (cancel_) cancel_->store(true,std::memory_order_relaxed);
        // Keep the last complete publication while a new batch runs.
        // Its sort/filter order remains stable until a complete replacement
        // arrives. Never retain indices across a catalog revision.
        const bool sameCatalog=ui.ratings.source==&library &&
            ui.ratings.catalogRevision==library.Revision();
        if (!sameCatalog) {
            cache_.clear();
            published_.reset();
        } else if (modifiers.IsBase()) {
            Retire(ui.ratings);
            published_.reset();
        }
        if (!sameCatalog || modifiers.IsBase()) {
            ui.ratings.values.clear();
            ui.ratings.modified=false;
            ui.ratings.failed=0;
            ++ui.ratings.generation;
        }
        ui.ratings.source=&library;
        ui.ratings.catalogRevision=library.Revision();
        ui.ratings.pending=!modifiers.IsBase();
        if (!modifiers.IsBase()) {
            if (published_==key) ui.ratings.pending=false;
            else Restore(key,ui.ratings);
        }
    }
    if (worker_.valid() && worker_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        Outcome outcome;
        try { outcome=worker_.get(); }
        catch (...) { outcome.failed=library.ChartCount()+1; }
        const bool valid=running_==desired_ && cancel_ && !cancel_->load(std::memory_order_relaxed);
        running_.reset();
        cancel_.reset();
        if (valid && !modifiers.IsBase()) {
            Retire(ui.ratings);
            ui.ratings.values=std::move(outcome.values);
            ui.ratings.failed=outcome.failed;
            ui.ratings.modified=true;
            ui.ratings.pending=false;
            published_=key;
            ++ui.ratings.generation;
            return true;
        }
    }
    if (modifiers.IsBase() || published_==key || worker_.valid()) return changed;
    // Copy only compact catalog chart records. Payloads are loaded one by
    // one on the worker; memory usage is independent of total note count.
    try {
        std::vector<std::vector<LibraryChart>> records;
        records.reserve(library.Songs().size());
        for (const auto& song:library.Songs()) records.push_back(song.charts);
        auto stop=std::make_shared<std::atomic<bool>>(false);
        running_=key;
        cancel_=stop;
        worker_=std::async(std::launch::async,[records=std::move(records),stop,modifiers]() {
            Outcome outcome;
            outcome.values.resize(records.size()+1);
            const auto add=[&](auto& values,const LibraryChart* chart,bool demo,
                               const SongSetManifest* manifest=nullptr) {
                try { values.push_back(Calculate(chart,demo,modifiers,manifest)); }
                catch (...) { values.push_back(std::nullopt); }
                if (!values.back()) ++outcome.failed;
            };
            if (stop->load(std::memory_order_relaxed)) return outcome;
            add(outcome.values[0],nullptr,true);
            for (std::size_t i=0;i<records.size();++i) {
                auto& values=outcome.values[i+1];
                if (stop->load(std::memory_order_relaxed)) return outcome;
                const auto& charts=records[i];
                values.reserve(charts.size());
                if (charts.empty()) continue;
                if(charts.front().installed){
                    // One verified extraction for the complete immutable pack.
                    std::map<std::string,core::LoadedChart> payloads;
                    std::string error;
                    const auto& ref=*charts.front().installed;
                    if(!online::ReadInstalledCharts(ref.root,ref.representativeRevision,payloads,error,stop.get())){
                        values.resize(charts.size());outcome.failed+=charts.size();continue;
                    }
                    for(const auto& chart:charts){
                        if(stop->load(std::memory_order_relaxed))return outcome;
                        const auto found=payloads.find(chart.metadata.difficultyId);
                        try{
                            values.push_back(found!=payloads.end()&&chart.MatchesInstalledPayload(found->second)?
                                RatePayload(found->second,modifiers):std::nullopt);
                        }catch(...){values.push_back(std::nullopt);}
                        if(!values.back())++outcome.failed;
                    }
                    continue;
                }
                // The scanner groups by parent directory. Load the authoritative
                // manifest once, but retain each chart's independent fingerprint
                // and gameplay revision checks in MaterializeIndexedChart.
                SongSetManifest manifest;
                std::string error;
                if (!LoadSongSetManifest(charts.front().file.parent_path()/L"set.locus.json",manifest,error)) {
                    values.resize(charts.size());
                    outcome.failed+=charts.size();
                    continue;
                }
                for (const auto& chart:charts) {
                    if (stop->load(std::memory_order_relaxed)) return outcome;
                    add(values,&chart,false,&manifest);
                }
            }
            return outcome;
        });
    } catch (...) {
        running_.reset();
        cancel_.reset();
        Retire(ui.ratings);
        published_=key;
        ui.ratings.pending=false;
        ui.ratings.modified=true;
        ui.ratings.values.clear();
        ui.ratings.failed=library.ChartCount()+1;
        ++ui.ratings.generation;
        return true;
    }
    return changed;
}

} // namespace locus::app
