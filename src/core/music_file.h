#pragma once

#include <string_view>

namespace locus::core {

enum class MusicFileType { Wav, Mp3, Ogg, Unsupported };

// Extension matching is ASCII case-insensitive in both UTF-8 manifest
// paths and native Windows Unicode paths. Ogg means Vorbis, not Opus.
MusicFileType DetectMusicFileType(std::wstring_view path) noexcept;
MusicFileType DetectMusicFileType(std::string_view path) noexcept;
const char* MusicFileExtension(MusicFileType type) noexcept;

} // namespace locus::core
