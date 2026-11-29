#pragma once
#include "core/tempo_map.h"
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace locus::app {
struct SongSetManifest {
    std::string id;
    std::string title;
    std::string artist;
    std::string mapper; // Authorship credit for the whole Song Set.
    std::vector<std::string> tags; // Set-wide, not chart metadata.
    std::string audioFile;
    int previewStartMs = 0; // Song menu playback only; not chart timing.
    std::optional<double> bpm; // Authoritative Song Set tempo.
    std::optional<int> offsetMs; // First tempo-map marker.
    std::vector<core::TempoMarker> tempoMap; // Authoritative shared timing.
    std::string backgroundFile; // Optional flat PNG/JPEG filename.
};
inline constexpr int kMaxSongPreviewStartMs = 3600000;

// Metadata limits count Unicode scalar values independently from bytes.
// Match the title/artist limits in the server inspection contract.
inline constexpr std::size_t kMaxSongMetadataCharacters=256;
inline constexpr std::size_t kMaxSongMetadataBytes=4*kMaxSongMetadataCharacters;
inline constexpr std::size_t kMaxSongSetTags=64;
inline constexpr std::size_t kMaxSongTagCharacters=64;
inline constexpr std::size_t kMaxSongTagBytes=4*kMaxSongTagCharacters;
inline constexpr std::size_t kMaxSongTagEditorCharacters=kMaxSongSetTags*(kMaxSongTagCharacters+2);
// Optional UTF-8 pack metadata, shared by all difficulties.
bool ValidSongSetMapper(const std::string& mapper) noexcept;
bool ValidSongSetTags(const std::vector<std::string>& tags);
// Shared presentation codec for the space-separated editor field.
// The persisted manifest remains a UTF-8 array; existing tags are not rewritten.
std::string FormatSongSetTags(const std::vector<std::string>& tags);
std::vector<std::string> ParseSongSetTags(std::string_view text);

inline constexpr std::size_t kMaxSongSetManifestBytes = 64U*1024U;
bool LoadSongSetManifest(const std::filesystem::path& path,
                         SongSetManifest& manifest, std::string& error);
bool EncodeSongSetManifest(const SongSetManifest& manifest,
                           std::string& encoded, std::string& error);
} // namespace locus::app
