#pragma once
#include "app/online_revision.h"
#include <vector>

namespace locus::app::online {
inline constexpr std::size_t CatalogPageSize=50;
inline constexpr std::size_t CatalogResponseLimit=1024*1024;
inline constexpr std::size_t SetDetailResponseLimit=4*1024*1024;
inline constexpr int ThumbnailWidth=192,ThumbnailHeight=108;
inline constexpr std::size_t ThumbnailBytes=ThumbnailWidth*ThumbnailHeight*3;
enum class CatalogStatus { All, Ranked, Unranked };
enum class CatalogSort { Identity, StarsAscending, StarsDescending };
struct CatalogQuery {
    std::string text;
    CatalogStatus status=CatalogStatus::All;
    CatalogSort sort=CatalogSort::Identity;
    std::optional<double> minStars,maxStars;
    std::string detailSet; // nonempty: one complete current set, no filters or cursor
};
struct CatalogEntry {
    std::string revisionId, difficultyId, setId, title, artist, difficulty;
    double stars=0;
    int difficultyVersion=0, keyPresses=0;
    std::uint64_t audioDurationMs=0;
    bool ranked=false;
    std::string mapper,ownerId,ownerName;
    bool cached=false; // local presence only, never a server response field
    std::string authoringDifficultyId; // set detail only, stable authored identity
};
struct CatalogPage {
    std::vector<CatalogEntry> items;
    std::string next; // empty means end
    std::string publicationId; // detail only
    std::vector<std::string> tags;
    std::uint64_t archiveBytes=0;
    std::string thumbnailSha256,thumbnailRgb; // fixed verified raster; empty on unavailable
};
// Exact installed snapshot selected by the user. Never infer a server
// revision from title, ordering or authoring ID alone.
struct InstalledTarget {
    std::string originKey,setId,publicationId,authoringDifficultyId,gameplaySha256;
};
bool ValidInstalledTarget(const InstalledTarget& target);
const CatalogEntry* FindInstalledDifficulty(const CatalogPage& page,const InstalledTarget& target,
    bool exactPublication=true);
bool MatchesInstalledRevision(const Revision& revision,const InstalledTarget& target);
std::optional<std::string> CatalogPath(std::string_view after={},const CatalogQuery& query={});
std::optional<CatalogPage> ParseCatalog(const net::HttpResult& response,std::string_view after={},const CatalogQuery& query={});
// Match immutable local receipts against the exact visible server page.
// No catalog-wide disk scan; a set detail binds all siblings to one archive.
void AnnotateCachedCatalog(const std::filesystem::path& root,CatalogPage& page);
// Update an already visible page after successful (not discarded) download.
bool MarkCatalogDownloaded(CatalogPage& page,std::string_view revisionId);
std::optional<std::string> ThumbnailPath(const CatalogPage& page);
bool ReadThumbnail(CatalogPage& page,net::HttpResult response);
struct CatalogResult {
    FetchStatus status=FetchStatus::TransportFailed;
    std::optional<CatalogPage> page;
};
CatalogResult ReadCatalog(const net::HttpResult& response,std::string_view after,const CatalogQuery& query={});
}
