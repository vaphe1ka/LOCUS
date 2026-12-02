#pragma once
#include "core/music_file.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>

namespace locus::app {

// CPU-only, sequential native-rate interleaved float PCM. Each instance has
// its own codec state. Encoded bytes are borrowed and must outlive the decoder;
// neither the audio device nor any graphics dependency participates.
class PcmDecoder {
public:
    virtual ~PcmDecoder() = default;
    virtual unsigned SampleRate() const noexcept = 0;
    virtual unsigned Channels() const noexcept = 0;
    // May scan compressed data. Call on a preparation worker before reading.
    virtual std::uint64_t TotalFrames() noexcept = 0;
    // Caller supplies room for frames * Channels() floats.
    // Returns actual frames read (zero at EOF), never samples or bytes.
    virtual std::size_t ReadFrames(float* destination,std::size_t frames) noexcept = 0;
    virtual bool SeekFrame(std::uint64_t frame) noexcept = 0;
    // Optional bounded index for codecs without cheap random access. CPU
    // preparation may call this once on a worker; waveform reads do not.
    virtual void PrepareSeeking() {}
};
std::unique_ptr<PcmDecoder> OpenPcmDecoder(std::string_view encoded,core::MusicFileType format);

} // namespace locus::app
