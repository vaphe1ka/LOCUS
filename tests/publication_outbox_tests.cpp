#include "app/publication_outbox.h"
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>

using namespace locus::app;
using namespace locus::app::online;
namespace fs=std::filesystem;
void Check(bool ok,const char* message){if(!ok){std::cerr<<message<<'\n';std::exit(1);}}
struct Temp {
    fs::path root=fs::temp_directory_path()/("locus-pub-outbox-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    Temp(){Check(fs::create_directory(root),"fixture");}
    ~Temp(){std::error_code ec;fs::remove_all(root,ec);}
};
int main(){
    Temp tmp;
    constexpr auto origin="https://api.example";
    constexpr auto other="https://other.example";
    const std::string owner="10000000-0000-0000-0000-000000000001",
        second="10000000-0000-0000-0000-000000000002",
        req="20000000-0000-0000-0000-000000000001",
        base="30000000-0000-0000-0000-000000000001",
        set="40000000-0000-0000-0000-000000000001";
    PublicationDraft draft{owner,"authoring","Test",set,base};
    const std::string bytes="immutable package";
    const auto exporter=[&](const fs::path& path,std::string&){
        std::ofstream out(path,std::ios::binary);out<<bytes;out.close();return static_cast<bool>(out);
    };
    PendingPublication pending,ignored;
    std::optional<PendingPublication> loaded;
    std::string error;
    Check(LoadPublication(tmp.root,origin,owner,loaded,error)&&!loaded,"empty");
    Check(StagePublication(tmp.root,origin,draft,req,exporter,pending,error),"stage");
    Check(pending.request.archive.sha256==HashContentBytes(bytes)&&pending.request.archive.bytes==bytes.size(),"digest");
    // A v1 record predates explicit rights confirmation. Never silently
    // adopt it and issue a new attestation when the application restarts.
    const auto record=pending.archive.parent_path()/"record.json";
    std::string encoded;
    {std::ifstream in(record,std::ios::binary);encoded.assign(std::istreambuf_iterator<char>(in),{});}
    const auto version=encoded.find("\"version\":2");
    Check(version!=std::string::npos,"rights-aware outbox version");
    auto legacy=encoded;legacy.replace(version,11,"\"version\":1");
    {std::ofstream out(record,std::ios::binary|std::ios::trunc);out<<legacy;}
    Check(!LoadPublication(tmp.root,origin,owner,loaded,error),"legacy record requires explicit reconciliation");
    {std::ofstream out(record,std::ios::binary|std::ios::trunc);out<<encoded;}
    Check(LoadPublication(tmp.root,origin,owner,loaded,error)&&loaded&&
        loaded->request.requestId==req&&loaded->draft.setId==set&&loaded->draft.basePublicationId==base,"restart retains identity");
    Check(!StagePublication(tmp.root,origin,draft,base,exporter,ignored,error),"no overwrite");
    Check(LoadPublication(tmp.root,origin,second,loaded,error)&&!loaded&&
        LoadPublication(tmp.root,other,owner,loaded,error)&&!loaded,"scope isolation");
    Check(SetPublicationPaused(tmp.root,origin,pending,true,error)&&
        LoadPublication(tmp.root,origin,owner,loaded,error)&&loaded&&loaded->paused,"pause survives restart");
    Check(SetPublicationPaused(tmp.root,origin,pending,false,error)&&
        LoadPublication(tmp.root,origin,owner,loaded,error)&&loaded&&!loaded->paused,"resume");
    PublicationReceipt receipt{pending.request,base,PublicationState::Queued,0,{}};
    Check(!RetirePublication(tmp.root,origin,pending,receipt,error),"nonterminal retained");
    receipt.state=PublicationState::Succeeded;receipt.runs=1;receipt.publicationId=set;
    auto wrong=pending;wrong.request.requestId=base;
    Check(!RetirePublication(tmp.root,origin,wrong,receipt,error),"wrong receipt");
    const auto queue=pending.archive.parent_path().parent_path();
    const auto stage=queue/"staging";
    Check(fs::create_directory(stage),"interrupted stage");
    std::ofstream(stage/"map.locuspack.tmp-123")<<"partial";
    Check(LoadPublication(tmp.root,origin,owner,loaded,error)&&loaded&&!fs::exists(stage),"safe orphan cleanup");
    std::ofstream(pending.archive,std::ios::binary|std::ios::trunc)<<std::string(bytes.size(),'x');
    Check(!LoadPublication(tmp.root,origin,owner,loaded,error),"corrupt archive fails closed");
    Check(exporter(pending.archive,error),"restore fixture");
    Check(RetirePublication(tmp.root,origin,pending,receipt,error)&&
        LoadPublication(tmp.root,origin,owner,loaded,error)&&!loaded,"terminal cleanup");
    auto invalid=draft;invalid.basePublicationId.reset();
    Check(!StagePublication(tmp.root,origin,invalid,req,exporter,pending,error),"partial base rejected");
    invalid=draft;invalid.playerId="../other";
    Check(!StagePublication(tmp.root,origin,invalid,req,exporter,pending,error),"escaping owner rejected");
    Check(!StagePublication(tmp.root,origin,draft,req,[](const auto& p,auto&){std::ofstream(p)<<"partial";return false;},pending,error)&&
        LoadPublication(tmp.root,origin,owner,loaded,error)&&!loaded,"failed export leaves no request");
}
