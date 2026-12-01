#pragma once
#include "app/pcm_decoder.h"
#include <memory>
#include <string>

namespace locus::app {
struct EncodedMusicSource;

// Single-owner CPU decoder, prepared without an audio device. The encoded
// bytes are retained, but no full-song decoded PCM exists. Destruction order
// is significant: the borrowed source outlives its codec.
struct PreparedPitchAudio {
    std::shared_ptr<const EncodedMusicSource> source;
    std::unique_ptr<PcmDecoder> decoder;
    double prepareMilliseconds=0.0;
};
std::unique_ptr<PreparedPitchAudio> PreparePitchAudio(
    std::shared_ptr<const EncodedMusicSource> source,std::string& error);
} // namespace locus::app
