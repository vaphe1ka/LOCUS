#include "app/online_catalog.h"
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
        {"difficultyVersion",4},{"keyPresses",100},{"audioDurationMs",3000},{"ranked",false}};
}
net::HttpResult Response(const Json& j) {
    return {net::HttpError::None,200,j.dump(),"application/json; charset=utf-8"};
}
}
int main(){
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
        "difficultyVersion","keyPresses","audioDurationMs","ranked"}) {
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
    return 0;
}
