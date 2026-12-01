#include "app/replay_outbox.h"
#include "app/atomic_text_file.h"
#include "app/exclusive_file_lock.h"
#include "app/path_containment.h"
#include "core/strict_json.h"
#include <algorithm>
#include <cmath>
#include <fstream>

namespace locus::app::online {
namespace {
namespace fs=std::filesystem;
using Json=nlohmann::json;
constexpr std::string_view Magic="LOCOUT01";
constexpr std::size_t HeaderBytes=12,MetadataLimit=16384;
constexpr std::uint64_t RecordLimit=HeaderBytes+MetadataLimit+core::kMaxReplayBytes;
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
bool Directory(const fs::path& path,bool create,bool& missing){
    std::error_code ec;
    if(create)fs::create_directory(path,ec);
    if(ec)return false;
    const auto type=fs::symlink_status(path,ec).type();
    missing=type==fs::file_type::not_found;
    return missing?!create:!ec&&Plain(path,fs::file_type::directory);
}
bool Queue(const fs::path& root,std::string_view owner,bool create,fs::path& dir,bool& missing,std::string& error){
    if(!AttemptPath(owner)||!root.is_absolute()||!Plain(root,fs::file_type::directory))
        return Fail(error,"Invalid outbox scope.");
    dir=root/"outbox";
    if(!Directory(dir,create,missing))return Fail(error,"Invalid outbox directory.");
    if(missing)return true;
    dir/=std::string(owner);
    if(!Directory(dir,create,missing)||(!missing&&!IsPathWithinDirectory(root,dir)))
        return Fail(error,"Invalid owner outbox.");
    return true;
}
Json IntentJson(const fs::path& root,std::string_view owner,const AttemptRequest& r){
    return {{"version",1},{"originKey",root.filename().u8string()},{"playerId",std::string(owner)},
        {"requestId",r.requestId},{"revisionId",r.revisionId},{"gameplaySha256",r.gameplaySha256},
        {"audioDurationMs",r.audioDurationMs},{"ratePercent",r.ratePercent},{"modFlags",r.modFlags}};
}
bool ReadIntent(const fs::path& root,const fs::path& path,std::string_view owner,
                AttemptRequest& out,std::string& error){
    if(!Plain(path,fs::file_type::regular))return Fail(error,"Invalid attempt journal path.");
    std::error_code ec;
    const auto size=fs::file_size(path,ec);
    if(ec||size==0||size>4096)return Fail(error,"Invalid attempt journal size.");
    std::string bytes(static_cast<std::size_t>(size),'\0');
    std::ifstream in(path,std::ios::binary);
    if(!in.read(bytes.data(),static_cast<std::streamsize>(size))||
        in.peek()!=std::char_traits<char>::eof()||in.bad()||
        !core::detail::ValidateJsonStructure(bytes,error))return Fail(error,"Invalid attempt journal.");
    const auto j=Json::parse(bytes,nullptr,false);
    try{
        if(!j.is_object()||j.size()!=9||!j.at("version").is_number_unsigned()||j.at("version")!=1||
            j.at("originKey").get<std::string>()!=root.filename().u8string()||
            j.at("playerId").get<std::string>()!=owner||
            !j.at("audioDurationMs").is_number_unsigned()||!j.at("ratePercent").is_number_unsigned()||
            !j.at("modFlags").is_number_unsigned()||j.at("ratePercent").get<std::uint64_t>()>150||
            j.at("modFlags").get<std::uint64_t>()>511)return Fail(error,"Invalid attempt journal identity.");
        AttemptRequest request{j.at("requestId").get<std::string>(),j.at("revisionId").get<std::string>(),
            j.at("gameplaySha256").get<std::string>(),j.at("audioDurationMs").get<std::uint64_t>(),
            j.at("ratePercent").get<int>(),j.at("modFlags").get<core::ModFlags>()};
        if(!EncodeAttemptRequest(request))return Fail(error,"Invalid saved attempt settings.");
        out=std::move(request);error.clear();return true;
    }catch(const Json::exception&){return Fail(error,"Invalid attempt journal fields.");}
}
Json ReceiptJson(const AttemptReceipt& a){
    const auto& r=a.request;
    return {{"id",a.id},{"requestId",r.requestId},{"revisionId",r.revisionId},
        {"gameplaySha256",r.gameplaySha256},{"audioDurationMs",r.audioDurationMs},
        {"ratePercent",r.ratePercent},{"modFlags",r.modFlags},{"modSeed",a.modSeed},
        {"judgementVersion",a.judgementVersion},{"difficultyVersion",a.difficultyVersion},
        {"performanceVersion",a.performanceVersion},{"issuedAt",a.issuedAt},{"expiresAt",a.expiresAt},
        {"state","issued"},{"replaySha256",nullptr},{"replayBytes",nullptr}};
}
bool MatchTrace(const AttemptReceipt& a,double offset,const core::ReplayTrace& trace){
    return a.state==AttemptState::Issued&&!a.replay&&std::isfinite(offset)&&trace.offsetSeconds==offset&&
        trace.judgementVersion==a.judgementVersion&&trace.ratePercent==a.request.ratePercent&&
        trace.modFlags==a.request.modFlags&&trace.modSeed==a.modSeed&&!trace.events.empty()&&
        core::ValidReplay(trace);
}
bool Decode(std::string_view data,std::string_view owner,std::string_view id,PendingReplay& out){
    if(data.size()<HeaderBytes||data.size()>RecordLimit||data.substr(0,8)!=Magic)return false;
    std::uint32_t n=0;
    for(unsigned i=0;i<4;++i)n|=static_cast<std::uint32_t>(static_cast<unsigned char>(data[8+i]))<<(8*i);
    if(!n||n>MetadataLimit||n>data.size()-HeaderBytes)return false;
    const auto meta=data.substr(HeaderBytes,n),bytes=data.substr(HeaderBytes+n);
    std::string error;
    if(!core::detail::ValidateJsonStructure(meta,error))return false;
    const auto j=Json::parse(meta.begin(),meta.end(),nullptr,false);
    if(!j.is_object()||j.size()!=5)return false;
    try{
        if(j.at("playerId").get<std::string>()!=owner||!j.at("offsetSeconds").is_number()||
            !j.at("replayBytes").is_number_unsigned())return false;
        const auto& a=j.at("attempt");
        if(!a.is_object()||!a.at("audioDurationMs").is_number_unsigned()||
            !a.at("ratePercent").is_number_unsigned()||!a.at("modFlags").is_number_unsigned()||
            a.at("ratePercent").get<std::uint64_t>()>150||a.at("modFlags").get<std::uint64_t>()>511)return false;
        AttemptRequest request{std::string(id),a.at("revisionId").get<std::string>(),
            a.at("gameplaySha256").get<std::string>(),a.at("audioDurationMs").get<std::uint64_t>(),
            a.at("ratePercent").get<int>(),a.at("modFlags").get<core::ModFlags>()};
        auto receipt=ParseAttemptReceipt({net::HttpError::None,200,a.dump(),"application/json"},request);
        net::DownloadIdentity identity{j.at("replayBytes").get<std::uint64_t>(),j.at("replaySha256").get<std::string>()};
        if(!receipt||!net::ValidDownloadIdentity(identity)||identity.bytes!=bytes.size()||
            bytes.size()>core::kMaxReplayBytes||HashContentBytes(bytes)!=identity.sha256)return false;
        core::ReplayTrace trace;
        if(!core::DecodeReplay(bytes,trace)||!MatchTrace(*receipt,j.at("offsetSeconds").get<double>(),trace))return false;
        out={std::string(owner),std::move(*receipt),std::move(identity),std::string(bytes)};
        return true;
    }catch(const Json::exception&){return false;}
}
bool Read(const fs::path& path,std::string& data){
    std::error_code ec;
    if(!Plain(path,fs::file_type::regular))return false;
    const auto size=fs::file_size(path,ec);
    if(ec||size<HeaderBytes||size>RecordLimit)return false;
    std::ifstream in(path,std::ios::binary);
    data.resize(static_cast<std::size_t>(size));
    return bool(in.read(data.data(),static_cast<std::streamsize>(size)))&&
        in.peek()==std::char_traits<char>::eof()&&!in.bad();
}
bool Same(const PendingReplay& a,const PendingReplay& b){
    return a.playerId==b.playerId&&ReceiptJson(a.attempt)==ReceiptJson(b.attempt)&&
        a.identity.bytes==b.identity.bytes&&a.identity.sha256==b.identity.sha256&&a.bytes==b.bytes;
}
}
struct AttemptIntentLease::Impl {
    fs::path root;
    std::string owner;
    ExclusiveFileLock lock;
};
AttemptIntentLease::AttemptIntentLease(std::unique_ptr<Impl> impl):impl_(std::move(impl)){}
AttemptIntentLease::~AttemptIntentLease()=default;
bool AttemptIntentLease::Matches(const fs::path& root,std::string_view owner) const noexcept{
    return impl_&&impl_->root==root&&impl_->owner==owner;
}
std::unique_ptr<AttemptIntentLease> AttemptIntentLease::Acquire(const fs::path& root,
    std::string_view owner,std::string& error){
    fs::path dir;bool missing=false;
    if(!Queue(root,owner,true,dir,missing,error))return {};
    auto impl=std::make_unique<Impl>();
    if(!impl->lock.Open(dir/"attempt.lock")){
        error="Attempt journal is busy or inaccessible.";return {};
    }
    impl->root=root;impl->owner=owner;
    error.clear();return std::unique_ptr<AttemptIntentLease>(new AttemptIntentLease(std::move(impl)));
}
bool ListPendingReplays(const fs::path& root,std::string_view owner,OutboxIndex& index,std::string& error){
    fs::path dir;bool missing=false;
    if(!Queue(root,owner,false,dir,missing,error))return false;
    OutboxIndex result;
    if(!missing){
        std::error_code ec;
        fs::directory_iterator it(dir,ec),end;
        std::size_t entries=0;
        for(;!ec&&it!=end;it.increment(ec)){
            if(++entries>256)return Fail(error,"Outbox directory entry limit reached.");
            const auto path=it->path();
            if(path.extension()!=".pending")continue;
            const auto id=path.stem().u8string();
            if(!AttemptPath(id)||!Plain(path,fs::file_type::regular))
                return Fail(error,"Invalid outbox record path.");
            const auto size=fs::file_size(path,ec);
            if(ec||result.requestIds.size()>=OutboxMaxRecords)
                return Fail(error,"Outbox record count exceeded or inaccessible.");
            // A corrupt regular file must remain visible for explicit
            // recovery. Saturation prevents new saves over the byte budget;
            // the payload reader independently enforces its record limit.
            result.bytes+=std::min<std::uint64_t>(size,OutboxMaxBytes-result.bytes);
            result.requestIds.push_back(id);
        }
        if(ec)return Fail(error,"Cannot enumerate outbox.");
        std::sort(result.requestIds.begin(),result.requestIds.end());
    }
    index=std::move(result);error.clear();return true;
}
bool LoadPendingReplay(const fs::path& root,std::string_view owner,std::string_view id,
                       PendingReplay& output,std::string& error){
    fs::path dir;bool missing=false;
    if(!AttemptPath(id)||!Queue(root,owner,false,dir,missing,error)||missing)
        return Fail(error,"Invalid or missing outbox scope.");
    std::string data;
    if(!Read(dir/(std::string(id)+".pending"),data)||!Decode(data,owner,id,output))
        return Fail(error,"Outbox record failed integrity validation.");
    error.clear();return true;
}
bool LoadAttemptIntent(const fs::path& root,std::string_view owner,
                       std::optional<AttemptRequest>& request,std::string& error){
    fs::path dir;bool missing=false;
    if(!Queue(root,owner,false,dir,missing,error))return false;
    std::error_code ec;
    if(missing||fs::symlink_status(dir/"attempt.json",ec).type()==fs::file_type::not_found){
        request.reset();error.clear();return true;
    }
    AttemptRequest saved;
    if(!ReadIntent(root,dir/"attempt.json",owner,saved,error))return false;
    request=std::move(saved);return true;
}
bool SaveAttemptIntent(const fs::path& root,std::string_view owner,
                       const AttemptRequest& request,std::string& error){
    if(!EncodeAttemptRequest(request))return Fail(error,"Invalid attempt intent.");
    fs::path dir;bool missing=false;
    if(!Queue(root,owner,true,dir,missing,error))return false;
    const auto path=dir/"attempt.json";
    const auto expected=IntentJson(root,owner,request);
    std::error_code ec;
    if(fs::symlink_status(path,ec).type()==fs::file_type::not_found){
        const auto saved=AtomicCreateTextFile(path,expected.dump(),error);
        if(saved==AtomicTextWriteStatus::Published)return true;
        if(saved!=AtomicTextWriteStatus::AlreadyExists)return false;
    }
    AttemptRequest previous;
    if(!ReadIntent(root,path,owner,previous,error))return false;
    if(IntentJson(root,owner,previous)!=expected)return Fail(error,"Previous attempt requires reconciliation.");
    error.clear();return true;
}
bool ClearAttemptIntent(const fs::path& root,std::string_view owner,
                        const AttemptRequest& request,std::string& error){
    std::optional<AttemptRequest> previous;
    if(!LoadAttemptIntent(root,owner,previous,error))return false;
    if(!previous)return true;
    if(IntentJson(root,owner,*previous)!=IntentJson(root,owner,request))
        return Fail(error,"Attempt journal changed.");
    fs::path dir;bool missing=false;
    if(!Queue(root,owner,false,dir,missing,error)||missing)return Fail(error,"Attempt journal unavailable.");
    std::error_code ec;
    if(!fs::remove(dir/"attempt.json",ec)||ec)return Fail(error,"Cannot retire attempt journal.");
    error.clear();return true;
}
OutboxStatus SavePendingReplay(const fs::path& root,std::string_view owner,const AttemptReceipt& attempt,
                               double offset,const core::ReplayTrace& trace,std::string& error){
    const auto& id=attempt.request.requestId;
    if(!AttemptPath(owner)||!MatchTrace(attempt,offset,trace)||
        !ParseAttemptReceipt({net::HttpError::None,200,ReceiptJson(attempt).dump(),"application/json"},attempt.request)){
        error="Replay does not match the issued attempt.";return OutboxStatus::Invalid;
    }
    std::string bytes;
    if(!core::EncodeReplay(trace,bytes)){error="Invalid replay.";return OutboxStatus::Invalid;}
    const net::DownloadIdentity identity{bytes.size(),HashContentBytes(bytes)};
    const Json meta={{"playerId",std::string(owner)},{"attempt",ReceiptJson(attempt)},{"offsetSeconds",offset},
        {"replayBytes",identity.bytes},{"replaySha256",identity.sha256}};
    const auto metadata=meta.dump();
    if(metadata.size()>MetadataLimit){error="Outbox metadata too large.";return OutboxStatus::Invalid;}
    std::string record(Magic);
    for(unsigned i=0;i<4;++i)record.push_back(static_cast<char>((metadata.size()>>(8*i))&255));
    record+=metadata;record+=bytes;
    fs::path dir;bool missing=false;
    if(!Queue(root,owner,true,dir,missing,error))return OutboxStatus::LocalFailure;
    const auto path=dir/(id+".pending");
    const auto existing=[&](){
        std::string previous;
        if(Read(path,previous)&&previous==record){error.clear();return OutboxStatus::AlreadySaved;}
        error="Conflicting outbox record.";return OutboxStatus::Conflict;
    };
    std::error_code ec;
    const auto type=fs::symlink_status(path,ec).type();
    if(type!=fs::file_type::not_found)return existing();
    OutboxIndex index;
    if(!ListPendingReplays(root,owner,index,error))return OutboxStatus::LocalFailure;
    if(index.requestIds.size()>=OutboxMaxRecords||record.size()>OutboxMaxBytes-index.bytes){
        error="Outbox capacity reached.";return OutboxStatus::Capacity;
    }
    const auto saved=AtomicCreateTextFile(path,record,error); // byte-exact, including NUL
    if(saved==AtomicTextWriteStatus::AlreadyExists)return existing();
    return saved==AtomicTextWriteStatus::Published?OutboxStatus::Saved:OutboxStatus::LocalFailure;
}
bool DiscardPendingReplay(const fs::path& root,std::string_view owner,std::string_view id,std::string& error){
    fs::path dir;bool missing=false;
    if(!AttemptPath(id)||!Queue(root,owner,false,dir,missing,error)||missing)
        return Fail(error,"Invalid or missing outbox scope.");
    const auto path=dir/(std::string(id)+".pending");
    if(!Plain(path,fs::file_type::regular))return Fail(error,"Not a regular pending record.");
    std::error_code ec;
    if(!fs::remove(path,ec)||ec)return Fail(error,"Cannot discard pending replay.");
    error.clear();return true;
}
bool AcceptedReplay(const PendingReplay& pending,const net::HttpResult& response){
    const auto receipt=ParseAttemptReceipt(response,pending.attempt.request);
    if(!receipt||receipt->id!=pending.attempt.id||receipt->modSeed!=pending.attempt.modSeed||
        receipt->issuedAt!=pending.attempt.issuedAt||receipt->expiresAt!=pending.attempt.expiresAt||
        !receipt->replay||receipt->replay->bytes!=pending.identity.bytes||
        receipt->replay->sha256!=pending.identity.sha256)return false;
    return receipt->state==AttemptState::Queued||receipt->state==AttemptState::Running||
        receipt->state==AttemptState::Verified;
}
bool RemoveAcceptedReplay(const fs::path& root,const PendingReplay& pending,const net::HttpResult& response,
                          std::string& error){
    if(!AcceptedReplay(pending,response))return Fail(error,"Replay has no matching durable server receipt.");
    PendingReplay saved;
    if(!LoadPendingReplay(root,pending.playerId,pending.attempt.request.requestId,saved,error)||!Same(saved,pending))
        return Fail(error,"Outbox record changed.");
    fs::path dir;bool missing=false;
    if(!Queue(root,pending.playerId,false,dir,missing,error)||missing)return false;
    std::error_code ec;
    if(!fs::remove(dir/(pending.attempt.request.requestId+".pending"),ec)||ec)
        return Fail(error,"Cannot remove accepted outbox record.");
    error.clear();return true;
}
}
