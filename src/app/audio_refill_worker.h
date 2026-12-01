#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <iostream>
#include <mutex>
#include <thread>
#include <utility>

namespace locus::app {

// Owner-thread lifecycle, one bounded refill at a time. A loaded stream
// starts its worker lazily and parks it during pause/stop. No per-frame
// locking or thread creation, and no work on the hardware callback thread.
// Suspend/Shutdown drain an in-flight refill before decoder mutation or
// destruction. The callback must not call any worker lifecycle method.
class AudioRefillWorker {
public:
    explicit AudioRefillWorker(std::function<void()> refill)
        :refill_(std::move(refill)) {}
    AudioRefillWorker(const AudioRefillWorker&)=delete;
    AudioRefillWorker& operator=(const AudioRefillWorker&)=delete;
    ~AudioRefillWorker() { Shutdown(); }

    bool Start() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!thread_.joinable()) {
            shutdown_=false;
            try { thread_=std::thread([this] { Run(); }); }
            catch (...) {
                std::cerr<<"AUDIO_REFILL_THREAD_UNAVAILABLE / frame fallback\n";
                return false;
            }
        }
        active_=true;
        running_.store(true,std::memory_order_release);
        wake_.notify_one();
        return true;
    }
    void Suspend() noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        active_=false;
        running_.store(false,std::memory_order_release);
        wake_.notify_one();
    }
    void Shutdown() noexcept {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            shutdown_=true;
            active_=false;
            running_.store(false,std::memory_order_release);
            wake_.notify_one();
        }
        if (thread_.joinable()) thread_.join();
    }
    bool Running() const noexcept { return running_.load(std::memory_order_acquire); }
private:
    void Run() noexcept {
        std::unique_lock<std::mutex> lock(mutex_);
        while (!shutdown_) {
            wake_.wait(lock,[this]{return shutdown_ || active_;});
            if (shutdown_) break;
            try { refill_(); }
            catch (...) {
                active_=false;
                running_.store(false,std::memory_order_release);
                std::cerr<<"AUDIO_REFILL_FAILED / frame fallback\n";
                continue;
            }
            // Wake well before a typical 2048-frame audio block expires.
            // Driver scheduling and actual underruns require physical tests.
            wake_.wait_for(lock,std::chrono::milliseconds(2),
                [this]{return shutdown_ || !active_;});
        }
    }
    std::function<void()> refill_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::thread thread_;
    std::atomic_bool running_{false};
    bool active_=false,shutdown_=false;
};

} // namespace locus::app
