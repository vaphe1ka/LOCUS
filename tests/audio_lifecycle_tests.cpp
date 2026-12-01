#include "app/audio_device.h"
#include "app/audio_refill_worker.h"
#include "app/demo_transport.h"
#include "core/route.h"

#include "raylib.h"

#include <iostream>
#include <atomic>
#include <chrono>
#include <thread>

int main() {
    // Exercise the real refill scheduler without any graphics frame or
    // physical device. Suspension must drain an in-flight callback.
    {
        std::atomic<unsigned> calls{0};
        std::atomic_bool wrongThread{false};
        const auto owner=std::this_thread::get_id();
        locus::app::AudioRefillWorker worker([&]{
            if (std::this_thread::get_id()==owner) wrongThread.store(true);
            calls.fetch_add(1);
        });
        const auto await=[&](unsigned target) {
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
            while (calls.load()<target && std::chrono::steady_clock::now()<deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            return calls.load()>=target;
        };
        if (!worker.Start() || !await(3) || wrongThread.load()) {
            std::cerr<<"AUDIO_REFILL_FAIL no independent refill\n"; return 1;
        }
        worker.Suspend();
        const auto paused=calls.load();
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        if (worker.Running() || calls.load()!=paused ||
            !worker.Start() || !await(paused+2)) {
            std::cerr<<"AUDIO_REFILL_FAIL suspend/resume\n"; return 1;
        }
        worker.Shutdown();
        const auto stopped=calls.load();
        if (worker.Running() || !worker.Start() || !await(stopped+2)) {
            std::cerr<<"AUDIO_REFILL_FAIL reusable teardown\n"; return 1;
        }
        worker.Shutdown();
    }
    // CTest deliberately has no InitAudioDevice(): the demo transport is
    // not permitted to initialize, close, or claim a shared audio device.
    if (IsAudioDeviceReady()) {
        std::cerr << "AUDIO_LIFECYCLE_FAIL unexpected preinitialized device\n";
        return 1;
    }
    locus::app::AudioDevice device;
    locus::app::DemoTransport demo;
    if (device.Ready() || demo.Ready() ||
        demo.Initialize(locus::core::MakeDemoChart()) ||
        demo.Ready() || device.Ready() || IsAudioDeviceReady()) {
        std::cerr << "AUDIO_LIFECYCLE_FAIL transport initialized an absent device\n";
        return 1;
    }
    demo.Shutdown();
    demo.Shutdown();
    device.Shutdown();
    device.Shutdown();
    if (IsAudioDeviceReady()) {
        std::cerr << "AUDIO_LIFECYCLE_FAIL invalid shutdown closed someone else's device\n";
        return 1;
    }
    std::cout << "AUDIO_LIFECYCLE_PASS borrowed-transport=1 shutdown-idempotent=1\n";
    return 0;
}
