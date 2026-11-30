#pragma once
#include "app/song_library.h"

namespace locus::app::detail {
// Derived data, never a source of installed charts. Read/write on the scan
// worker; callers must fingerprint live chart files before reuse.
std::vector<LibrarySong> ReadLibraryCache(const std::filesystem::path& canonicalRoot) noexcept;
void WriteLibraryCache(const std::filesystem::path& canonicalRoot,
                       const std::vector<LibrarySong>& songs) noexcept;
} // namespace locus::app::detail
