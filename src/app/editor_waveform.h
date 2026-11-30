#pragma once
#include "core/audio_waveform.h"
#include "app/pcm_decoder.h"
#include <memory>
#include <string>
#include <vector>

namespace locus::app {

// CPU-only decoder; the background job owns encoded bytes. Keep only the
// bounded PCM block and reduced envelope, not a decoded full-song Wave.
inline std::shared_ptr<const core::AudioWaveform> DecodeEditorWaveform(
    const std::vector<std::uint8_t>& bytes,const std::string& format) {
    if (bytes.empty() || format.empty()) return {};
    auto decoder=OpenPcmDecoder(std::string_view(
        reinterpret_cast<const char*>(bytes.data()),bytes.size()),core::DetectMusicFileType(format));
    if (!decoder) return {};
    auto waveform=core::AudioWaveform::BuildStreaming(decoder->SampleRate(),decoder->Channels(),
        [&](float* dst,std::size_t frames) { return decoder->ReadFrames(dst,frames); });
    if (waveform.Empty()) return {};
    return std::make_shared<const core::AudioWaveform>(std::move(waveform));
}
} // namespace locus::app
