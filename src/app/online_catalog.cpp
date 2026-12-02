#include "app/online_catalog.h"
#include "core/strict_json.h"
#include "core/utf8.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <set>
#include <tuple>

namespace locus::app::online {
namespace {
using Json=nlohmann::json;
bool Text(const std::string& value,std::size_t chars=1024,std::size_t bytes=1024) {
    return value.empty() || core::utf8::ValidName(value,chars,bytes);
}
bool Number(const Json& j,const char* key,std::uint64_t min,std::uint64_t max) {
    const auto& v=j.at(key);
    return v.is_number_unsigned() && v.get<std::uint64_t>()>=min && v.get<std::uint64_t>()<=max;
}
bool ValidStars(const std::optional<double>& v){
    return !v||(std::isfinite(*v)&&*v>=0&&*v<=100000);
}
std::string Decimal(double v){
    char buffer[64];
    auto result=std::to_chars(buffer,buffer+sizeof(buffer),v,std::chars_format::general);
    return result.ec==std::errc{}?std::string(buffer,result.ptr):std::string{};
}
bool Ordered(const CatalogEntry& a,const CatalogEntry& b,CatalogSort sort){
    switch(sort){
    case CatalogSort::Identity:return a.revisionId<b.revisionId;
    case CatalogSort::StarsAscending:return std::tie(a.stars,a.revisionId)<std::tie(b.stars,b.revisionId);
    case CatalogSort::StarsDescending:return std::tie(a.stars,a.revisionId)>std::tie(b.stars,b.revisionId);
    }
    return false;
}
bool Difficulty(const Json& v,CatalogEntry& row){
    if(!Number(v,"difficultyVersion",1,2147483647)||!Number(v,"keyPresses",1,2000000)||
       !Number(v,"audioDurationMs",1,86400000)||!v.at("stars").is_number()||!v.at("ranked").is_boolean())return false;
    row.revisionId=v.at("revisionId").get<std::string>();
    row.difficultyId=v.at("difficultyId").get<std::string>();
    row.difficulty=v.at("difficulty").get<std::string>();
    row.stars=v.at("stars").get<double>();
    row.difficultyVersion=v.at("difficultyVersion").get<int>();
    row.keyPresses=v.at("keyPresses").get<int>();
    row.audioDurationMs=v.at("audioDurationMs").get<std::uint64_t>();
    row.ranked=v.at("ranked").get<bool>();
    return PackagePath(row.revisionId)&&PackagePath(row.difficultyId)&&Text(row.difficulty)&&
        !row.difficulty.empty()&&std::isfinite(row.stars)&&row.stars>=0&&row.stars<=100000;
}
bool Metadata(const Json& v,CatalogEntry& row){
    row.setId=v.at("setId").get<std::string>();
    row.title=v.at("title").get<std::string>();row.artist=v.at("artist").get<std::string>();
    row.mapper=v.at("mapper").get<std::string>();row.ownerId=v.at("ownerId").get<std::string>();
    row.ownerName=v.at("ownerName").get<std::string>();
    return PackagePath(row.setId)&&PackagePath(row.ownerId)&&Text(row.title,256)&&!row.title.empty()&&
        Text(row.artist,256)&&Text(row.mapper,256)&&Text(row.ownerName,64,256)&&!row.ownerName.empty();
}
}
std::optional<std::string> CatalogPath(std::string_view after,const CatalogQuery& query) {
    if(!query.detailSet.empty()){
        if(!PackagePath(query.detailSet)||!after.empty()||!query.text.empty()||
           query.status!=CatalogStatus::All||query.sort!=CatalogSort::Identity||query.minStars||query.maxStars)return {};
        return "/api/v1/maps/sets/"+query.detailSet;
    }
    if (!after.empty()&&!PackagePath(after)) return {};
    if(!Text(query.text,128,512)||!ValidStars(query.minStars)||!ValidStars(query.maxStars)||
        (query.minStars&&query.maxStars&&*query.minStars>*query.maxStars))return {};
    auto path="/api/v1/maps/downloadable?limit="+std::to_string(CatalogPageSize);
    if (!after.empty()) path+="&after="+std::string(after);
    if(!query.text.empty())path+="&q="+net::FormEncode(query.text);
    switch(query.status){
    case CatalogStatus::All:break;
    case CatalogStatus::Ranked:path+="&status=ranked";break;
    case CatalogStatus::Unranked:path+="&status=unranked";break;
    default:return {};
    }
    switch(query.sort){
    case CatalogSort::Identity:break;
    case CatalogSort::StarsAscending:path+="&sort=stars-asc";break;
    case CatalogSort::StarsDescending:path+="&sort=stars-desc";break;
    default:return {};
    }
    if(query.minStars)path+="&minStars="+Decimal(*query.minStars);
    if(query.maxStars)path+="&maxStars="+Decimal(*query.maxStars);
    return path;
}
std::optional<CatalogPage> ParseCatalog(const net::HttpResult& response,std::string_view after,const CatalogQuery& query) {
    const bool detail=!query.detailSet.empty();
    if (!CatalogPath(after,query)||response.error!=net::HttpError::None||response.status!=200||
        (response.contentType!="application/json"&&response.contentType!="application/json; charset=utf-8")||
        response.body.empty()||response.body.size()>(detail?SetDetailResponseLimit:CatalogResponseLimit)) return {};
    std::string error;
    if (!core::detail::ValidateJsonStructure(response.body,error)) return {};
    const auto j=Json::parse(response.body,nullptr,false);
    if (!j.is_object()||j.size()!=(detail?11:2)) return {};
    CatalogPage result;
    try {
        CatalogEntry shared;
        if(detail){
            if(!Metadata(j,shared)||shared.setId!=query.detailSet||
                !Number(j,"archiveBytes",1,net::MaxDownloadBytes))return {};
            result.publicationId=j.at("publicationId").get<std::string>();
            if(!PackagePath(result.publicationId))return {};
            result.archiveBytes=j.at("archiveBytes").get<std::uint64_t>();
            const auto& thumb=j.at("thumbnailSha256");
            if(!thumb.is_null()){
                result.thumbnailSha256=thumb.get<std::string>();
                if(!net::ValidDownloadIdentity({ThumbnailBytes,result.thumbnailSha256}))return {};
            }
            const auto& tags=j.at("tags");
            if(!tags.is_array()||tags.size()>64)return {};
            std::set<std::string> unique;
            for(const auto& tag:tags){
                auto value=tag.get<std::string>();
                if(value.empty()||!Text(value,64,256)||value.find(',')!=std::string::npos)return {};
                auto key=value;for(auto& c:key)if(c>='A'&&c<='Z')c=static_cast<char>(c+32);
                if(!unique.insert(std::move(key)).second)return {};
                result.tags.push_back(std::move(value));
            }
        }
        const auto& items=j.at(detail?"difficulties":"items");
        if (!items.is_array()||items.size()>(detail?254:CatalogPageSize)||(detail&&items.empty())) return {};
        std::set<std::string> revisions,difficulties,authoringIds;
        const auto sort=detail?CatalogSort::StarsAscending:query.sort;
        for (const auto& v:items) {
            if(!v.is_object()||v.size()!=(detail?9:14))return {};
            CatalogEntry row=shared;
            if(detail){
                row.authoringDifficultyId=v.at("authoringDifficultyId").get<std::string>();
                if(!core::ValidDifficultyId(row.authoringDifficultyId)||!authoringIds.insert(row.authoringDifficultyId).second)return {};
            }
            if((!detail&&!Metadata(v,row))||!Difficulty(v,row)||
                !revisions.insert(row.revisionId).second||!difficulties.insert(row.difficultyId).second||
                row.revisionId==after||(sort==CatalogSort::Identity&&row.revisionId<=after)||
                (!result.items.empty()&&!Ordered(result.items.back(),row,sort))||
                (query.status==CatalogStatus::Ranked&&!row.ranked)||
                (query.status==CatalogStatus::Unranked&&row.ranked)||
                (query.minStars&&row.stars<*query.minStars)||(query.maxStars&&row.stars>*query.maxStars))return {};
            result.items.push_back(std::move(row));
        }
        if(!detail){
            const auto& next=j.at("next");
            if (!next.is_null()) {
                result.next=next.get<std::string>();
                if (result.items.size()!=CatalogPageSize||result.next!=result.items.back().revisionId) return {};
            }
        }
        return result;
    } catch (const Json::exception&) { return {}; }
}
bool ValidInstalledTarget(const InstalledTarget& target) {
    return net::ValidDownloadIdentity({1,target.originKey})&&PackagePath(target.setId)&&
        PackagePath(target.publicationId)&&core::ValidDifficultyId(target.authoringDifficultyId)&&
        net::ValidDownloadIdentity({1,target.gameplaySha256});
}
const CatalogEntry* FindInstalledDifficulty(const CatalogPage& page,const InstalledTarget& target,bool exactPublication) {
    if(!ValidInstalledTarget(target)||!PackagePath(page.publicationId)||
        (exactPublication&&page.publicationId!=target.publicationId))return nullptr;
    const auto found=std::find_if(page.items.begin(),page.items.end(),[&](const auto& row){
        return row.setId==target.setId&&row.authoringDifficultyId==target.authoringDifficultyId;
    });
    return found==page.items.end()?nullptr:&*found;
}
bool MatchesInstalledRevision(const Revision& r,const InstalledTarget& target) {
    return ValidInstalledTarget(target)&&ValidRevision(r)&&r.setId==target.setId&&
        r.publicationId==target.publicationId&&r.authoringDifficultyId==target.authoringDifficultyId&&
        r.gameplaySha256==target.gameplaySha256;
}
bool MarkCatalogDownloaded(CatalogPage& page,std::string_view revisionId) {
    auto selected=std::find_if(page.items.begin(),page.items.end(),
        [&](const auto& row){return row.revisionId==revisionId;});
    if(selected==page.items.end())return false;
    bool changed=false;
    for(auto& row:page.items){
        if(!row.cached&&(row.revisionId==revisionId||
            (!page.publicationId.empty()&&row.setId==selected->setId))){
            row.cached=true;changed=true;
        }
    }
    return changed;
}
void AnnotateCachedCatalog(const std::filesystem::path& root,CatalogPage& page) {
    for(auto& row:page.items)row.cached=false;
    for(const auto& row:page.items){
        const auto saved=FindCachedRevision(root,row.revisionId);
        if(!saved||saved->setId!=row.setId||saved->difficultyId!=row.difficultyId||
            (!page.publicationId.empty()&&(saved->publicationId!=page.publicationId||
                saved->archive.bytes!=page.archiveBytes)))continue;
        MarkCatalogDownloaded(page,row.revisionId);
        if(!page.publicationId.empty())break;
    }
}
std::optional<std::string> ThumbnailPath(const CatalogPage& page) {
    if(page.items.empty()||!PackagePath(page.items.front().setId)||!PackagePath(page.publicationId)||
        !net::ValidDownloadIdentity({ThumbnailBytes,page.thumbnailSha256}))return {};
    return "/api/v1/maps/sets/"+page.items.front().setId+"/thumbnail/"+page.publicationId;
}
bool ReadThumbnail(CatalogPage& page,net::HttpResult response) {
    page.thumbnailRgb.clear();
    if(!ThumbnailPath(page)||response.error!=net::HttpError::None||response.status!=200||
        response.contentType!="application/octet-stream"||response.body.size()!=ThumbnailBytes||
        HashContentBytes(response.body)!=page.thumbnailSha256)return false;
    page.thumbnailRgb=std::move(response.body);
    return true;
}
CatalogResult ReadCatalog(const net::HttpResult& response,std::string_view after,const CatalogQuery& query) {
    if (response.error==net::HttpError::Cancelled) return {FetchStatus::Cancelled,{}};
    if (response.error!=net::HttpError::None) return {FetchStatus::TransportFailed,{}};
    switch(response.status) {
    case 401: case 403: return {FetchStatus::Unauthorized,{}};
    case 404: return {FetchStatus::Unavailable,{}};
    case 429: return {FetchStatus::RateLimited,{}};
    case 200: {
        auto page=ParseCatalog(response,after,query);
        return {page?FetchStatus::Success:FetchStatus::InvalidDescriptor,std::move(page)};
    }
    default: return {FetchStatus::TransportFailed,{}};
    }
}
}
