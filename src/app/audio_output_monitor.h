#pragma once

#include <memory>
#include <cstdint>
#include <optional>
#include <string>

namespace locus::app {

struct AudioOutputEndpoint {
    std::string id;   // Stable OS identity, never the friendly device name.
    std::string name;
    // Counts native default-device transitions, even if a fast A -> B -> A
    // returns to the same endpoint before the worker can sample it.
    std::uint64_t defaultChanges=0;
};

// Watches the system's default playback endpoint without invoking OS audio
// discovery on the UI/game thread. Consumers take only the newest snapshot.
class AudioOutputMonitor {
public:
    AudioOutputMonitor();
    ~AudioOutputMonitor();
    AudioOutputMonitor(const AudioOutputMonitor&)=delete;
    AudioOutputMonitor& operator=(const AudioOutputMonitor&)=delete;
    std::optional<AudioOutputEndpoint> TakeChange();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace locus::app
