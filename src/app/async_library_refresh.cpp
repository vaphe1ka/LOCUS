#include "app/async_library_refresh.h"

#include <chrono>
#include <exception>
#include <filesystem>
#include <future>
#include <string>
#include <utility>

namespace locus::app {

bool AsyncLibraryRefresh::Start(const SongLibrary& current,
                                std::string& status) {
    const auto root = current.Root();
    const auto onlineParent=current.OnlineParent();
    const auto revision = current.Revision();
    const auto diskEpoch = current.DiskMutationEpoch();
    const auto ticket = requested_;
    auto stop = std::make_shared<std::atomic<bool>>(false);
    // The latest *displaced* published index is an independent copy of
    // the prior generation. Transfer ownership to the worker: only the
    // worker may read or mutate this instance while scanning.
    auto seed = std::move(reuseIndex_);
    try {
        worker_ = std::async(std::launch::async,
            [root, onlineParent, revision, diskEpoch, ticket, stop,
             seed = std::move(seed)]() mutable -> Outcome {
                Outcome result;
                result.launchedRevision = revision;
                result.launchedDiskEpoch = diskEpoch;
                result.ticket = ticket;
                result.index = seed && seed->Root() == root && seed->OnlineParent()==onlineParent
                    ? std::move(seed) : std::make_unique<SongLibrary>(root,onlineParent);
                try {
                    result.success = result.index->Refresh(
                        result.status, stop.get(),true);
                } catch (const std::exception& e) {
                    result.status = std::string("Scan failed: ") + e.what();
                } catch (...) {
                    result.status = "Unexpected library scan failure.";
                }
                return result;
            });
        cancellation_ = std::move(stop);
        status = "LIBRARY: SCANNING IN BACKGROUND";
        return true;
    } catch (const std::exception& e) {
        cancellation_.reset();
        status = std::string("Cannot start library scanner: ") + e.what();
        return false;
    }
}

bool AsyncLibraryRefresh::Request(const SongLibrary& current,
                                  std::string& status) {
    ++requested_;
    if (worker_.valid()) {
        if (cancellation_)
            cancellation_->store(true, std::memory_order_relaxed);
        status = "LIBRARY: NEWER RESCAN QUEUED";
        return true;
    }
    return Start(current, status);
}

bool AsyncLibraryRefresh::Ready() const {
    return worker_.valid() &&
           worker_.wait_for(std::chrono::seconds(0))==std::future_status::ready;
}

AsyncLibraryRefresh::PollState AsyncLibraryRefresh::Poll(
    SongLibrary& current, std::string& status) {
    if (!worker_.valid()) return PollState::Idle;
    if (!Ready()) return PollState::Pending;

    Outcome result;
    try {
        result = worker_.get();
    } catch (const std::exception& e) {
        status = std::string("Library scanner failed: ") + e.what();
        cancellation_.reset();
        return PollState::Failed;
    } catch (...) {
        status = "Unexpected library scanner failure.";
        cancellation_.reset();
        return PollState::Failed;
    }
    cancellation_.reset();
    if (result.ticket != requested_ ||
        result.launchedRevision != current.Revision() ||
        result.launchedDiskEpoch != current.DiskMutationEpoch()) {
        // A cancelled/non-published scan preserves its previous immutable
        // contents, so it can safely seed a newer scan without re-parsing.
        reuseIndex_ = std::move(result.index);
        if (result.ticket == requested_) ++requested_;
        return Start(current, status) ? PollState::Pending : PollState::Failed;
    }
    status = std::move(result.status);
    if (!result.success || !result.index) {
        // Non-destructive Refresh leaves the previous index intact even
        // when the filesystem traversal or its cancellation fails.
        reuseIndex_ = std::move(result.index);
        return PollState::Failed;
    }
    if (!current.PublishScannedIndex(std::move(*result.index))) {
        status = "Library root changed during background refresh.";
        return PollState::Failed;
    }
    // PublishScannedIndex swaps the two vectors. The worker's index now
    // owns the *previous* main-thread snapshot, which stays valid after
    // the UI moves to the new one. Reuse it for the next background scan.
    reuseIndex_ = std::move(result.index);
    return PollState::Published;
}

void AsyncLibraryRefresh::CancelAndJoin() noexcept {
    if (cancellation_)
        cancellation_->store(true, std::memory_order_relaxed);
    if (worker_.valid()) {
        try { (void)worker_.get(); }
        catch (...) {}
    }
    cancellation_.reset();
    reuseIndex_.reset();
}

} // namespace locus::app
