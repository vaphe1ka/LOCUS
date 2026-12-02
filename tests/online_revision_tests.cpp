#include "app/online_revision.h"
#include "app/online_catalog.h"
#include "app/exclusive_file_lock.h"
#include "app/song_archive.h"
#include "core/chart_difficulty.h"
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

namespace fs=std::filesystem;
using namespace locus;
using namespace locus::app;
using namespace locus::app::online;
using Json=nlohmann::json;
namespace {
void Check(bool ok,const char* what,const std::string& error={}) {
    if (!ok) { std::cerr<<what<<": "<<error<<'\n'; std::exit(1); }
}
bool Write(const fs::path& path,const std::string& bytes) {
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    out.close(); return bool(out);
}
std::string Read(const fs::path& path) {
    std::ifstream in(path,std::ios::binary);
    return {std::istreambuf_iterator<char>(in),{}};
}
class FakeSource final : public RevisionSource {
public:
    net::HttpResult description;
    fs::path archive;
    int describes=0, downloads=0;
    unsigned status=200;
    std::atomic_bool* cancelAfterDownload=nullptr;
    net::HttpResult Describe(std::string_view path,const std::atomic_bool&) override {
        ++describes;
        Check(path=="/api/v1/revisions/10000000-0000-0000-0000-000000000001/package","descriptor route");
        return description;
    }
    net::HttpResult Download(std::string_view path,const net::DownloadIdentity& expected,
                             const fs::path& target,const std::atomic_bool&,const net::TransferProgress& progress) override {
        ++downloads;
        Check(path=="/api/v1/revisions/10000000-0000-0000-0000-000000000001/package/archive","archive route");
        Check(expected.bytes==fs::file_size(archive),"expected download size");
        if(status==200) {
            fs::copy_file(archive,target);
            if(progress)progress(expected.bytes,expected.bytes);
        }
        if(cancelAfterDownload) cancelAfterDownload->store(true);
        return {net::HttpError::None,status,{},{}};
    }
};
struct Cleanup { fs::path path; ~Cleanup(){std::error_code ec;fs::remove_all(path,ec);} };
Json Encode(const Revision& r) {
    return {{"revisionId",r.revisionId},{"difficultyId",r.difficultyId},{"setId",r.setId},
        {"publicationId",r.publicationId},{"authoringDifficultyId",r.authoringDifficultyId},
        {"gameplaySha256",r.gameplaySha256},{"manifestSha256",r.manifestSha256},
        {"chartSha256",r.chartSha256},{"audioSha256",r.audioSha256},
        {"archiveSha256",r.archive.sha256},{"archiveBytes",r.archive.bytes},
        {"audioDurationMs",r.audioDurationMs},{"difficultyVersion",r.difficultyVersion}};
}
}
int main() {
    auto root=fs::temp_directory_path()/("locus-online-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    Check(fs::create_directory(root),"test root");
    Cleanup cleanup{root};
    const auto source=root/"source", store=root/"online", songs=root/"Songs", stage=root/"play";
    fs::create_directory(source); fs::create_directory(songs); fs::create_directory(stage);
    Check(Write(songs/"edited.json","local editor draft"),"local draft");
    SongSetManifest manifest;
    manifest.id="online-fixture"; manifest.title="Online"; manifest.artist="Test"; manifest.previewStartMs=750;
    manifest.audioFile="music.wav"; manifest.bpm=120; manifest.offsetMs=0; manifest.tempoMap={{0,120}};
    core::LoadedChart chart;
    chart.title="Hard"; chart.difficultyId=std::string(32,'a'); chart.audioPath=manifest.audioFile;
    chart.route.tempoMap=manifest.tempoMap;
    chart.route.turns={{2,core::Heading::UpRight,1000},{4,core::Heading::Left,2000}};
    std::string error, m, c, b;
    const auto chartFile=source/"hard.json", otherFile=source/"other.json";
    Check(EncodeSongSetManifest(manifest,m,error)&&core::SerializeChartJson(chart,c,error)&&
        Write(source/"set.locus.json",m)&&Write(source/"music.wav","abc")&&Write(chartFile,c),"fixture",error);
    chart.difficultyId=std::string(32,'b'); chart.title="Other";
    Check(core::SerializeChartJson(chart,b,error)&&Write(otherFile,b),"second difficulty",error);
    const auto archive=root/"fixture.locuspack";
    Check(ExportSongSetArchive(source,{chartFile,otherFile},archive,error),"export",error);
    PackageRevisionContent content;
    ContentDigest hash;
    Check(DescribePackageRevision(source,content,error)&&HashContentFile(archive,kMaxPackageBytes,hash,error),
        "content identity",error);
    Revision r{"10000000-0000-0000-0000-000000000001","20000000-0000-0000-0000-000000000001",
        "30000000-0000-0000-0000-000000000001","40000000-0000-0000-0000-000000000001",std::string(32,'a'),
        content.difficulties.at(std::string(32,'a')).gameplaySha256,content.manifest.sha256,
        content.difficulties.at(std::string(32,'a')).file.sha256,content.audio.sha256,{hash.bytes,hash.sha256},
        3000,core::kChartDifficultyVersion};
    auto response=net::HttpResult{net::HttpError::None,200,Encode(r).dump(),"application/json; charset=utf-8"};
    Check(ParseRevision(response,r.revisionId).has_value(),"descriptor");
    Check(!ParseRevision(response,r.difficultyId),"wrong revision");
    Check(PackagePath(r.revisionId)=="/api/v1/revisions/"+r.revisionId+"/package" &&
        !PackagePath("../evil")&&!PackagePath("00000000-0000-0000-0000-000000000000"),"route");
    for (const auto* key:{"archiveBytes","difficultyVersion","audioDurationMs","chartSha256","publicationId"}) {
        auto invalid=Encode(r); invalid[key]=nullptr; response.body=invalid.dump();
        Check(!ParseRevision(response,r.revisionId),"invalid field");
    }
    auto invalid=Encode(r);invalid["archiveBytes"]=net::MaxDownloadBytes+1;response.body=invalid.dump();
    Check(!ParseRevision(response,r.revisionId),"oversize descriptor");
    invalid=Encode(r);invalid["difficultyVersion"]=999;response.body=invalid.dump();
    Check(!ParseRevision(response,r.revisionId),"unsupported version");
    invalid=Encode(r);invalid["extra"]=1;response.body=invalid.dump();
    Check(!ParseRevision(response,r.revisionId),"unexpected field");
    response.body="{\"revisionId\":\"duplicate\","+Encode(r).dump().substr(1);
    Check(!ParseRevision(response,r.revisionId),"duplicate field");
    response.body=Encode(r).dump();response.contentType="text/html";
    Check(!ParseRevision(response,r.revisionId),"wrong media type");

    const auto scoped=StoreForOrigin(root,"https://API.example");
    Check(scoped&&StoreForOrigin(root,"https://api.example:443")==scoped&&
        StoreForOrigin(root,"https://api.example:444")!=scoped&&
        !StoreForOrigin(root,"http://api.example"),"origin isolation");
    FakeSource remote;
    remote.archive=archive;
    remote.description={net::HttpError::None,200,Encode(r).dump(),"application/json"};
    std::atomic_bool cancel{false};
    const auto reserve=64ULL*1024*1024;
    Check(!FitsArchiveBudget(reserve+hash.bytes*2-1,0,0,hash.bytes,false)&&
        FitsArchiveBudget(reserve+hash.bytes*2,OnlineArchiveBudget-hash.bytes,1,hash.bytes,false)&&
        !FitsArchiveBudget(reserve+hash.bytes*2,OnlineArchiveBudget-hash.bytes+1,1,hash.bytes,false)&&
        !FitsArchiveBudget(reserve+hash.bytes*2,0,OnlineArchiveCountLimit,hash.bytes,false)&&
        FitsArchiveBudget(reserve+hash.bytes,OnlineArchiveBudget,OnlineArchiveCountLimit,hash.bytes,true),
        "bounded archive admission and cached play");
    {
        ExclusiveFileLock busy;
        Check(busy.Open(*scoped/"transfer.lock"),"competing transfer lock");
        Check(FetchRevision(remote,*scoped,r.revisionId,cancel)==FetchStatus::LocalFailure&&remote.downloads==0,
            "competing process cannot download");
    }
    --remote.describes; // admission follows freshly authorized descriptor
    fs::create_directory(*scoped/"staging"/"transfer-interrupted");
    Check(Write(*scoped/"staging"/"transfer-interrupted"/"download.locuspack","partial"),"interrupted transfer");
    remote.status=429;
    Check(FetchRevision(remote,*scoped,r.revisionId,cancel)==FetchStatus::RateLimited &&
        remote.downloads==1&&fs::is_empty(*scoped/"staging"),"rate limit");
    remote.status=200;remote.cancelAfterDownload=&cancel;
    Check(FetchRevision(remote,*scoped,r.revisionId,cancel)==FetchStatus::Cancelled&&
        fs::is_empty(*scoped/"staging")&&fs::is_empty(*scoped/"revisions"),"cancel downloaded file");
    cancel=false;remote.cancelAfterDownload=nullptr;
    std::vector<MapTransferProgress> phases;
    Check(FetchRevision(remote,*scoped,r.revisionId,cancel,[&](const auto& p){phases.push_back(p);})==FetchStatus::Success&&
        remote.downloads==3,"download and install");
    Check(phases.size()==4&&phases.front().phase==TransferPhase::Resolving&&
        phases[1].phase==TransferPhase::Downloading&&phases[1].received==0&&
        phases[2].received==hash.bytes&&phases.back().phase==TransferPhase::Verifying,"download progress phases");
    Check(FetchRevision(remote,*scoped,r.revisionId,cancel)==FetchStatus::Success&&
        remote.describes==4&&remote.downloads==3,"re-authorized cache hit");
    std::vector<InstalledPublication> installed;
    Check(ListInstalledPublications(*scoped,installed,error)&&installed.size()==1&&
        installed.front().representative.publicationId==r.publicationId&&
        installed.front().knownRevisionIds==std::vector<std::string>{r.revisionId},
        "installed publication inventory",error);
    const auto cached=FindCachedRevision(*scoped,r.revisionId);
    Check(cached&&cached->publicationId==r.publicationId&&
        !FindCachedRevision(*scoped,r.difficultyId)&&!FindCachedRevision(*scoped,"../evil"),
        "exact cached receipt probe");
    CatalogPage catalog;
    CatalogEntry firstRow;
    firstRow.revisionId=r.revisionId;
    firstRow.difficultyId=r.difficultyId;
    firstRow.setId=r.setId;
    auto siblingRow=firstRow;
    siblingRow.revisionId="10000000-0000-0000-0000-000000000002";
    siblingRow.difficultyId="20000000-0000-0000-0000-000000000002";
    catalog.items={firstRow,siblingRow};
    AnnotateCachedCatalog(*scoped,catalog);
    Check(catalog.items[0].cached&&!catalog.items[1].cached,"exact summary cache presence");
    catalog.publicationId=r.publicationId;catalog.archiveBytes=hash.bytes;
    AnnotateCachedCatalog(*scoped,catalog);
    Check(catalog.items[0].cached&&catalog.items[1].cached,"complete current publication presence");
    catalog.publicationId="40000000-0000-0000-0000-000000000099";
    AnnotateCachedCatalog(*scoped,catalog);
    Check(!catalog.items[0].cached&&!catalog.items[1].cached,"stale publication not marked cached");
    catalog.publicationId=r.publicationId;
    catalog.archiveBytes++;
    AnnotateCachedCatalog(*scoped,catalog);
    Check(!catalog.items[0].cached&&!catalog.items[1].cached,"archive size mismatch not marked cached");
    Check(installed.front().difficulties[0].rating.notes==2&&
        installed.front().difficulties[0].rating.keyPresses>=2&&
        core::ValidDifficultyId(installed.front().difficulties[0].localGameplayRevision),
        "persisted local rating and replay fingerprint");
    std::vector<InstalledOrigin> origins;
    std::size_t skipped=0;
    Check(ListInstalledOrigins(root,origins,skipped,error)&&origins.size()==1&&
        origins.front().root==*scoped&&skipped==0,"offline origin discovery",error);
    Check(installed.front().title=="Online"&&installed.front().previewStartMs==750&&installed.front().difficulties.size()==2&&
        installed.front().difficulties[0].revisionId==r.revisionId&&
        installed.front().difficulties[1].title=="Other"&&
        installed.front().difficulties[1].revisionId.empty(),"all difficulties indexed without invented IDs");
    const auto indexPath=*scoped/"inventory"/(hash.sha256+".json");
    Check(fs::remove(indexPath)&&ListInstalledPublications(*scoped,installed,error)&&
        installed.front().difficulties.size()==2&&fs::is_regular_file(indexPath),
        "rebuild missing derived inventory",error);
    const auto invalidReceipt=*scoped/"revisions"/"invalid.json";
    Check(Write(invalidReceipt,"{}"),"invalid receipt fixture");
    Check(!ListInstalledPublications(*scoped,installed,error)&&installed.size()==1,
        "inventory failure preserves previous snapshot");
    fs::remove(invalidReceipt);
    // The second difficulty is playable offline without a server-issued
    // revision ID, even while the server is denying access to new attempts.
    remote.description.status=404;
    auto offline=PrepareInstalledChart(*scoped,r.revisionId,std::string(32,'b'),error);
    Check(offline&&offline->Chart().difficultyId==std::string(32,'b')&&
        offline->Title()=="Online"&&Read(offline->Audio())=="abc"&&
        offline->GameplaySha256()==content.difficulties.at(std::string(32,'b')).gameplaySha256,
        "offline preparation without sibling server descriptor",error);
    const auto offlineStage=offline->Audio().parent_path();
    offline.reset();
    Check(!fs::exists(offlineStage),"offline lease releases extraction");
    Check(!PrepareInstalledChart(*scoped,r.revisionId,std::string(32,'c'),error)&&
        fs::is_empty(*scoped/"staging"),"unknown offline difficulty");
    cancel=true;
    Check(!PrepareInstalledChart(*scoped,r.revisionId,std::string(32,'a'),error,&cancel)&&
        fs::is_empty(*scoped/"staging"),"offline cancellation");
    cancel=false;
    Check(FetchRevision(remote,*scoped,r.revisionId,cancel)==FetchStatus::Unavailable&&
        remote.downloads==3,"cache cannot bypass withdrawal");
    remote.description.status=401;
    Check(FetchRevision(remote,*scoped,r.revisionId,cancel)==FetchStatus::Unauthorized,"auth rejected");
    remote.description.status=200;remote.description.body="{}";
    Check(FetchRevision(remote,*scoped,r.revisionId,cancel)==FetchStatus::InvalidDescriptor,"malformed descriptor");
    Check(fs::is_empty(*scoped/"staging"),"staging cleanup");

    // A real explicit download persists its exact descriptor across a
    // restart, even if the transfer fails or is cancelled.
    const std::string owner="50000000-0000-0000-0000-000000000001";
    const std::string other="50000000-0000-0000-0000-000000000002";
    const auto durable=StoreForOrigin(root,"https://queue.example");
    Check(durable.has_value(),"durable queue root");
    remote.description={net::HttpError::None,200,Encode(r).dump(),"application/json"};
    remote.status=429;
    const auto beforeDownloads=remote.downloads;
    Check(FetchRevision(remote,*durable,r.revisionId,cancel,{},owner)==FetchStatus::RateLimited,"queue survives rate limit");
    auto pending=LoadPendingDownload(*durable,owner);
    Check(pending.readable&&pending.pending&&pending.pending->revision.archive.sha256==hash.sha256&&
        pending.pending->revision.revisionId==r.revisionId,"exact persisted descriptor");
    Check(!LoadPendingDownload(*durable,other).pending&&!LoadPendingDownload(*scoped,owner).pending,
        "queue owner and origin isolation");
    auto changedDescriptor=r;changedDescriptor.audioDurationMs++;
    remote.description.body=Encode(changedDescriptor).dump();
    Check(FetchRevision(remote,*durable,r.revisionId,cancel,{},owner)==FetchStatus::LocalFailure&&
        remote.downloads==beforeDownloads+1,"conflicting descriptor cannot replace journal");
    Check(!DiscardPendingDownload(*durable,owner,r.difficultyId),"discard exact pending identity only");
    remote.description.body=Encode(r).dump();remote.status=200;
    remote.cancelAfterDownload=&cancel;
    Check(FetchRevision(remote,*durable,r.revisionId,cancel,{},owner)==FetchStatus::Cancelled&&
        LoadPendingDownload(*durable,owner).pending.has_value(),"pause retains journal");
    cancel=false;remote.cancelAfterDownload=nullptr;
    Check(FetchRevision(remote,*durable,r.revisionId,cancel,{},owner)==FetchStatus::Success&&
        !LoadPendingDownload(*durable,owner).pending,"successful retry retires journal");
    remote.downloads=beforeDownloads; // following cache tests use original counters
    // Prepare uses freshly authorized metadata and retains exactly the
    // validated extraction, with no redundant archive transfer or unpack.
    remote.description={net::HttpError::None,200,Encode(r).dump(),"application/json"};
    auto ready=PrepareRevision(remote,*scoped,r.revisionId,cancel);
    Check(ready.status==FetchStatus::Success&&ready.lease&&remote.downloads==3,
        "prepare cached revision");
    const auto firstStage=ready.lease->Audio().parent_path().parent_path();
    Check(fs::is_regular_file(ready.lease->Audio())&&Read(ready.lease->Audio())=="abc"&&
        ready.lease->Identity().revisionId==r.revisionId&&ready.lease->Chart().difficultyId==r.authoringDifficultyId&&
        ready.lease->Chart().route.lengthBeats>4&&ready.lease->Chart().title=="Hard"&&
        ready.lease->Title()=="Online"&&ready.lease->Artist()=="Test","prepared content binding");
    Check(ValidatePlaybackDuration(*ready.lease,3.0,error)&&
        ValidatePlaybackDuration(*ready.lease,3.0005,error)&&
        !ValidatePlaybackDuration(*ready.lease,3.002,error)&&
        !ValidatePlaybackDuration(*ready.lease,0,error),"duration parity gate");
    auto another=PrepareRevision(remote,*scoped,r.revisionId,cancel);
    Check(another.status==FetchStatus::Success&&another.lease&&
        another.lease->Audio()!=ready.lease->Audio(),"exclusive preparation stages");
    const auto secondStage=another.lease->Audio().parent_path().parent_path();
    ready.lease.reset();
    Check(!fs::exists(firstStage)&&fs::exists(secondStage),"independent stage lifetime");
    another.lease.reset();
    Check(fs::is_empty(*scoped/"staging")&&fs::exists(*scoped/"packages"/(hash.sha256+".locuspack")),
        "lease cleanup preserves cache");
    remote.description.status=404;
    auto withdrawn=PrepareRevision(remote,*scoped,r.revisionId,cancel);
    Check(withdrawn.status==FetchStatus::Unavailable&&!withdrawn.lease&&fs::is_empty(*scoped/"staging"),
        "withdrawn revision cannot prepare from cache");
    remote.description={net::HttpError::None,200,Encode(r).dump(),"application/json"};
    auto conflicting=r;conflicting.audioDurationMs=2000;
    remote.description.body=Encode(conflicting).dump();
    auto changed=PrepareRevision(remote,*scoped,r.revisionId,cancel);
    Check(changed.status!=FetchStatus::Success&&!changed.lease&&fs::is_empty(*scoped/"staging"),
        "conflicting server descriptor rejected");
    auto invalidDuration=r;invalidDuration.revisionId="10000000-0000-0000-0000-000000000099";
    invalidDuration.audioDurationMs=1000;
    std::unique_ptr<PreparedRevision> rejected;
    Check(!InstallRevision(*scoped,invalidDuration,{},error,&cancel,&rejected)&&!rejected&&
        !fs::exists(*scoped/"revisions"/(invalidDuration.revisionId+".json"))&&fs::is_empty(*scoped/"staging"),
        "out of bounds chart cannot publish prepared lease");
    cancel=true;
    auto cancelled=PrepareRevision(remote,*scoped,r.revisionId,cancel);
    Check(cancelled.status==FetchStatus::Cancelled&&!cancelled.lease,"pre-cancelled prepare");
    cancel=false;

    auto bad=r;bad.gameplaySha256=std::string(64,'0');
    Check(!InstallRevision(store,bad,archive,error),"wrong gameplay digest");
    Check(fs::is_empty(store/"packages")&&fs::is_empty(store/"revisions")&&fs::is_empty(store/"staging"),"no partial install");
    Check(InstallRevision(store,r,archive,error)&&InstallRevision(store,r,archive,error),"install and exact retry",error);
    Check(!InstallRevision(store,bad,archive,error),"conflicting receipt");
    auto second=r;second.revisionId="10000000-0000-0000-0000-000000000002";
    second.difficultyId="20000000-0000-0000-0000-000000000002";
    second.authoringDifficultyId=std::string(32,'b');
    second.chartSha256=content.difficulties.at(second.authoringDifficultyId).file.sha256;
    second.gameplaySha256=content.difficulties.at(second.authoringDifficultyId).gameplaySha256;
    Check(InstallRevision(store,second,{},error),"shared package second difficulty",error);
    Check(std::distance(fs::directory_iterator(store/"packages"),fs::directory_iterator{})==1 &&
        std::distance(fs::directory_iterator(store/"revisions"),fs::directory_iterator{})==2,"deduplication");
    Check(ListInstalledPublications(store,installed,error)&&installed.size()==1&&
        installed.front().difficulties[1].revisionId==second.revisionId,
        "bind second authoritative revision to existing index",error);
    Revision loaded;ValidatedPackage package;
    Check(MaterializeRevision(store,r.revisionId,stage,loaded,package,error)&&
        loaded.revisionId==r.revisionId&&package.difficulties.count(r.authoringDifficultyId)==1,"materialize",error);
    Check(!MaterializeRevision(store,second.revisionId,stage,loaded,package,error)&&loaded.revisionId==r.revisionId,
        "nonempty stage, unchanged output");
    fs::remove_all(stage);fs::create_directory(stage);
    Check(MaterializeRevision(store,second.revisionId,stage,loaded,package,error)&&loaded.revisionId==second.revisionId,
        "second difficulty materialize",error);
    fs::remove_all(stage);fs::create_directory(stage);
    manifest.title="Updated online";
    Check(EncodeSongSetManifest(manifest,m,error)&&Write(source/"set.locus.json",m),"update manifest",error);
    const auto newer=root/"updated.locuspack";
    ContentDigest newHash;
    PackageRevisionContent newContent;
    Check(ExportSongSetArchive(source,{chartFile,otherFile},newer,error)&&
        DescribePackageRevision(source,newContent,error)&&HashContentFile(newer,kMaxPackageBytes,newHash,error),
        "second archive",error);
    auto updated=r;
    updated.revisionId="10000000-0000-0000-0000-000000000003";
    updated.publicationId="40000000-0000-0000-0000-000000000002";
    updated.manifestSha256=newContent.manifest.sha256;
    updated.archive={newHash.bytes,newHash.sha256};
    Check(InstallRevision(store,updated,newer,error),"new revision install",error);
    Check(MaterializeRevision(store,r.revisionId,stage,loaded,package,error)&&package.manifest.title=="Online",
        "historical revision preserved",error);
    fs::remove_all(stage);fs::create_directory(stage);
    Check(MaterializeRevision(store,updated.revisionId,stage,loaded,package,error)&&package.manifest.title=="Updated online",
        "updated revision independently playable",error);
    fs::remove_all(stage);fs::create_directory(stage);
    const auto target=store/"packages"/(hash.sha256+".locuspack");
    auto corrupt=Read(target);corrupt.back()^=1;
    Check(Write(target,corrupt),"inject corrupt cache");
    Check(!MaterializeRevision(store,r.revisionId,stage,loaded,package,error)&&fs::is_empty(stage),"corrupt archive");
    Check(!PrepareInstalledChart(store,r.revisionId,r.authoringDifficultyId,error)&&
        fs::is_empty(store/"staging"),"offline preparation rejects tampered cache");
    Check(!InstallRevision(store,r,archive,error)&&Read(target)==corrupt,"no overwrite of corrupt immutable blob");
    Check(Read(songs/"edited.json")=="local editor draft"&&fs::is_empty(store/"staging"),"local isolation");
    return 0;
}
