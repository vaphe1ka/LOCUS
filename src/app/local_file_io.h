#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace locus::app {

// Windows-only implementation; the header exposes no Win32 types.
// The audio decoder lives in a separate compilation unit.
// If unchangedCandidate is provided, a successful exact match returns an
// empty output instead of allocating a second copy of the nonempty file.
// The candidate must not alias bytes.
bool ReadLocalFileBytes(const std::wstring& path,
                        std::vector<std::uint8_t>& bytes,
                        std::string& error,
                        std::size_t maxBytes = 256U * 1024U * 1024U,
                        const std::atomic<bool>* cancelled=nullptr,
                        const std::vector<std::uint8_t>* unchangedCandidate=nullptr);
std::string DisplayLocalFileName(const std::wstring& path);

} // namespace locus::app
