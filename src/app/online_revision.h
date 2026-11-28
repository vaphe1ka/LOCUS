#pragma once
#include "app/https_transport.h"
#include "app/publication_revision.h"
#include <optional>

namespace locus::app::online {
inline constexpr std::size_t DescriptorLimit = 8192;
struct Revision {
    std::string revisionId, difficultyId, setId, publicationId, authoringDifficultyId;
    std::string gameplaySha256, manifestSha256, chartSha256, audioSha256;
    net::DownloadIdentity archive;
    std::uint64_t audioDurationMs = 0;
    int difficultyVersion = 0;
};
bool ValidRevision(const Revision& revision);
std::optional<std::string> PackagePath(std::string_view revisionId);
std::optional<Revision> ParseRevision(const net::HttpResult& response, std::string_view expectedId);

// A store root is exclusively controlled by the application, separate from
// Songs and scoped to one trusted API origin. All paths passed by callers
// are trusted local paths, never names obtained from HTTP. No UI-thread I/O.
// Store original archives once per digest and immutable revision receipts.
// Failure may leave an unreferenced complete archive, never a new receipt
// pointing at a partially written archive in normal execution. The caller
// retains its downloaded file; archive may be empty if already cached.
// A power-loss or filesystem failure is detected by revalidation on open.
bool InstallRevision(const std::filesystem::path& root, const Revision& revision,
                     const std::filesystem::path& archive, std::string& error);

// Materialize into an exclusively owned, empty directory outside the store
// and Songs. Caller cleans it even on failure. Revalidates archive identity
// and effective gameplay identity; does not decode audio or authorize play.
bool MaterializeRevision(const std::filesystem::path& root, std::string_view revisionId,
                         const std::filesystem::path& stage, Revision& revision,
                         ValidatedPackage& package, std::string& error);
}
