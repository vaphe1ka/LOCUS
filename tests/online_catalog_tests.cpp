#include "app/online_catalog.h"
#include "app/online_review.h"
#include <nlohmann/json.hpp>
#include <cstdlib>
#include <iostream>
#include <cstdio>
using namespace locus::app;
using namespace locus::app::online;
using Json=nlohmann::json;
namespace {
void Check(bool ok,const char* message) {
    if(!ok){std::cerr<<message<<'\n';std::exit(1);}
}
std::string Id(unsigned i) {
    char buffer[37]{};
    std::snprintf(buffer,sizeof(buffer),"10000000-0000-0000-0000-%012u",i);
    return buffer;
}
Json Entry(unsigned i) {
    return {{"revisionId",Id(i)},{"difficultyId",Id(1000+i)},{"setId",Id(10000)},
        {"title","曲 — тест"},{"artist","Artist"},{"difficulty","Hard"},{"stars",3.25},
        {"difficultyVersion",4},{"keyPresses",100},{"audioDurationMs",3000},{"ranked",false},
        {"mapper","Mapper"},{"ownerId",Id(99999)},{"ownerName","Owner"}};
}
net::HttpResult Response(const Json& j) {
    return {net::HttpError::None,200,j.dump(),"application/json; charset=utf-8"};
}
}
int main(){
    {
        ReviewRequest req;req.moderation=ModerationRequest{ModerationKind::Set,false,Id(1),{},{}};
        Json held={{"setId",Id(1)},{"publicationId",Id(2)},{"ownerId",Id(3)},{"title","Song"},
            {"visibility","held"},{"heldFrom","published"},{"visibilityVersion",5}};
        auto parsed=ReadReview(Response(held),req,ReviewModerator);
        Check(parsed.page&&parsed.page->moderation,"held set state");
        const auto base=parsed.page->moderation->items.front();
        Check(!CanModerate(base,Id(3),ReviewModerator,"release")&&CanModerate(base,Id(4),ReviewModerator,"release"),"hold owner cannot release");
        req.moderation->decision=ModerationDecision{base,"release","Review complete"};
        Check(ReviewBody(req).has_value(),"version-bound hold release");
        held["visibility"]="published";held["heldFrom"]=nullptr;held["visibilityVersion"]=6;
        Check(ReadReview(Response(held),req,ReviewModerator).page.has_value(),"hold exact response");
        held["publicationId"]=Id(6);
        Check(!ReadReview(Response(held),req,ReviewModerator).page,"wrong publication rejected");
        req={};req.moderation=ModerationRequest{ModerationKind::Account,true,{},{},{}};
        Json account={{"playerId",Id(9)},{"displayName","Beta"},{"active",false},{"version",3},{"reason","Review"}};
        auto list=Response(Json{{"items",Json::array({account})},{"next",nullptr}});
        Check(ReadReview(list,req,ReviewAdministrator).page.has_value(),"suspended queue");
        Check(!ReadReview(list,req,ReviewReviewer).page,"wrong queue capability");
        req={};req.moderation=ModerationRequest{ModerationKind::Report,false,Id(5),{},{}};
        Json report={{"id",Id(5)},{"reporterId",Id(6)},{"requestId",Id(7)},{"target","player"},{"targetId",Id(9)},
            {"reason","Review"},{"evidence",Json{{"playerId",Id(9)}}},{"state","open"},{"version",0},
            {"appealed",false},{"createdAt","2026-01-01T00:00:00Z"},{"changedAt","2026-01-01T00:00:00Z"}};
        auto cases=ReadReview(Response(report),req,ReviewModerator);
        Check(cases.page&&CanModerate(cases.page->moderation->items.front(),Id(1),ReviewModerator,"resolve"),"independent case review");
        Check(!CanModerate(cases.page->moderation->items.front(),Id(9),ReviewModerator,"resolve"),"subject cannot decide case");
        req={};req.moderation=ModerationRequest{ModerationKind::OwnReport,false,Id(7),{},{},
            ReportSubmission{ReportTarget::Player,Id(9),"Review"}};
        Check(ReviewBody(req).has_value()&&ReviewPath(req)=="/api/v1/reports/"+Id(7),"report body and request identity");
        auto created=Response(report);created.status=201;
        Check(ReadReview(created,req,0).page.has_value(),"created report");
        report["state"]="dismissed";report["version"]=1;
        req.moderation->submission.reset();
        auto own=ReadReview(Response(report),req,0);
        Check(own.page&&CanDecideModeration(ModerationKind::OwnReport,own.page->moderation->items.front(),Id(6),0,"appeal"),"own appeal");
        Check(!CanDecideModeration(ModerationKind::OwnReport,own.page->moderation->items.front(),Id(1),ReviewModerator,"appeal"),"foreign appeal denied");
        req.moderation->decision=ModerationDecision{own.page->moderation->items.front(),"appeal","Further evidence"};
        Check(ReviewBody(req).has_value(),"appeal body");
        report["state"]="appealed";report["version"]=2;report["appealed"]=true;
        Check(ReadReview(Response(report),req,0).page.has_value(),"appeal response");
    }
    {
        Json row={{"competitionId",Id(10)},{"revisionId",Id(11)},{"ownerId",Id(12)},{"setId",Id(13)},
            {"title","Song"},{"difficulty","Hard"},{"status","pending"},{"version",7}};
        ReviewRequest req;req.revisionId=Id(11);
        auto roles=ParseReviewCapabilities(Response(Json{{"items",Json::array({"ranking-reviewer","moderator"})}}));
        Check(roles&&*roles==(ReviewReviewer|ReviewModerator),"live moderation capabilities");
        Check(!ParseReviewCapabilities(Response(Json{{"items",Json::array({"administrator","administrator"})}})),"duplicate role rejected");
        auto state=ReadReview(Response(row),req,*roles);
        Check(state.page&&state.page->items.size()==1,"competition state");
        const auto& base=state.page->items.front();
        Check(CanReview(base,Id(12),0,"withdraw")&&!CanReview(base,Id(12),*roles,"qualify"),"owner cannot self-review");
        Check(CanReview(base,Id(99),ReviewReviewer,"qualify")&&!CanReview(base,Id(99),ReviewModerator,"qualify"),"review capability");
        req.decision=ReviewDecision{base,"qualify","Independent review"};
        Check(ReviewBody(req).has_value(),"version-bound review body");
        row["status"]="qualified";row["version"]=8;
        Check(ReadReview(Response(row),req,*roles).page.has_value(),"exact transition");
        row["version"]=9;
        Check(!ReadReview(Response(row),req,*roles).page,"stale transition response");
        row["version"]=8;row["revisionId"]=Id(99);
        Check(!ReadReview(Response(row),req,*roles).page,"foreign review response");
        Check(ReadReview({net::HttpError::None,409,{},{}},req,*roles).conflict,"conflict requires refresh");
        ReviewRequest queue;queue.queue=true;queue.after=Id(10);
        row["competitionId"]=Id(11);row["revisionId"]=Id(11);
        Check(ReadReview(Response(Json{{"items",Json::array({row})},{"next",nullptr}}),queue,*roles).page.has_value(),"queue page");
        row["competitionId"]=Id(10);
        Check(!ReadReview(Response(Json{{"items",Json::array({row})},{"next",nullptr}}),queue,*roles).page,"queue cursor advances");
    }
    Check(CatalogPath()=="/api/v1/maps/downloadable?limit=50" &&
          CatalogPath(Id(1))=="/api/v1/maps/downloadable?limit=50&after="+Id(1) &&
          !CatalogPath("../invalid"),"path");
    Json rows=Json::array();
    for(unsigned i=1;i<=50;++i) rows.push_back(Entry(i));
    Json first={{"items",rows},{"next",Id(50)}};
    auto parsed=ParseCatalog(Response(first));
    Check(parsed&&parsed->items.size()==50&&parsed->next==Id(50)&&parsed->items[0].title=="曲 — тест","first page");
    Json last={{"items",Json::array({Entry(51)})},{"next",nullptr}};
    Check(ParseCatalog(Response(last),Id(50)).has_value(),"last page");
    Check(!ParseCatalog(Response(last),Id(51)),"nonadvancing cursor");
    Check(ParseCatalog(Response(Json{{"items",Json::array()},{"next",nullptr}}),Id(51)).has_value(),"empty page");
    for(const char* field:{"revisionId","difficultyId","setId","title","artist","difficulty","stars",
        "difficultyVersion","keyPresses","audioDurationMs","ranked","mapper","ownerId","ownerName"}) {
        auto invalid=last;invalid["items"][0][field]=nullptr;
        Check(!ParseCatalog(Response(invalid)),"null field");
    }
    auto invalid=first;invalid["next"]=Id(49);
    Check(!ParseCatalog(Response(invalid)),"wrong cursor");
    invalid=last;invalid["next"]=Id(51);
    Check(!ParseCatalog(Response(invalid)),"short next page");
    invalid=first;invalid["items"][2]=invalid["items"][1];
    Check(!ParseCatalog(Response(invalid)),"duplicate UUID");
    invalid=last;invalid["items"][0]["keyPresses"]=-1;
    Check(!ParseCatalog(Response(invalid)),"negative count");
    invalid=last;invalid["items"][0]["stars"]=-1.0;
    Check(!ParseCatalog(Response(invalid)),"negative stars");
    invalid=last;invalid["items"][0]["title"]="bad\nname";
    Check(!ParseCatalog(Response(invalid)),"control character");
    auto duplicate=Response(last);duplicate.body="{\"next\":null,"+duplicate.body.substr(1);
    Check(!ParseCatalog(duplicate),"duplicate field");
    Check(ReadCatalog({net::HttpError::None,401,{},{}},{}).status==FetchStatus::Unauthorized,"401");
    Check(ReadCatalog({net::HttpError::None,429,{},{}},{}).status==FetchStatus::RateLimited,"429");
    CatalogQuery search;
    search.text="曲 & %_";search.status=CatalogStatus::Unranked;search.sort=CatalogSort::StarsDescending;
    search.minStars=2.5;search.maxStars=4;
    Check(CatalogPath({},search)=="/api/v1/maps/downloadable?limit=50&q=%E6%9B%B2+%26+%25_&status=unranked&sort=stars-desc&minStars=2.5&maxStars=4","Unicode and literal query encoding");
    Check(!ParseCatalog(Response(first),{},search),"wrong descending order");
    Json reverse=Json::array();for(unsigned i=50;i>0;--i)reverse.push_back(Entry(i));
    Check(ParseCatalog(Response(Json{{"items",reverse},{"next",Id(1)}}),{},search).has_value(),"descending tie order");
    search.status=CatalogStatus::Ranked;
    Check(!ParseCatalog(Response(last),{},search),"status binding");
    search.minStars=5;Check(!CatalogPath({},search),"invalid range");
    search={};search.text=std::string(129,'x');Check(!CatalogPath({},search),"query length");
    CatalogQuery set;set.detailSet=Id(10000);
    Json row=Entry(51);
    Json detail={{"setId",set.detailSet},{"publicationId",Id(999)},{"title",row["title"]},
        {"artist",row["artist"]},{"mapper",row["mapper"]},{"ownerId",row["ownerId"]},
        {"ownerName",row["ownerName"]},{"tags",Json::array({"tech","stream"})},{"archiveBytes",100},{"thumbnailSha256",nullptr}};
    for(const char* field:{"setId","title","artist","mapper","ownerId","ownerName"})row.erase(field);
    row["authoringDifficultyId"]=std::string(32,'a');
    detail["difficulties"]=Json::array({row});
    auto complete=ParseCatalog(Response(detail),{},set);
    Check(complete&&complete->items[0].setId==set.detailSet&&complete->tags.size()==2&&
        complete->publicationId==Id(999)&&complete->archiveBytes==100,"complete set detail");
    const InstalledTarget target{std::string(64,'a'),set.detailSet,Id(999),std::string(32,'a'),std::string(64,'b')};
    Check(ValidInstalledTarget(target)&&FindInstalledDifficulty(*complete,target)&&
        FindInstalledDifficulty(*complete,target)->revisionId==Id(51),"exact authoring identity on current publication");
    auto stale=target;stale.publicationId=Id(998);
    Check(!FindInstalledDifficulty(*complete,stale)&&FindInstalledDifficulty(*complete,stale,false),
        "new publication is an explicit update, never automatic launch");
    auto badTarget=target;badTarget.authoringDifficultyId=std::string(32,'b');
    Check(!FindInstalledDifficulty(*complete,badTarget,false),"removed difficulty not matched by title");
    auto invalidDetail=detail;invalidDetail["difficulties"][0]["authoringDifficultyId"]="invalid";
    Check(!ParseCatalog(Response(invalidDetail),{},set),"invalid authoring ID");
    auto duplicateRow=row;duplicateRow["revisionId"]=Id(52);duplicateRow["difficultyId"]=Id(1052);
    invalidDetail=detail;invalidDetail["difficulties"].push_back(duplicateRow);
    Check(!ParseCatalog(Response(invalidDetail),{},set),"duplicate authoring ID");
    Check(!complete->items[0].cached,"server catalog cannot claim local installation");
    auto sibling=complete->items[0];
    sibling.revisionId=Id(52);
    complete->items.push_back(sibling);
    Check(!MarkCatalogDownloaded(*complete,Id(99999))&&
        MarkCatalogDownloaded(*complete,Id(51))&&complete->items[0].cached&&complete->items[1].cached&&
        !MarkCatalogDownloaded(*complete,Id(51)),"one complete archive marks current set siblings");
    Check(MarkCatalogDownloaded(*parsed,Id(1))&&parsed->items[0].cached&&!parsed->items[1].cached,
        "search results mark exact revision only");
    std::string rgb(ThumbnailBytes,'\0');
    detail["thumbnailSha256"]=HashContentBytes(rgb);
    auto withThumb=ParseCatalog(Response(detail),{},set);
    Check(withThumb&&ThumbnailPath(*withThumb)=="/api/v1/maps/sets/"+set.detailSet+"/thumbnail/"+Id(999),"bound thumbnail route");
    Check(ReadThumbnail(*withThumb,{net::HttpError::None,200,rgb,"application/octet-stream"}),"verified raster");
    rgb[0]=1;
    Check(!ReadThumbnail(*withThumb,{net::HttpError::None,200,rgb,"application/octet-stream"})&&withThumb->thumbnailRgb.empty(),"corrupt raster rejected");
    detail["thumbnailSha256"]="invalid";Check(!ParseCatalog(Response(detail),{},set),"invalid thumbnail digest");
    detail["thumbnailSha256"]=nullptr;
    detail["setId"]=Id(1);Check(!ParseCatalog(Response(detail),{},set),"foreign detail");
    return 0;
}
