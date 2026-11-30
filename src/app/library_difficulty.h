#pragma once

#include "app/library_selection.h"

#include <future>
#include <optional>

namespace locus::app {

// Only speed and physical route transforms affect the difficulty model.
// Audio pitch, visual and judgement variants do not change this key.
struct DifficultyModifiers {
    int rate=100;
    core::ModFlags transforms=0;
    std::uint32_t seed=0;
    static DifficultyModifiers From(const core::PlayMods& mods) noexcept;
    bool IsBase() const noexcept { return rate==100 && !transforms; }
    bool operator==(const DifficultyModifiers& other) const noexcept {
        return rate==other.rate && transforms==other.transforms && seed==other.seed;
    }
};

struct LibraryDifficultyKey {
    const SongLibrary* source=nullptr; // identity only; never dereferenced by worker
    std::uint64_t revision=0;
    int song=-1,chart=-1;
    DifficultyModifiers modifiers;
    bool SameChart(const LibraryDifficultyKey& other) const noexcept {
        return source==other.source && revision==other.revision &&
               song==other.song && chart==other.chart;
    }
    bool operator==(const LibraryDifficultyKey& other) const noexcept {
        return SameChart(other) && modifiers==other.modifiers;
    }
    bool operator!=(const LibraryDifficultyKey& other) const noexcept { return !(*this==other); }
};

// Headless, single-flight rating service. The caller drives Sync on its
// owner thread. The worker borrows no model or UI state and retains at most
// one chart payload. Obsolete results may seed a later job but never publish.
class LibraryDifficultyWorker final {
public:
    bool Sync(const SongLibrary& library,const SongSelectUi& ui,bool hasSelection);
    void ResetView() noexcept;
    const std::optional<core::ChartDifficulty>& Rating() const noexcept { return rating_; }
    bool Pending() const noexcept { return pending_; }

private:
    struct Cache {
        LibraryDifficultyKey key;
        bool attemptedLoad=false;
        std::optional<core::LoadedChart> payload;
        std::optional<core::ChartDifficulty> rating;
    };
    static void Evaluate(Cache& cache,const LibraryChart* selected,bool demo,
                         DifficultyModifiers modifiers);
    friend struct SongSelectUi;
    std::optional<LibraryDifficultyKey> desired_, completed_, running_;
    std::optional<core::ChartDifficulty> rating_;
    Cache cache_;
    std::future<Cache> worker_;
    bool pending_=false;
};

} // namespace locus::app
