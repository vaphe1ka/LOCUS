#pragma once
#include "app/online_revision.h"
#include <vector>

namespace locus::app::online {
inline constexpr std::size_t CatalogPageSize=50;
inline constexpr std::size_t CatalogResponseLimit=1024*1024;
struct CatalogEntry {
    std::string revisionId, difficultyId, setId, title, artist, difficulty;
    double stars=0;
    int difficultyVersion=0, keyPresses=0;
    std::uint64_t audioDurationMs=0;
    bool ranked=false;
};
struct CatalogPage {
    std::vector<CatalogEntry> items;
    std::string next; // empty means end
};
std::optional<std::string> CatalogPath(std::string_view after={});
std::optional<CatalogPage> ParseCatalog(const net::HttpResult& response,std::string_view after={});
struct CatalogResult {
    FetchStatus status=FetchStatus::TransportFailed;
    std::optional<CatalogPage> page;
};
CatalogResult ReadCatalog(const net::HttpResult& response,std::string_view after);
}
