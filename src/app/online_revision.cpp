#include "app/online_revision.h"
#include "app/atomic_move.h"
#include "app/atomic_text_file.h"
#include "app/exclusive_file_lock.h"
#include "app/path_containment.h"
#include "app/song_archive.h"
#include "core/chart_difficulty.h"
#include "core/chart_revision.h"
#include "core/replay.h"
#include "core/utf8.h"
#include <array>
#include "core/strict_json.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <fstream>

namespace locus::app::online {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
bool Hex(std::string_view value, std::size_t length) {
    return value.size() == length && std::all_of(value.begin(), value.end(),
        [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}
bool Uuid(std::string_view value) {
    if (value.size() != 36 || value == "00000000-0000-0000-0000-000000000000") return false;
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) { if (value[i] != '-') return false; }
        else if (!Hex(value.substr(i, 1), 1)) return false;
    }
    return true;
}
Json Encode(const Revision& r) {
    return {{"revisionId",r.revisionId},{"difficultyId",r.difficultyId},{"setId",r.setId},
        {"publicationId",r.publicationId},{"authoringDifficultyId",r.authoringDifficultyId},
        {"gameplaySha256",r.gameplaySha256},{"manifestSha256",r.manifestSha256},
        {"chartSha256",r.chartSha256},{"audioSha256",r.audioSha256},
        {"archiveSha256",r.archive.sha256},{"archiveBytes",r.archive.bytes},
        {"audioDurationMs",r.audioDurationMs},{"difficultyVersion",r.difficultyVersion}};
}
std::optional<Revision> Decode(std::string_view bytes, std::string_view expected) {
    if (!Uuid(expected) || bytes.empty() || bytes.size() > DescriptorLimit) return {};
    std::string error;
    if (!core::detail::ValidateJsonStructure(bytes,error)) return {};
    const auto j=Json::parse(bytes.begin(),bytes.end(),nullptr,false);
    if (!j.is_object() || j.size()!=13) return {};
    try {
        for (const char* key : {"archiveBytes","audioDurationMs","difficultyVersion"})
            if (!j.at(key).is_number_unsigned()) return {};
        const auto version=j.at("difficultyVersion").get<std::uint64_t>();
        if (version != core::kChartDifficultyVersion) return {};
        Revision r{j.at("revisionId").get<std::string>(),j.at("difficultyId").get<std::string>(),
            j.at("setId").get<std::string>(),j.at("publicationId").get<std::string>(),
            j.at("authoringDifficultyId").get<std::string>(),j.at("gameplaySha256").get<std::string>(),
            j.at("manifestSha256").get<std::string>(),j.at("chartSha256").get<std::string>(),
            j.at("audioSha256").get<std::string>(),
            {j.at("archiveBytes").get<std::uint64_t>(),j.at("archiveSha256").get<std::string>()},
            j.at("audioDurationMs").get<std::uint64_t>(),static_cast<int>(version)};
        if (r.revisionId!=expected || !ValidRevision(r)) return {};
        return r;
    } catch (const Json::exception&) { return {}; }
}
bool Fail(std::string& error, const char* message) { error=message; return false; }
bool Plain(const fs::path& path, fs::file_type type) {
    std::error_code ec;
    if (fs::symlink_status(path,ec).type()!=type || ec) return false;
#ifdef _WIN32
    const DWORD flags=GetFileAttributesW(path.c_str());
    if (flags==INVALID_FILE_ATTRIBUTES || (flags&FILE_ATTRIBUTE_REPARSE_POINT)) return false;
#endif
    return true;
}
bool Directory(const fs::path& path) {
    std::error_code ec;
    fs::create_directory(path,ec);
    return !ec && Plain(path,fs::file_type::directory);
}
bool Store(const fs::path& root, bool create, std::string& error) {
    if (!root.is_absolute() || !Plain(root.parent_path(),fs::file_type::directory))
        return Fail(error,"Invalid online store location.");
    if (create && !Directory(root)) return Fail(error,"Cannot create online store.");
    if (!Plain(root,fs::file_type::directory)) return Fail(error,"Invalid online store.");
    for (const auto* name : {"packages","revisions","staging"}) {
        const auto path=root/name;
        if ((create && !Directory(path)) || !Plain(path,fs::file_type::directory) ||
            !IsPathWithinDirectory(root,path)) return Fail(error,"Invalid online store directory.");
    }
    return true;
}
bool VerifiedArchive(const fs::path& path, const net::DownloadIdentity& identity, std::string& error) {
    std::error_code ec;
    if (!Plain(path,fs::file_type::regular) || fs::file_size(path,ec)!=identity.bytes || ec)
        return Fail(error,"Online archive size mismatch.");
    ContentDigest digest;
    if (!HashContentFile(path,identity.bytes,digest,error) ||
        digest.bytes!=identity.bytes || digest.sha256!=identity.sha256)
        return Fail(error,"Online archive hash mismatch.");
    return true;
}
bool ExtractVerified(const fs::path& archive, const Revision& r, const fs::path& stage,
                     ValidatedPackage& package, std::string& error, PackageRevisionContent* identity=nullptr) {
    std::error_code ec;
    if (!Plain(stage,fs::file_type::directory) || !fs::is_empty(stage,ec) || ec)
        return Fail(error,"Online extraction stage must be empty.");
    if (!VerifiedArchive(archive,r.archive,error) || !ExtractSongSetArchive(archive,stage,error)) return false;
    PackageRevisionContent content;
    ValidatedPackage validated;
    if (!DescribePackageRevision(stage,content,error,&validated)) return false;
    const auto chart=content.difficulties.find(r.authoringDifficultyId);
    if (content.manifest.sha256!=r.manifestSha256 || content.audio.sha256!=r.audioSha256 ||
        chart==content.difficulties.end() || chart->second.file.sha256!=r.chartSha256 ||
        chart->second.gameplaySha256!=r.gameplaySha256)
        return Fail(error,"Package does not match the server revision.");
    package=std::move(validated);
    if(identity) *identity=std::move(content);
    return true;
}
struct Stage {
    fs::path path;
    ~Stage() { if (!path.empty()) { std::error_code ec; fs::remove_all(path,ec); } }
    bool Open(const fs::path& root,const char* prefix="install-") {
        static std::atomic<std::uint64_t> sequence{0};
        for (int i=0;i<32;++i) {
            const auto stamp=std::chrono::steady_clock::now().time_since_epoch().count();
            const auto candidate=root/(prefix+std::to_string(stamp)+"-"+std::to_string(sequence++));
            std::error_code ec;
            if (fs::create_directory(candidate,ec)) { path=candidate; return true; }
            if (ec && ec!=std::errc::file_exists) return false;
        }
        return false;
    }
};
std::optional<Revision> ReadReceipt(const fs::path& path, std::string_view id) {
    std::error_code ec;
    if (!Plain(path,fs::file_type::regular)) return {};
    const auto bytes=fs::file_size(path,ec);
    if (ec || !bytes || bytes>DescriptorLimit) return {};
    std::ifstream in(path,std::ios::binary);
    std::string data(static_cast<std::size_t>(bytes),'\0');
    if (!in.read(data.data(),static_cast<std::streamsize>(data.size())) ||
        in.peek()!=std::char_traits<char>::eof() || in.bad()) return {};
    return Decode(data,id);
}
bool SameReceipt(const fs::path& path,const Revision& r) {
    const auto saved=ReadReceipt(path,r.revisionId);
    return saved && Encode(*saved)==Encode(r);
}
fs::path ArchivePath(const fs::path& root,const Revision& r) {
    return root/"packages"/(r.archive.sha256+".locuspack");
}
// Compact derived index keyed by archive digest. It contains no paths,
// credentials or authority to play online. Rebuild under the origin lock.
constexpr std::size_t InventoryLimit=2*1024*1024;
constexpr int InventoryVersion=3;
constexpr std::array<double core::ChartDifficulty::*,11> InventoryMetrics{{
    &core::ChartDifficulty::overall,&core::ChartDifficulty::speed,
    &core::ChartDifficulty::fingerStrain,&core::ChartDifficulty::rhythm,
    &core::ChartDifficulty::coordination,&core::ChartDifficulty::reading,
    &core::ChartDifficulty::stamina,&core::ChartDifficulty::peak,
    &core::ChartDifficulty::notesPerSecondPeak,&core::ChartDifficulty::keysPerSecondPeak,
    &core::ChartDifficulty::activeSeconds
}};
bool AdmitArchive(const fs::path&,const Revision&,bool,std::string&);
fs::path InventoryPath(const fs::path& root,const Revision& r) {
    return root/"inventory"/(r.archive.sha256+".json");
}
Json BuildInventory(const Revision& r,const ValidatedPackage& package,
                    const PackageRevisionContent& content) {
    Json items=Json::array();
    for(const auto& [id,entry]:package.difficulties){
        const auto& identity=content.difficulties.at(id);
        const auto rating=core::CalculateChartDifficulty(entry.chart.route,entry.chart.offsetSeconds);
        Json metrics=Json::array();
        for(const auto metric:InventoryMetrics)metrics.push_back(rating.*metric);
        items.push_back({{"id",id},{"title",entry.chart.title},
            {"gameplaySha256",identity.gameplaySha256},{"chartSha256",identity.file.sha256},
            {"notes",entry.chart.route.turns.size()},{"keys",rating.keyPresses},
            {"localRevision",core::ChartGameplayRevision(entry.chart)},{"rating",std::move(metrics)}});
    }
    return {{"version",InventoryVersion},{"difficultyVersion",core::kChartDifficultyVersion},
        {"archive",r.archive.sha256},{"manifest",r.manifestSha256},
        {"audio",r.audioSha256},{"title",package.manifest.title},
        {"artist",package.manifest.artist},{"mapper",package.manifest.mapper},
        {"tags",package.manifest.tags},{"bpm",package.manifest.bpm.value_or(120.0)},
        {"previewStartMs",package.manifest.previewStartMs},
        {"items",std::move(items)}};
}
bool DecodeInventory(const Json& j,const Revision& r,InstalledPublication& entry) {
    try {
        if(!j.is_object()||j.size()!=12||j.at("version")!=InventoryVersion||
            j.at("difficultyVersion")!=core::kChartDifficultyVersion||
            j.at("archive")!=r.archive.sha256||j.at("manifest")!=r.manifestSha256||
            j.at("audio")!=r.audioSha256)return false;
        auto title=j.at("title").get<std::string>(),artist=j.at("artist").get<std::string>();
        auto mapper=j.at("mapper").get<std::string>();
        const auto& tagsJson=j.at("tags");
        if(!tagsJson.is_array()||tagsJson.size()>kMaxSongSetTags||!j.at("bpm").is_number())return false;
        auto tags=tagsJson.get<std::vector<std::string>>();
        const double bpm=j.at("bpm").get<double>();
        if(!j.at("previewStartMs").is_number_integer())return false;
        const auto preview=j.at("previewStartMs").get<std::int64_t>();
        if(preview<0||preview>kMaxSongPreviewStartMs)return false;
        const auto& items=j.at("items");
        if(!std::isfinite(bpm)||bpm<=0||!ValidSongSetMapper(mapper)||!ValidSongSetTags(tags)||
            !core::utf8::ValidName(title,kMaxSongMetadataCharacters,kMaxSongMetadataBytes)||
            (!artist.empty()&&!core::utf8::ValidName(artist,kMaxSongMetadataCharacters,kMaxSongMetadataBytes))||
            !items.is_array()||items.empty()||items.size()>kMaxPackageEntries-2)return false;
        std::vector<InstalledDifficulty> difficulties;
        std::string previous;
        bool matched=false;
        for(const auto& item:items){
            if(!item.is_object()||item.size()!=8||!item.at("notes").is_number_unsigned()||
                !item.at("keys").is_number_unsigned())return false;
            InstalledDifficulty d{item.at("id").get<std::string>(),item.at("title").get<std::string>(),
                item.at("gameplaySha256").get<std::string>(),item.at("chartSha256").get<std::string>(),
                {},item.at("notes").get<std::size_t>()};
            d.localGameplayRevision=item.at("localRevision").get<std::string>();
            const auto keys=item.at("keys").get<std::uint64_t>();
            const auto& metrics=item.at("rating");
            if(!core::ValidDifficultyId(d.authoringId)||d.authoringId<=previous||
                !core::ValidDifficultyId(d.localGameplayRevision)||
                !core::utf8::ValidName(d.title,100,1024)||d.notes>65536||
                keys<d.notes||keys>2*d.notes||!metrics.is_array()||metrics.size()!=InventoryMetrics.size()||
                !Hex(d.gameplaySha256,64)||!Hex(d.chartSha256,64))return false;
            d.rating.notes=d.notes;
            d.rating.keyPresses=static_cast<std::size_t>(keys);
            for(std::size_t i=0;i<InventoryMetrics.size();++i){
                if(!metrics[i].is_number())return false;
                const auto value=metrics[i].get<double>();
                if(!std::isfinite(value)||value<0)return false;
                d.rating.*InventoryMetrics[i]=value;
            }
            previous=d.authoringId;
            if(d.authoringId==r.authoringDifficultyId){
                if(d.gameplaySha256!=r.gameplaySha256||d.chartSha256!=r.chartSha256)return false;
                matched=true;
            }
            difficulties.push_back(std::move(d));
        }
        if(!matched)return false;
        entry.title=std::move(title);entry.artist=std::move(artist);
        entry.mapper=std::move(mapper);entry.tags=std::move(tags);entry.bpm=bpm;entry.previewStartMs=static_cast<int>(preview);
        entry.difficulties=std::move(difficulties);
        return true;
    } catch(const Json::exception&){return false;}
}
bool ReadInventory(const fs::path& path,const Revision& r,InstalledPublication& entry) {
    std::error_code ec;
    if(!Plain(path.parent_path(),fs::file_type::directory)||!Plain(path,fs::file_type::regular))return false;
    const auto size=fs::file_size(path,ec);
    if(ec||!size||size>InventoryLimit)return false;
    std::ifstream in(path,std::ios::binary);
    std::string bytes(static_cast<std::size_t>(size),'\0'),error;
    if(!in.read(bytes.data(),static_cast<std::streamsize>(size))||
        in.peek()!=std::char_traits<char>::eof()||in.bad()||
        !core::detail::ValidateJsonStructure(bytes,error))return false;
    return DecodeInventory(Json::parse(bytes,nullptr,false),r,entry);
}
bool WriteInventory(const fs::path& root,const Revision& r,const ValidatedPackage& package,
                    const PackageRevisionContent& identity,std::string& error) {
    const auto folder=root/"inventory";
    if(!Directory(folder)||!IsPathWithinDirectory(root,folder))
        return Fail(error,"Invalid online inventory directory.");
    const auto bytes=BuildInventory(r,package,identity).dump();
    return (bytes.size()<=InventoryLimit&&AtomicReplaceTextFile(InventoryPath(root,r),bytes,error))||
        Fail(error,"Cannot publish online inventory.");
}
bool LoadInventory(const fs::path& root,InstalledPublication& entry,std::string& error) {
    const auto& r=entry.representative;
    if(ReadInventory(InventoryPath(root,r),r,entry))return true;
    if(!AdmitArchive(root,r,true,error))return false;
    Stage stage;
    if(!stage.Open(root/"staging"))return Fail(error,"Cannot allocate inventory recovery stage.");
    ValidatedPackage package;
    PackageRevisionContent identity;
    if(!ExtractVerified(ArchivePath(root,r),r,stage.path,package,error,&identity))return false;
    if(!WriteInventory(root,r,package,identity,error))return false;
    return ReadInventory(InventoryPath(root,r),r,entry)||
        Fail(error,"Invalid rebuilt inventory.");
}
// A new transfer holds the origin lock until commit. No live transfer-*
// directory can belong to another process; never touch install-* leases.
bool RecoverTransfers(const fs::path& root,std::string& error) {
    std::error_code ec;
    std::size_t inspected=0;
    for(fs::directory_iterator it(root/"staging",ec),end;!ec&&it!=end;it.increment(ec)){
        if(++inspected>OnlineArchiveCountLimit)return Fail(error,"Too many online staging entries.");
        const auto name=it->path().filename().u8string();
        if(name.rfind("transfer-",0)!=0)continue;
        const auto folder=it->path();
        if(!Plain(folder,fs::file_type::directory))return Fail(error,"Invalid download recovery directory.");
        const auto file=folder/"download.locuspack";
        for(fs::directory_iterator files(folder,ec),last;!ec&&files!=last;files.increment(ec))
            if(files->path()!=file||!Plain(file,fs::file_type::regular))
                return Fail(error,"Unexpected download recovery entry.");
        if(ec)return Fail(error,"Cannot inspect download recovery directory.");
        if(fs::exists(file,ec)&&!fs::remove(file,ec))return Fail(error,"Cannot retire interrupted transfer.");
        if(ec||!fs::remove(folder,ec)||ec)return Fail(error,"Cannot retire interrupted transfer.");
    }
    return !ec||Fail(error,"Cannot enumerate download staging.");
}
// Queue file uses the same exclusive origin lock as archive admission.
std::optional<fs::path> QueuePath(const fs::path& root,std::string_view owner) {
    if(!Uuid(owner))return {};
    const auto base=root/"download-queue",queue=base/std::string(owner);
    if(!Directory(base)||!Directory(queue)||!IsPathWithinDirectory(root,queue))return {};
    return queue/"pending.json";
}
std::optional<Revision> ReadDownload(const fs::path& path,const fs::path& root,std::string_view owner,bool& readable) {
    readable=false;
    std::error_code ec;
    const auto type=fs::symlink_status(path,ec).type();
    if(type==fs::file_type::not_found){readable=true;return {};}
    if(ec||!Plain(path,fs::file_type::regular))return {};
    const auto size=fs::file_size(path,ec);
    if(ec||!size||size>DescriptorLimit*2)return {};
    std::ifstream in(path,std::ios::binary);
    std::string bytes(static_cast<std::size_t>(size),'\0'),error;
    if(!in.read(bytes.data(),static_cast<std::streamsize>(size))||
        in.peek()!=std::char_traits<char>::eof()||in.bad()||
        !core::detail::ValidateJsonStructure(bytes,error))return {};
    try{
        const auto j=Json::parse(bytes,nullptr,false);
        if(!j.is_object()||j.size()!=4||j.at("version")!=1||
            j.at("owner").get<std::string>()!=owner||j.at("origin").get<std::string>()!=root.filename().u8string())return {};
        const auto& value=j.at("revision");
        auto r=Decode(value.dump(),value.at("revisionId").get<std::string>());
        readable=r.has_value();
        return r;
    }catch(const Json::exception&){return {};}
}
bool StageDownload(const fs::path& path,const fs::path& root,std::string_view owner,
    const Revision& revision,std::string& error) {
    bool readable=false;
    const auto saved=ReadDownload(path,root,owner,readable);
    if(!readable)return Fail(error,"Invalid download journal.");
    if(saved)return Encode(*saved)==Encode(revision)||Fail(error,"Another download is pending or descriptor changed.");
    const Json record={{"version",1},{"owner",std::string(owner)},{"origin",root.filename().u8string()},
        {"revision",Encode(revision)}};
    return AtomicCreateTextFile(path,record.dump(),error)==AtomicTextWriteStatus::Published;
}
bool AdmitArchive(const fs::path& root,const Revision& r,bool cached,std::string& error) {
    std::error_code ec;
    const auto space=fs::space(root,ec);
    if(ec)return Fail(error,"Cannot check online store capacity.");
    std::uint64_t stored=0;std::size_t count=0;
    // Existing verified content stays playable even when the cache is full.
    // Scan only on new archive admission, never on a cached launch.
    if(!cached){
        for(fs::directory_iterator it(root/"packages",ec),end;!ec&&it!=end;it.increment(ec)){
            const auto path=it->path();
            if(++count>OnlineArchiveCountLimit||!Plain(path,fs::file_type::regular)||
                path.extension()!=".locuspack"||!Hex(path.stem().u8string(),64))
                return Fail(error,"Invalid or full online archive cache.");
            const auto bytes=fs::file_size(path,ec);
            if(ec||bytes>net::MaxDownloadBytes||bytes>OnlineArchiveBudget-stored)
                return Fail(error,"Online archive budget exhausted.");
            stored+=bytes;
        }
        if(ec)return Fail(error,"Cannot enumerate online archive cache.");
    }
    return FitsArchiveBudget(space.available,stored,count,r.archive.bytes,cached)||
        Fail(error,"Insufficient online archive budget or free disk space.");
}
}
bool FitsArchiveBudget(std::uint64_t available,std::uint64_t stored,std::size_t count,
    std::uint64_t bytes,bool cached) noexcept {
    constexpr std::uint64_t reserve=64ULL*1024*1024;
    if(!bytes||bytes>net::MaxDownloadBytes)return false;
    // Store-only packages bound extracted bytes by archive size.
    if(available<reserve+bytes*(cached?1:2))return false;
    return cached||(count<OnlineArchiveCountLimit&&stored<=OnlineArchiveBudget&&
        bytes<=OnlineArchiveBudget-stored);
}
DownloadQueueSnapshot LoadPendingDownload(const fs::path& root,std::string_view owner) {
    std::string error;
    if(!Store(root,true,error))return {false,{}};
    ExclusiveFileLock lock;
    if(!lock.Open(root/"transfer.lock"))return {false,{}};
    const auto path=QueuePath(root,owner);
    if(!path)return {false,{}};
    bool readable=false;
    auto revision=ReadDownload(*path,root,owner,readable);
    return {readable,revision?std::optional<PendingDownload>{PendingDownload{std::move(*revision)}}:std::nullopt};
}
bool DiscardPendingDownload(const fs::path& root,std::string_view owner,std::string_view id) {
    std::string error;
    if(!Uuid(id)||!Store(root,true,error))return false;
    ExclusiveFileLock lock;
    if(!lock.Open(root/"transfer.lock"))return false;
    const auto path=QueuePath(root,owner);
    if(!path)return false;
    bool readable=false;
    const auto revision=ReadDownload(*path,root,owner,readable);
    if(!readable)return false;
    if(!revision)return true;
    if(revision->revisionId!=id)return false;
    std::error_code ec;
    return fs::remove(*path,ec)&&!ec;
}
bool ValidRevision(const Revision& r) {
    return Uuid(r.revisionId)&&Uuid(r.difficultyId)&&Uuid(r.setId)&&Uuid(r.publicationId)&&
        Hex(r.authoringDifficultyId,32)&&Hex(r.gameplaySha256,64)&&Hex(r.manifestSha256,64)&&
        Hex(r.chartSha256,64)&&Hex(r.audioSha256,64)&&net::ValidDownloadIdentity(r.archive)&&
        r.audioDurationMs>=1&&r.audioDurationMs<=86400000&&r.difficultyVersion==core::kChartDifficultyVersion;
}
std::optional<std::string> PackagePath(std::string_view id) {
    if (!Uuid(id)) return {};
    return "/api/v1/revisions/"+std::string(id)+"/package";
}
std::optional<Revision> ParseRevision(const net::HttpResult& response,std::string_view expectedId) {
    if (response.error!=net::HttpError::None || response.status!=200 ||
        (response.contentType!="application/json" && response.contentType!="application/json; charset=utf-8")) return {};
    return Decode(response.body,expectedId);
}
PreparedRevision::~PreparedRevision() {
    if (!stage_.empty()) {
        std::error_code ec;
        fs::remove_all(stage_,ec);
    }
}
bool InstallRevisionLocked(const fs::path& root,const Revision& r,const fs::path& archive,std::string& error,
                     const std::atomic_bool* cancel,std::unique_ptr<PreparedRevision>* prepared,bool consumeArchive) {
    if (cancel && cancel->load()) return Fail(error,"Install cancelled.");
    if (!ValidRevision(r) || !Store(root,true,error)) return Fail(error,"Invalid online revision or store.");
    const auto receipt=root/"revisions"/(r.revisionId+".json");
    const auto target=ArchivePath(root,r);
    std::error_code ec;
    if (fs::exists(receipt,ec) && !SameReceipt(receipt,r)) return Fail(error,"Conflicting immutable revision receipt.");
    if (ec) return Fail(error,"Cannot inspect revision receipt.");
    Stage stage;
    if (!stage.Open(root/"staging") || !Directory(stage.path/"files"))
        return Fail(error,"Cannot allocate online install stage.");
    const auto candidate=stage.path/"archive.locuspack";
    const bool cached=fs::exists(target,ec);
    if (ec) return Fail(error,"Cannot inspect cached archive.");
    if (!cached) {
        // Copy only after the bounded size check. No unbounded file allocation.
        if (!Plain(archive,fs::file_type::regular) || fs::file_size(archive,ec)!=r.archive.bytes || ec)
            return Fail(error,"Cannot stage downloaded archive.");
        if(consumeArchive){
            // The transfer is already flushed and exclusively owned.
            // Move rather than copy another full archive to the same volume.
            if(!IsPathWithinDirectory(root/"staging",archive)||!MovePathNoReplace(archive,candidate,ec))
                return Fail(error,"Cannot adopt downloaded archive.");
        }else if(!fs::copy_file(archive,candidate,fs::copy_options::none,ec)||ec)
            return Fail(error,"Cannot stage downloaded archive.");
    }
    ValidatedPackage validated;
    PackageRevisionContent identity;
    if (!ExtractVerified(cached?target:candidate,r,stage.path/"files",validated,error,&identity)) return false;
    // Publish the derived index before the receipt. Interrupted installs may
    // leave an unreferenced index, which is never enumerated by the library.
    InstalledPublication indexed;
    if(!ReadInventory(InventoryPath(root,r),r,indexed)&&
        !WriteInventory(root,r,validated,identity,error))return false;
    std::unique_ptr<PreparedRevision> lease;
    if (prepared) {
        // DescribePackageRevision already applied authoritative set timing.
        // Preserve only the selected chart, not every difficulty's notes.
        auto selected=validated.difficulties.find(r.authoringDifficultyId);
        if (selected==validated.difficulties.end() ||
            !core::PrepareChartForSong(selected->second.chart,r.audioDurationMs/1000.0,error))
            return Fail(error,"Online chart is not playable at the server duration.");
        lease.reset(new PreparedRevision);
        lease->revision_=r;
        lease->chart_=std::move(selected->second.chart);
        lease->audio_=std::move(validated.audio);
        lease->title_=std::move(validated.manifest.title);
        lease->artist_=std::move(validated.manifest.artist);
        if (!validated.manifest.backgroundFile.empty())
            lease->background_=stage.path/"files"/fs::u8path(validated.manifest.backgroundFile);
    }
    if (cancel && cancel->load()) return Fail(error,"Install cancelled.");
    if (!cached && !MovePathNoReplace(candidate,target,ec)) {
        // A competing installer may have committed the same immutable blob.
        if (!VerifiedArchive(target,r.archive,error)) return false;
    }
    if (cancel && cancel->load()) return Fail(error,"Install cancelled.");
    const auto status=AtomicCreateTextFile(receipt,Encode(r).dump(),error);
    if (status!=AtomicTextWriteStatus::Published &&
        !(status==AtomicTextWriteStatus::AlreadyExists && SameReceipt(receipt,r)))
        return Fail(error,"Cannot commit immutable revision receipt.");
    if (cancel && cancel->load()) return Fail(error,"Install cancelled.");
    if (lease) {
        lease->stage_.swap(stage.path);
        *prepared=std::move(lease);
    }
    error.clear();
    return true;
}
bool InstallRevision(const fs::path& root,const Revision& r,const fs::path& archive,std::string& error,
                     const std::atomic_bool* cancel,std::unique_ptr<PreparedRevision>* prepared) {
    if(!ValidRevision(r)||!Store(root,true,error))return Fail(error,"Invalid online revision or store.");
    ExclusiveFileLock lock;
    if(!lock.Open(root/"transfer.lock"))return Fail(error,"Online transfer already active.");
    std::error_code ec;
    const bool cached=fs::exists(ArchivePath(root,r),ec);
    if(ec||!AdmitArchive(root,r,cached,error))return false;
    return InstallRevisionLocked(root,r,archive,error,cancel,prepared,false);
}
bool ValidatePlaybackDuration(const PreparedRevision& prepared,double actualSeconds,std::string& error) {
    if (!std::isfinite(actualSeconds) || actualSeconds<=0 ||
        std::abs(actualSeconds*1000.0-static_cast<double>(prepared.Identity().audioDurationMs))>1.0)
        return Fail(error,"Audio decoder duration disagrees with the server.");
    error.clear();
    return true;
}
std::optional<std::string> StoreKeyForOrigin(std::string_view origin) {
    const auto parsed=net::ParseHttpsOrigin(origin);
    if(!parsed)return {};
    auto host=parsed->host;
    for(auto& c:host)if(c>='A'&&c<='Z')c=static_cast<char>(c+('a'-'A'));
    return HashContentBytes("https://"+host+":"+std::to_string(parsed->port));
}
std::optional<fs::path> StoreForOrigin(const fs::path& parent,std::string_view origin) {
    const auto key=StoreKeyForOrigin(origin);
    if(!key||!parent.is_absolute()||!Plain(parent,fs::file_type::directory))return {};
    const auto base=parent/"Online";
    if(!Directory(base)||!IsPathWithinDirectory(parent,base))return {};
    const auto root=base/(*key);
    std::string error;
    if (!Store(root,true,error)||!IsPathWithinDirectory(base,root)) return {};
    return root;
}
namespace {
FetchStatus TransportStatus(const net::HttpResult& result) {
    if (result.error==net::HttpError::Cancelled) return FetchStatus::Cancelled;
    if (result.error==net::HttpError::IntegrityMismatch || result.error==net::HttpError::InvalidResponse ||
        result.error==net::HttpError::ResponseTooLarge || result.error==net::HttpError::UnsupportedEncoding)
        return FetchStatus::IntegrityFailed;
    if (result.error==net::HttpError::LocalIo) return FetchStatus::LocalFailure;
    if (result.error!=net::HttpError::None) return FetchStatus::TransportFailed;
    switch(result.status) {
    case 200: return FetchStatus::Success;
    case 401: case 403: return FetchStatus::Unauthorized;
    case 404: return FetchStatus::Unavailable;
    case 429: return FetchStatus::RateLimited;
    default: return FetchStatus::TransportFailed;
    }
}
}
namespace {
FetchStatus FetchRevisionImpl(RevisionSource& source,const fs::path& root,std::string_view id,
                              const std::atomic_bool& cancel,std::unique_ptr<PreparedRevision>* prepared,const MapProgress& progress,std::string_view owner) {
    if(progress)progress({TransferPhase::Resolving,0,0});
    if (cancel.load()) return FetchStatus::Cancelled;
    const auto path=PackagePath(id);
    if (!path) return FetchStatus::InvalidDescriptor;
    const auto response=source.Describe(*path,cancel);
    if (cancel.load()) return FetchStatus::Cancelled;
    const auto status=TransportStatus(response);
    if (status!=FetchStatus::Success) return status;
    const auto revision=ParseRevision(response,id);
    if (!revision) return FetchStatus::InvalidDescriptor;
    std::string error;
    if (!Store(root,true,error)) return FetchStatus::LocalFailure;
    ExclusiveFileLock lock;
    if(!lock.Open(root/"transfer.lock"))return FetchStatus::LocalFailure;
    if(!RecoverTransfers(root,error))return FetchStatus::LocalFailure;
    std::optional<fs::path> queue;
    if(!owner.empty()){
        queue=QueuePath(root,owner);
        // Freeze the descriptor before any archive bytes can arrive.
        if(!queue||!StageDownload(*queue,root,owner,*revision,error))return FetchStatus::LocalFailure;
    }
    std::error_code ec;
    const bool cached=fs::exists(ArchivePath(root,*revision),ec);
    if(ec||!AdmitArchive(root,*revision,cached,error))return FetchStatus::LocalFailure;
    Stage download;
    fs::path archive;
    if (!cached) {
        if (!download.Open(root/"staging","transfer-")) return FetchStatus::LocalFailure;
        archive=download.path/"download.locuspack";
        if(progress)progress({TransferPhase::Downloading,0,revision->archive.bytes});
        const auto result=source.Download(*path+"/archive",revision->archive,archive,cancel,
            [&](std::uint64_t received,std::uint64_t total){
                if(progress)progress({TransferPhase::Downloading,received,total});
            });
        if (cancel.load()) return FetchStatus::Cancelled;
        const auto received=TransportStatus(result);
        if (received!=FetchStatus::Success) return received;
    }
    if (cancel.load()) return FetchStatus::Cancelled;
    if(progress)progress({TransferPhase::Verifying,revision->archive.bytes,revision->archive.bytes});
    const bool installed=InstallRevisionLocked(root,*revision,archive,error,&cancel,prepared,true);
    if (cancel.load()) {
        if (prepared) prepared->reset();
        return FetchStatus::Cancelled;
    }
    // Validation/storage faults fail closed; never automatically replace a
    // corrupt cached object. Detailed internal paths do not enter UI.
    if(!installed)return FetchStatus::LocalFailure;
    if(queue&&(!fs::remove(*queue,ec)||ec))return FetchStatus::LocalFailure;
    return FetchStatus::Success;
}
}
FetchStatus FetchRevision(RevisionSource& source,const fs::path& root,std::string_view id,
                          const std::atomic_bool& cancel,const MapProgress& progress,std::string_view owner) {
    return FetchRevisionImpl(source,root,id,cancel,nullptr,progress,owner);
}
PrepareResult PrepareRevision(RevisionSource& source,const fs::path& root,std::string_view id,
                              const std::atomic_bool& cancel) {
    PrepareResult result;
    result.status=FetchRevisionImpl(source,root,id,cancel,&result.lease,{},{});
    if (result.status!=FetchStatus::Success) result.lease.reset();
    return result;
}
FetchStatus DownloadReplayBytes(RevisionSource& source,const fs::path& root,
    std::string_view path,const net::DownloadIdentity& expected,const std::atomic_bool& cancel,std::string& bytes){
    if(cancel.load())return FetchStatus::Cancelled;
    if(!net::ValidRequestPath(path)||!net::ValidDownloadIdentity(expected)||
        expected.bytes>core::kMaxReplayBytes||expected.bytes<core::kReplayHeaderBytes+core::kReplayEventBytes)
        return FetchStatus::InvalidDescriptor;
    std::string error;
    if(!Store(root,false,error))return FetchStatus::LocalFailure;
    Stage stage;
    if(!stage.Open(root/"staging","replay-"))return FetchStatus::LocalFailure;
    const auto target=stage.path/"score.replay";
    const auto status=TransportStatus(source.Download(path,expected,target,cancel,{}));
    if(status!=FetchStatus::Success)return status;
    if(cancel.load())return FetchStatus::Cancelled;
    std::error_code ec;
    if(!Plain(target,fs::file_type::regular)||fs::file_size(target,ec)!=expected.bytes||ec)
        return FetchStatus::IntegrityFailed;
    std::ifstream in(target,std::ios::binary);
    std::string candidate(static_cast<std::size_t>(expected.bytes),'\0');
    if(!in.read(candidate.data(),static_cast<std::streamsize>(candidate.size()))||
        in.peek()!=std::char_traits<char>::eof()||in.bad())return FetchStatus::LocalFailure;
    if(HashContentBytes(candidate)!=expected.sha256)return FetchStatus::IntegrityFailed;
    if(cancel.load())return FetchStatus::Cancelled;
    bytes=std::move(candidate);return FetchStatus::Success;
}
std::optional<Revision> FindCachedRevision(const fs::path& root,std::string_view id) {
    std::string error;
    if(!Uuid(id)||!Store(root,false,error))return {};
    const auto saved=ReadReceipt(root/"revisions"/(std::string(id)+".json"),id);
    if(!saved)return {};
    const auto archive=ArchivePath(root,*saved);
    std::error_code ec;
    if(!Plain(archive,fs::file_type::regular)||fs::file_size(archive,ec)!=saved->archive.bytes||ec)return {};
    return saved;
}
bool ListInstalledPublications(const fs::path& root,
    std::vector<InstalledPublication>& publications,std::string& error) {
    if (!Store(root,false,error)) return false;
    ExclusiveFileLock lock;
    if(!lock.Open(root/"transfer.lock"))return Fail(error,"Online transfer already active.");
    std::map<std::string,InstalledPublication> grouped;
    std::map<std::string,Revision> receipts;
    std::error_code ec;
    std::size_t count=0;
    constexpr auto receiptLimit=OnlineArchiveCountLimit*(kMaxPackageEntries-2);
    for(fs::directory_iterator it(root/"revisions",ec),end;!ec&&it!=end;it.increment(ec)){
        const auto path=it->path();
        if(++count>receiptLimit) return Fail(error,"Too many installed revision receipts.");
        // Atomic text publication may leave temporary files after a crash.
        if(path.extension()!=".json") continue;
        const auto id=path.stem().u8string();
        const auto saved=ReadReceipt(path,id);
        if(!saved) return Fail(error,"Invalid installed revision receipt.");
        const auto archive=ArchivePath(root,*saved);
        if(!Plain(archive,fs::file_type::regular)||
            fs::file_size(archive,ec)!=saved->archive.bytes||ec)
            return Fail(error,"Missing or incomplete installed archive.");
        auto [entry,inserted]=grouped.try_emplace(saved->publicationId,
            InstalledPublication{*saved,{}});
        const auto& first=entry->second.representative;
        if(!inserted&&(first.setId!=saved->setId||
            first.archive.sha256!=saved->archive.sha256||
            first.archive.bytes!=saved->archive.bytes||
            first.manifestSha256!=saved->manifestSha256||
            first.audioSha256!=saved->audioSha256||
            first.audioDurationMs!=saved->audioDurationMs||
            first.difficultyVersion!=saved->difficultyVersion))
            return Fail(error,"Conflicting installed publication receipts.");
        entry->second.knownRevisionIds.push_back(id);
        receipts.emplace(id,*saved);
    }
    if(ec) return Fail(error,"Cannot enumerate installed revisions.");
    std::vector<InstalledPublication> result;
    result.reserve(grouped.size());
    for(auto& [id,entry]:grouped){
        if(entry.knownRevisionIds.size()>kMaxPackageEntries-2)
            return Fail(error,"Too many revisions in installed publication.");
        if(!LoadInventory(root,entry,error))return false;
        for(const auto& revisionId:entry.knownRevisionIds){
            const auto& saved=receipts.at(revisionId);
            auto it=std::lower_bound(entry.difficulties.begin(),entry.difficulties.end(),
                saved.authoringDifficultyId,[](const auto& d,const auto& id){return d.authoringId<id;});
            if(it==entry.difficulties.end()||it->authoringId!=saved.authoringDifficultyId||
                it->gameplaySha256!=saved.gameplaySha256||it->chartSha256!=saved.chartSha256||
                !it->revisionId.empty())return Fail(error,"Conflicting installed difficulty identity.");
            it->revisionId=revisionId;
        }
        std::sort(entry.knownRevisionIds.begin(),entry.knownRevisionIds.end());
        result.push_back(std::move(entry));
    }
    publications=std::move(result);
    error.clear();
    return true;
}
bool ListInstalledOrigins(const fs::path& parent,std::vector<InstalledOrigin>& origins,
    std::size_t& skipped,std::string& error,const std::atomic_bool* cancel) {
    if(!parent.is_absolute()||!Plain(parent,fs::file_type::directory))
        return Fail(error,"Invalid online inventory parent.");
    const auto base=parent/"Online";
    std::error_code ec;
    const auto type=fs::symlink_status(base,ec).type();
    if(type==fs::file_type::not_found){
        origins.clear();skipped=0;error.clear();return true;
    }
    if(ec||!Plain(base,fs::file_type::directory)||!IsPathWithinDirectory(parent,base))
        return Fail(error,"Invalid online inventory root.");
    std::vector<InstalledOrigin> result;
    std::size_t rejected=0,visited=0,charts=0;
    for(fs::directory_iterator it(base,ec),end;!ec&&it!=end;it.increment(ec)){
        if(cancel&&cancel->load())return Fail(error,"Online inventory cancelled.");
        if(++visited>64)return Fail(error,"Too many online origin directories.");
        const auto root=it->path();
        if(!Hex(root.filename().u8string(),64)||!Plain(root,fs::file_type::directory)){
            ++rejected;continue;
        }
        InstalledOrigin origin{root,{}};
        std::string reason;
        if(!ListInstalledPublications(root,origin.publications,reason)){
            ++rejected;continue;
        }
        for(const auto& publication:origin.publications){
            if(publication.difficulties.size()>100000-charts)
                return Fail(error,"Online inventory chart limit exceeded.");
            charts+=publication.difficulties.size();
        }
        if(!origin.publications.empty())result.push_back(std::move(origin));
    }
    if(ec)return Fail(error,"Cannot enumerate online origin directories.");
    if(cancel&&cancel->load())return Fail(error,"Online inventory cancelled.");
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.root<b.root;});
    origins=std::move(result);skipped=rejected;error.clear();return true;
}
PreparedOfflineChart::~PreparedOfflineChart() {
    if(!stage_.empty()){
        std::error_code ec;
        fs::remove_all(stage_,ec);
    }
}
std::unique_ptr<PreparedOfflineChart> PrepareInstalledChart(
    const fs::path& root,std::string_view representativeRevision,std::string_view authoringId,
    std::string& error,const std::atomic_bool* cancel) {
    if(cancel&&cancel->load()){Fail(error,"Offline preparation cancelled.");return {};}
    if(!Uuid(representativeRevision)||!core::ValidDifficultyId(authoringId)||!Store(root,false,error)){
        Fail(error,"Invalid installed chart identity or store.");return {};
    }
    const auto saved=ReadReceipt(root/"revisions"/(std::string(representativeRevision)+".json"),
        representativeRevision);
    if(!saved){Fail(error,"Missing or invalid installed revision receipt.");return {};}
    // Share admission with downloads, but retain only a private extraction
    // after preparation. The lease cannot be mistaken for an online attempt.
    ExclusiveFileLock lock;
    if(!lock.Open(root/"transfer.lock")){Fail(error,"Online transfer already active.");return {};}
    if(!AdmitArchive(root,*saved,true,error))return {};
    Stage stage;
    if(!stage.Open(root/"staging")){Fail(error,"Cannot allocate offline preparation stage.");return {};}
    ValidatedPackage package;
    PackageRevisionContent identity;
    if(!ExtractVerified(ArchivePath(root,*saved),*saved,stage.path,package,error,&identity))return {};
    if(cancel&&cancel->load()){Fail(error,"Offline preparation cancelled.");return {};}
    const auto selected=package.difficulties.find(std::string(authoringId));
    if(selected==package.difficulties.end()){Fail(error,"Difficulty not present in installed archive.");return {};}
    if(!core::PrepareChartForSong(selected->second.chart,saved->audioDurationMs/1000.0,error))return {};
    if(cancel&&cancel->load()){Fail(error,"Offline preparation cancelled.");return {};}
    std::unique_ptr<PreparedOfflineChart> lease(new PreparedOfflineChart);
    lease->chart_=std::move(selected->second.chart);
    lease->audio_=std::move(package.audio);
    lease->title_=std::move(package.manifest.title);
    lease->artist_=std::move(package.manifest.artist);
    lease->gameplaySha256_=identity.difficulties.at(std::string(authoringId)).gameplaySha256;
    lease->audioDurationMs_=saved->audioDurationMs;
    if(!package.manifest.backgroundFile.empty())
        lease->background_=stage.path/fs::u8path(package.manifest.backgroundFile);
    lease->stage_.swap(stage.path);
    error.clear();
    return lease;
}
bool ReadInstalledCharts(const fs::path& root,std::string_view id,
    std::map<std::string,core::LoadedChart>& charts,std::string& error,
    const std::atomic_bool* cancel) {
    if(cancel&&cancel->load())return Fail(error,"Installed chart read cancelled.");
    if(!Uuid(id)||!Store(root,false,error))return Fail(error,"Invalid installed publication.");
    ExclusiveFileLock lock;
    if(!lock.Open(root/"transfer.lock"))return Fail(error,"Online transfer already active.");
    const auto saved=ReadReceipt(root/"revisions"/(std::string(id)+".json"),id);
    if(!saved)return Fail(error,"Missing or invalid installed revision receipt.");
    if(!AdmitArchive(root,*saved,true,error))return false;
    Stage stage;
    if(!stage.Open(root/"staging"))return Fail(error,"Cannot allocate installed chart stage.");
    ValidatedPackage package;
    if(!ExtractVerified(ArchivePath(root,*saved),*saved,stage.path,package,error))return false;
    std::map<std::string,core::LoadedChart> result;
    for(auto& [authoringId,entry]:package.difficulties){
        if(cancel&&cancel->load())return Fail(error,"Installed chart read cancelled.");
        result.emplace(authoringId,std::move(entry.chart));
    }
    charts=std::move(result);error.clear();return true;
}
bool MaterializeRevision(const fs::path& root,std::string_view id,const fs::path& stage,
                         Revision& revision,ValidatedPackage& package,std::string& error) {
    if (!Uuid(id)||!Store(root,false,error)||!stage.is_absolute()||
        IsPathWithinDirectory(root,stage)||IsPathWithinDirectory(stage,root))
        return Fail(error,"Invalid revision materialization paths.");
    std::error_code ec;
    if (fs::equivalent(root,stage,ec) || ec) return Fail(error,"Invalid revision stage.");
    const auto saved=ReadReceipt(root/"revisions"/(std::string(id)+".json"),id);
    if (!saved) return Fail(error,"Missing or invalid online revision receipt.");
    ValidatedPackage validated;
    if (!ExtractVerified(ArchivePath(root,*saved),*saved,stage,validated,error)) return false;
    revision=*saved;
    package=std::move(validated);
    error.clear();
    return true;
}
}
