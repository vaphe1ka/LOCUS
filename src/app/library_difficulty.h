#pragma once

#include "app/library_selection.h"

#include <atomic>
#include <future>
#include <memory>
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

// One background batch per committed modifier configuration. No work is
// scheduled while MODS is open. Superseded jobs stop between charts; only
// complete matching catalog/modifier results are published on the owner thread.
class LibraryDifficultyWorker final {
public:
    ~LibraryDifficultyWorker();
    bool Sync(const SongLibrary& library,SongSelectUi& ui);

private:
    struct Key {
        const SongLibrary* source=nullptr;
        std::uint64_t revision=0;
        DifficultyModifiers modifiers;
        bool operator==(const Key& other) const noexcept {
            return source==other.source && revision==other.revision && modifiers==other.modifiers;
        }
        bool operator!=(const Key& other) const noexcept { return !(*this==other); }
    };
    struct Outcome {
        std::vector<std::vector<std::optional<core::ChartDifficulty>>> values;
        std::size_t failed=0;
    };
    struct Cached { Key key; Outcome result; };
    // At most three retired successful publications, plus the active one.
    std::vector<Cached> cache_;
    void Retire(LibraryRatings& ratings);
    bool Restore(const Key& key,LibraryRatings& ratings);
    std::optional<Key> desired_,running_,published_;
    std::shared_ptr<std::atomic<bool>> cancel_;
    std::future<Outcome> worker_;
};

} // namespace locus::app
