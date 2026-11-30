#include "app/library_difficulty.h"

#include <chrono>
#include <cmath>
#include <utility>

namespace locus::app {

DifficultyModifiers DifficultyModifiers::From(const core::PlayMods& mods) noexcept {
    const auto flags=mods.flags & (core::ModBit(core::PlayMod::Mirror)|core::ModBit(core::PlayMod::Random));
    return {mods.RatePercent(),flags,
        core::HasMod(flags,core::PlayMod::Random)?mods.randomSeed:0};
}

namespace {
std::optional<core::ChartDifficulty> Calculate(const LibraryChart* selected,bool demo,
                                               DifficultyModifiers modifiers) {
    core::LoadedChart payload;
    if (demo) payload.route=core::MakeDemoChart();
    else {
        std::string error;
        if (!selected || !selected->CopyPayload(payload,error)) return std::nullopt;
    }
    const auto calculate=[&](const core::Chart& route) {
        return core::CalculateChartDifficulty(route,payload.offsetSeconds,nullptr,0.0,modifiers.rate/100.0);
    };
    auto rating=modifiers.transforms?
        calculate(core::TransformModChart(payload.route,modifiers.transforms,modifiers.seed)):calculate(payload.route);
    return std::isfinite(rating.overall)?std::optional<core::ChartDifficulty>(rating):std::nullopt;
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
        if (!sameCatalog || modifiers.IsBase()) {
            ui.ratings.values.clear();
            ui.ratings.modified=false;
            ui.ratings.failed=0;
            ++ui.ratings.generation;
        }
        ui.ratings.source=&library;
        ui.ratings.catalogRevision=library.Revision();
        ui.ratings.pending=!modifiers.IsBase();
        published_.reset();
    }
    if (worker_.valid() && worker_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        Outcome outcome;
        try { outcome=worker_.get(); }
        catch (...) { outcome.failed=library.ChartCount()+1; }
        const bool valid=running_==desired_ && cancel_ && !cancel_->load(std::memory_order_relaxed);
        running_.reset();
        cancel_.reset();
        if (valid && !modifiers.IsBase()) {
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
            const auto add=[&](auto& values,const LibraryChart* chart,bool demo) {
                try { values.push_back(Calculate(chart,demo,modifiers)); }
                catch (...) { values.push_back(std::nullopt); }
                if (!values.back()) ++outcome.failed;
            };
            if (stop->load(std::memory_order_relaxed)) return outcome;
            add(outcome.values[0],nullptr,true);
            for (std::size_t i=0;i<records.size();++i) {
                auto& values=outcome.values[i+1];
                values.reserve(records[i].size());
                for (const auto& chart:records[i]) {
                    if (stop->load(std::memory_order_relaxed)) return outcome;
                    add(values,&chart,false);
                }
            }
            return outcome;
        });
    } catch (...) {
        running_.reset();
        cancel_.reset();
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
