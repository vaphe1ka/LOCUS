#include "app/online_catalog.h"
#include "core/strict_json.h"
#include "core/utf8.h"
#include <cmath>

namespace locus::app::online {
namespace {
using Json=nlohmann::json;
bool Text(const std::string& value) {
    return value.empty() || core::utf8::ValidName(value,1024,1024);
}
bool Number(const Json& j,const char* key,std::uint64_t min,std::uint64_t max) {
    const auto& v=j.at(key);
    return v.is_number_unsigned() && v.get<std::uint64_t>()>=min && v.get<std::uint64_t>()<=max;
}
}
std::optional<std::string> CatalogPath(std::string_view after) {
    if (!after.empty()&&!PackagePath(after)) return {};
    auto path="/api/v1/maps/downloadable?limit="+std::to_string(CatalogPageSize);
    if (!after.empty()) path+="&after="+std::string(after);
    return path;
}
std::optional<CatalogPage> ParseCatalog(const net::HttpResult& response,std::string_view after) {
    if (!CatalogPath(after)||response.error!=net::HttpError::None||response.status!=200||
        (response.contentType!="application/json"&&response.contentType!="application/json; charset=utf-8")||
        response.body.empty()||response.body.size()>CatalogResponseLimit) return {};
    std::string error;
    if (!core::detail::ValidateJsonStructure(response.body,error)) return {};
    const auto j=Json::parse(response.body,nullptr,false);
    if (!j.is_object()||j.size()!=2) return {};
    CatalogPage result;
    try {
        const auto& items=j.at("items");
        if (!items.is_array()||items.size()>CatalogPageSize) return {};
        std::string previous(after);
        for (const auto& v:items) {
            if (!v.is_object()||v.size()!=11||!Number(v,"difficultyVersion",1,2147483647)||
                !Number(v,"keyPresses",1,2000000)||!Number(v,"audioDurationMs",1,86400000)||
                !v.at("stars").is_number()||!v.at("ranked").is_boolean()) return {};
            CatalogEntry row{v.at("revisionId").get<std::string>(),v.at("difficultyId").get<std::string>(),
                v.at("setId").get<std::string>(),v.at("title").get<std::string>(),v.at("artist").get<std::string>(),
                v.at("difficulty").get<std::string>(),v.at("stars").get<double>(),
                v.at("difficultyVersion").get<int>(),v.at("keyPresses").get<int>(),
                v.at("audioDurationMs").get<std::uint64_t>(),v.at("ranked").get<bool>()};
            if (!PackagePath(row.revisionId)||!PackagePath(row.difficultyId)||!PackagePath(row.setId)||
                row.revisionId<=previous||!Text(row.title)||!Text(row.artist)||!Text(row.difficulty)||
                !std::isfinite(row.stars)||row.stars<0) return {};
            previous=row.revisionId;
            result.items.push_back(std::move(row));
        }
        const auto& next=j.at("next");
        if (!next.is_null()) {
            result.next=next.get<std::string>();
            if (result.items.size()!=CatalogPageSize||result.next!=previous) return {};
        }
        return result;
    } catch (const Json::exception&) { return {}; }
}
CatalogResult ReadCatalog(const net::HttpResult& response,std::string_view after) {
    if (response.error==net::HttpError::Cancelled) return {FetchStatus::Cancelled,{}};
    if (response.error!=net::HttpError::None) return {FetchStatus::TransportFailed,{}};
    switch(response.status) {
    case 401: case 403: return {FetchStatus::Unauthorized,{}};
    case 404: return {FetchStatus::Unavailable,{}};
    case 429: return {FetchStatus::RateLimited,{}};
    case 200: {
        auto page=ParseCatalog(response,after);
        return {page?FetchStatus::Success:FetchStatus::InvalidDescriptor,std::move(page)};
    }
    default: return {FetchStatus::TransportFailed,{}};
    }
}
}
