#pragma once
#include "app/package_validation.h"
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

namespace locus::app {

// Content address, not a server-issued ID, proof of ownership or signature.
struct ContentDigest {
    std::uint64_t bytes=0;
    std::string sha256; // 64 lowercase hex characters
};
struct PublishedDifficultyContent {
    ContentDigest file;
    std::string gameplaySha256; // effective chart + exact audio bytes
};
struct PackageRevisionContent {
    ContentDigest manifest;
    ContentDigest audio;
    std::optional<ContentDigest> background;
    std::map<std::string,PublishedDifficultyContent> difficulties; // authoring IDs
};

// SHA-256 of a bounded caller-owned byte string.
std::string HashContentBytes(std::string_view bytes);

// Bounded streaming SHA-256 of an exclusively owned regular file.
bool HashContentFile(const std::filesystem::path& path,std::uint64_t limit,
                     ContentDigest& digest,std::string& error);

// Caller exclusively owns a private, immutable, extracted directory for
// the duration. No network, database, media decode or publication.
// Outputs remain unchanged on failure. Hashing is bounded and streaming.
// Optional effectivePackage contains the same validated chart objects used
// for hashing, with authoritative shared timing already applied.
bool DescribePackageRevision(const std::filesystem::path& folder,
                             PackageRevisionContent& revision,std::string& error,
                             ValidatedPackage* effectivePackage=nullptr);

} // namespace locus::app
