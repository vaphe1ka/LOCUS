#include "app/library_difficulty.h"

#include <chrono>
#include <utility>

namespace locus::app {

DifficultyModifiers DifficultyModifiers::From(const core::PlayMods& mods) noexcept {
    const auto flags=mods.flags & (core::ModBit(core::PlayMod::Mirror)|core::ModBit(core::PlayMod::Random));
    return {mods.RatePercent(),flags,
        core::HasMod(flags,core::PlayMod::Random)?mods.randomSeed:0};
}

namespace {
std::optional<core::ChartDifficulty> BaseRating(const SongLibrary& library,const SongSelectUi& ui) {
    if (const auto* chart=ui.Selected(library)) return chart->difficulty;
    if (ui.selectedSong==0) return DemoChartDifficulty();
    return std::nullopt;
}
}

void LibraryDifficultyWorker::Evaluate(Cache& cache,const LibraryChart* selected,
                                       bool demo,DifficultyModifiers modifiers) {
    if (cache.attemptedLoad && cache.key.modifiers==modifiers) return;
    cache.key.modifiers=modifiers;
    cache.rating.reset();
    if (!cache.attemptedLoad) {
        cache.attemptedLoad=true;
        core::LoadedChart payload;
        if (demo) {
            payload.route=core::MakeDemoChart();
            cache.payload=std::move(payload);
        } else if (selected) {
            std::string error;
            if (selected->CopyPayload(payload,error)) cache.payload=std::move(payload);
        }
    }
    if (!cache.payload) return;
    const auto& payload=*cache.payload;
    const auto calculate=[&](const core::Chart& route) {
        return core::CalculateChartDifficulty(route,payload.offsetSeconds,nullptr,0.0,modifiers.rate/100.0);
    };
    if (modifiers.transforms)
        cache.rating=calculate(core::TransformModChart(payload.route,modifiers.transforms,modifiers.seed));
    else cache.rating=calculate(payload.route);
}

std::optional<core::ChartDifficulty> SongSelectUi::SelectedDifficulty(const SongLibrary& songs) const {
    const auto modifiers=DifficultyModifiers::From(mods);
    if (modifiers.IsBase()) return BaseRating(songs,*this);
    LibraryDifficultyWorker::Cache cache;
    LibraryDifficultyWorker::Evaluate(cache,Selected(songs),selectedSong==0,modifiers);
    return cache.rating;
}

void LibraryDifficultyWorker::ResetView() noexcept {
    desired_.reset();
    rating_.reset();
    pending_=false;
}

bool LibraryDifficultyWorker::Sync(const SongLibrary& library,const SongSelectUi& ui,bool hasSelection) {
    const auto modifiers=DifficultyModifiers::From(ui.mods);
    std::optional<LibraryDifficultyKey> desired;
    if (hasSelection)
        desired=LibraryDifficultyKey{&library,library.Revision(),ui.selectedSong,ui.selectedChart,modifiers};
    bool changed=desired!=desired_;
    if (changed) {
        desired_=desired;
        rating_.reset();
        pending_=false;
    }
    if (worker_.valid() &&
        worker_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        try {
            cache_=worker_.get();
        } catch (...) {
            cache_={};
        }
        completed_=running_;
        running_.reset();
    }
    if (!desired) return changed;
    if (modifiers.IsBase()) {
        if (changed) rating_=BaseRating(library,ui);
        return changed;
    }
    if (completed_==desired) {
        if (changed || pending_) {
            rating_=cache_.rating;
            pending_=false;
            return true;
        }
        return false;
    }
    if (!pending_) { pending_=true; changed=true; }
    if (worker_.valid()) return changed;
    if (!cache_.key.SameChart(*desired)) {
        cache_={};
        // Copy chart identity, not the requested modifiers: Evaluate owns
        // the cached calculation key and invalidates it when rate changes.
        cache_.key.source=desired->source;
        cache_.key.revision=desired->revision;
        cache_.key.song=desired->song;
        cache_.key.chart=desired->chart;
    }
    try {
        std::optional<LibraryChart> compact;
        if (!cache_.attemptedLoad)
            if (const auto* chart=ui.Selected(library)) compact=*chart;
        const bool demo=ui.selectedSong==0;
        running_=desired;
        completed_.reset();
        worker_=std::async(std::launch::async,
            [cache=std::move(cache_),compact=std::move(compact),demo,modifiers]() mutable {
                Evaluate(cache,compact?&*compact:nullptr,demo,modifiers);
                return std::move(cache);
            });
        cache_={};
    } catch (...) {
        cache_={};
        completed_=desired;
        running_.reset();
        pending_=false;
        rating_.reset();
        return true;
    }
    return changed;
}

} // namespace locus::app
