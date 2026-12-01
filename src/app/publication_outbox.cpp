#include "app/publication_outbox.h"
#include "app/atomic_move.h"
#include "app/atomic_text_file.h"
#include "app/path_containment.h"
#include "core/strict_json.h"
#include "core/utf8.h"
#include <fstream>
#ifndef _WIN32
#include <sys/file.h>
#include <sys/stat.h>
#endif

namespace locus::app::online {
namespace {
namespace fs=std::filesystem;
using Json=nlohmann::json;
constexpr std::size_t MetadataLimit=16384;
bool Fail(std::string& error,const char* message){error=message;return false;}
bool Plain(const fs::path& path,fs::file_type type){
    std::error_code ec;
    if(fs::symlink_status(path,ec).type()!=type||ec)return false;
#ifdef _WIN32
    const auto flags=GetFileAttributesW(path.c_str());
    if(flags==INVALID_FILE_ATTRIBUTES||(flags&FILE_ATTRIBUTE_REPARSE_POINT))return false;
#endif
    return true;
}
bool Missing(const fs::path& path){
    std::error_code ec;
    return fs::symlink_status(path,ec).type()==fs::file_type::not_found;
}
bool Directory(const fs::path& path){
    std::error_code ec;fs::create_directory(path,ec);
    return !ec&&Plain(path,fs::file_type::directory);
}
// Independent of the login credential lease: an export may finish after
// logout. Serialize disk mutations even across desktop processes.
class QueueLock {
public:
    QueueLock()=default;
    QueueLock(const QueueLock&)=delete;
    ~QueueLock(){
#ifdef _WIN32
        if(handle_!=INVALID_HANDLE_VALUE)CloseHandle(handle_);
#else
        if(fd_>=0)::close(fd_);
#endif
    }
    bool Open(const fs::path& path){
#ifdef _WIN32
        handle_=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        BY_HANDLE_FILE_INFORMATION info{};
        return handle_!=INVALID_HANDLE_VALUE&&GetFileInformationByHandle(handle_,&info)&&
            !(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY));
#else
        fd_=::open(path.c_str(),O_CREAT|O_RDWR|O_NOFOLLOW|O_CLOEXEC,0600);
        struct stat info{};
        return fd_>=0&&::fstat(fd_,&info)==0&&S_ISREG(info.st_mode)&&::flock(fd_,LOCK_EX|LOCK_NB)==0;
#endif
    }
private:
#ifdef _WIN32
    HANDLE handle_=INVALID_HANDLE_VALUE;
#else
    int fd_=-1;
#endif
};
bool Scope(const fs::path& data,std::string_view origin,std::string_view owner,
    fs::path& queue,std::string& originKey,QueueLock& lock,std::string& error){
    if(!PackagePath(owner))return Fail(error,"Invalid publication owner.");
    const auto root=StoreForOrigin(data,origin);
    if(!root)return Fail(error,"Publication origin store unavailable.");
    originKey=root->filename().u8string();
    const auto base=*root/"publication-outbox";
    queue=base/std::string(owner);
    if(!Directory(base)||!Directory(queue)||!IsPathWithinDirectory(*root,queue))
        return Fail(error,"Invalid publication queue path.");
    if(!lock.Open(queue/"queue.lock"))return Fail(error,"Publication queue is busy or inaccessible.");
    return true;
}
bool ValidDraft(const PublicationDraft& d){
    return PackagePath(d.playerId)&&OwnerSetPath(d.authoringId)&&
        core::utf8::ValidName(d.title,1024,1024)&&
        d.setId.has_value()==d.basePublicationId.has_value()&&
        (!d.setId||(PackagePath(*d.setId)&&PackagePath(*d.basePublicationId)));
}
bool Same(const PendingPublication& a,const PendingPublication& b){
    return a.draft.playerId==b.draft.playerId&&a.draft.authoringId==b.draft.authoringId&&
        a.draft.title==b.draft.title&&a.draft.setId==b.draft.setId&&
        a.draft.basePublicationId==b.draft.basePublicationId&&
        a.request.requestId==b.request.requestId&&a.request.archive.bytes==b.request.archive.bytes&&
        a.request.archive.sha256==b.request.archive.sha256&&
        a.request.expectedSetId==b.request.expectedSetId&&
        a.request.expectedBasePublicationId==b.request.expectedBasePublicationId&&a.archive==b.archive;
}
Json Encode(const PendingPublication& p,std::string_view originKey){
    return {{"version",1},{"originKey",std::string(originKey)},{"playerId",p.draft.playerId},
        {"authoringId",p.draft.authoringId},{"title",p.draft.title},
        {"setId",p.draft.setId?Json(*p.draft.setId):Json(nullptr)},
        {"basePublicationId",p.draft.basePublicationId?Json(*p.draft.basePublicationId):Json(nullptr)},
        {"requestId",p.request.requestId},{"archiveBytes",p.request.archive.bytes},
        {"archiveSha256",p.request.archive.sha256}};
}
bool ReadSmall(const fs::path& path,std::string& bytes){
    std::error_code ec;
    if(!Plain(path,fs::file_type::regular))return false;
    const auto size=fs::file_size(path,ec);
    if(ec||size==0||size>MetadataLimit)return false;
    std::ifstream in(path,std::ios::binary);
    bytes.resize(static_cast<std::size_t>(size));
    return static_cast<bool>(in.read(bytes.data(),static_cast<std::streamsize>(size)))&&
        in.peek()==std::char_traits<char>::eof()&&!in.bad();
}
bool Read(const fs::path& folder,std::string_view originKey,std::string_view owner,
    PendingPublication& result,bool verify,std::string& error){
    if(!Plain(folder,fs::file_type::directory))return Fail(error,"Invalid pending publication directory.");
    std::string bytes;
    if(!ReadSmall(folder/"record.json",bytes)||!core::detail::ValidateJsonStructure(bytes,error))
        return Fail(error,"Invalid publication record.");
    const auto j=Json::parse(bytes,nullptr,false);
    PendingPublication p;
    try{
        if(!j.is_object()||j.size()!=10||!j.at("version").is_number_unsigned()||
            j.at("version")!=1||j.at("originKey").get<std::string>()!=originKey||
            !j.at("archiveBytes").is_number_unsigned())return Fail(error,"Unsupported publication record.");
        p.draft={j.at("playerId").get<std::string>(),j.at("authoringId").get<std::string>(),
            j.at("title").get<std::string>(),{}, {}};
        if(!j.at("setId").is_null())p.draft.setId=j.at("setId").get<std::string>();
        if(!j.at("basePublicationId").is_null())p.draft.basePublicationId=j.at("basePublicationId").get<std::string>();
        p.request={j.at("requestId").get<std::string>(),{j.at("archiveBytes").get<std::uint64_t>(),
            j.at("archiveSha256").get<std::string>()},p.draft.setId,p.draft.basePublicationId};
    }catch(const Json::exception&){return Fail(error,"Invalid publication record fields.");}
    p.archive=folder/"map.locuspack";
    const auto pause=folder/"paused";
    p.paused=!Missing(pause);
    std::error_code ec;
    if(p.draft.playerId!=owner||!ValidDraft(p.draft)||!ValidPublicationRequest(p.request)||
        !Plain(p.archive,fs::file_type::regular)||fs::file_size(p.archive,ec)!=p.request.archive.bytes||ec||
        (p.paused&&!Plain(pause,fs::file_type::regular)))
        return Fail(error,"Publication record scope or archive mismatch.");
    if(verify){
        ContentDigest digest;
        if(!HashContentFile(p.archive,p.request.archive.bytes,digest,error)||
            digest.bytes!=p.request.archive.bytes||digest.sha256!=p.request.archive.sha256)
            return Fail(error,"Pending archive integrity check failed.");
    }
    result=std::move(p);error.clear();return true;
}
// Only fixed, exclusively owned work directories are cleaned. Refuse
// reparse points, nested directories or unknown files instead of recursing.
bool Clean(const fs::path& folder,std::string& error){
    if(Missing(folder))return true;
    if(!Plain(folder,fs::file_type::directory))return Fail(error,"Invalid publication work directory.");
    std::error_code ec;
    std::vector<fs::path> files;
    for(fs::directory_iterator it(folder,ec),end;!ec&&it!=end;it.increment(ec)){
        const auto name=it->path().filename().u8string();
        if(files.size()>=8||!Plain(it->path(),fs::file_type::regular)||
            (name!="map.locuspack"&&name!="record.json"&&name!="paused"&&
             name.rfind("map.locuspack.tmp-",0)!=0&&name.rfind("record.json.tmp-",0)!=0&&
             name.rfind("paused.tmp-",0)!=0))
            return Fail(error,"Unexpected publication work files.");
        files.push_back(it->path());
    }
    if(ec)return Fail(error,"Cannot inspect publication work files.");
    for(const auto& file:files)if(!fs::remove(file,ec)||ec)return Fail(error,"Cannot clean publication work file.");
    return fs::remove(folder,ec)&&!ec?true:Fail(error,"Cannot clean publication work directory.");
}
bool Cleanup(const fs::path& queue,std::string& error){
    return Clean(queue/"staging",error)&&Clean(queue/"retired",error);
}
bool FlushArchive(const fs::path& path){
#ifdef _WIN32
    HANDLE h=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(h==INVALID_HANDLE_VALUE)return false;
    const bool flushed=FlushFileBuffers(h)!=FALSE;
    return CloseHandle(h)&&flushed;
#else
    const int fd=::open(path.c_str(),O_RDWR|O_NOFOLLOW|O_CLOEXEC);
    if(fd<0)return false;
    const bool flushed=::fsync(fd)==0;
    return ::close(fd)==0&&flushed;
#endif
}
}
bool LoadPublication(const fs::path& data,std::string_view origin,std::string_view owner,
    std::optional<PendingPublication>& result,std::string& error){
    fs::path queue;std::string key;QueueLock lock;
    if(!Scope(data,origin,owner,queue,key,lock,error)||!Cleanup(queue,error))return false;
    if(Missing(queue/"pending")){result.reset();error.clear();return true;}
    PendingPublication p;
    if(!Read(queue/"pending",key,owner,p,true,error))return false;
    result=std::move(p);return true;
}
bool StagePublication(const fs::path& data,std::string_view origin,const PublicationDraft& draft,
    std::string_view requestId,const PublicationExporter& exportArchive,PendingPublication& result,std::string& error){
    if(!ValidDraft(draft)||!PublicationPath(requestId)||!exportArchive)
        return Fail(error,"Invalid publication draft.");
    fs::path queue;std::string key;QueueLock lock;
    if(!Scope(data,origin,draft.playerId,queue,key,lock,error)||!Cleanup(queue,error))return false;
    if(!Missing(queue/"pending"))return Fail(error,"A publication is already pending for this account.");
    const auto stage=queue/"staging";
    if(!Directory(stage))return Fail(error,"Cannot allocate publication stage.");
    PendingPublication p{draft,{std::string(requestId),{},draft.setId,draft.basePublicationId},stage/"map.locuspack",false};
    ContentDigest digest;
    if(!exportArchive(p.archive,error)||!Plain(p.archive,fs::file_type::regular)||
        !HashContentFile(p.archive,net::MaxDownloadBytes,digest,error)||!FlushArchive(p.archive)){
        if(error.empty())error="Cannot commit publication archive.";
        std::string ignored;Clean(stage,ignored);return false;
    }
    p.request.archive={digest.bytes,std::move(digest.sha256)};
    if(!ValidPublicationRequest(p.request)||
        AtomicCreateTextFile(stage/"record.json",Encode(p,key).dump(),error)!=AtomicTextWriteStatus::Published){
        std::string ignored;Clean(stage,ignored);return Fail(error,"Cannot commit publication record.");
    }
    std::error_code ec;
    if(!MovePathNoReplace(stage,queue/"pending",ec))return Fail(error,"Cannot publish pending archive.");
    p.archive=queue/"pending"/"map.locuspack";
    result=std::move(p);error.clear();return true;
}
bool SetPublicationPaused(const fs::path& data,std::string_view origin,const PendingPublication& expected,
    bool paused,std::string& error){
    fs::path queue;std::string key;QueueLock lock;PendingPublication found;
    if(!Scope(data,origin,expected.draft.playerId,queue,key,lock,error)||
        !Read(queue/"pending",key,expected.draft.playerId,found,false,error))return false;
    if(!Same(found,expected))return Fail(error,"Pending publication changed.");
    const auto marker=queue/"pending"/"paused";
    if(paused&&!found.paused){
        if(AtomicCreateTextFile(marker,"paused\n",error)!=AtomicTextWriteStatus::Published)return false;
    }else if(!paused&&found.paused){
        std::error_code ec;
        if(!fs::remove(marker,ec)||ec)return Fail(error,"Cannot resume publication.");
    }
    error.clear();return true;
}
bool RetirePublication(const fs::path& data,std::string_view origin,const PendingPublication& expected,
    const PublicationReceipt& receipt,std::string& error){
    if(!ValidPublicationReceipt(receipt,expected.request)||!PublicationTerminal(receipt.state))
        return Fail(error,"Publication is not terminal.");
    fs::path queue;std::string key;QueueLock lock;PendingPublication found;
    if(!Scope(data,origin,expected.draft.playerId,queue,key,lock,error)||
        !Cleanup(queue,error)||!Read(queue/"pending",key,expected.draft.playerId,found,false,error))return false;
    if(!Same(found,expected))return Fail(error,"Pending publication changed.");
    std::error_code ec;
    if(!MovePathNoReplace(queue/"pending",queue/"retired",ec))return Fail(error,"Cannot retire publication.");
    // Once the rename commits, the record cannot be submitted again. Any
    // interrupted deletion is retried by the next load under the lock.
    std::string cleanupError;
    Clean(queue/"retired",cleanupError);
    error.clear();return true;
}
}
