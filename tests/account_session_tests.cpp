#include "app/account_session.h"
#include "app/online_screen_controller.h"
#include "app/online_attempt_session.h"
#include <stdexcept>
#include "app/song_archive.h"
#include "core/performance.h"
#include <fstream>
#include <filesystem>
#include <cstdlib>
#include <iostream>
#include <thread>

using namespace locus::app::account;
namespace app=locus::app;
namespace core=locus::core;
namespace fs=std::filesystem;
namespace online = locus::app::online;
using namespace std::chrono_literals;
namespace {
void Check(bool ok, const char* message) {
    if (!ok) { std::cerr << message << '\n'; std::exit(1); }
}
using Clock = std::chrono::steady_clock;
struct LaunchFixture {
    fs::path root,store,archive;
    online::Revision revision;
    LaunchFixture() {
        root=fs::temp_directory_path()/("locus-launch-"+std::to_string(Clock::now().time_since_epoch().count()));
        Check(fs::create_directory(root),"launch root");
        auto source=root/"source";fs::create_directory(source);
        store=root/"store";archive=root/"map.locuspack";
        app::SongSetManifest manifest;
        manifest.id="launch-fixture";manifest.title="Song";manifest.audioFile="song.wav";
        manifest.bpm=120;manifest.offsetMs=0;manifest.tempoMap={{0,120}};
        core::LoadedChart chart;
        chart.title="Hard";chart.difficultyId=std::string(32,'a');chart.audioPath=manifest.audioFile;
        chart.route.tempoMap=manifest.tempoMap;
        chart.route.turns={{2,core::Heading::UpRight,1000},{4,core::Heading::Left,2000}};
        std::string error,m,c;
        const auto write=[](const fs::path& path,const std::string& bytes){
            std::ofstream file(path,std::ios::binary);file<<bytes;file.close();return bool(file);
        };
        Check(app::EncodeSongSetManifest(manifest,m,error)&&core::SerializeChartJson(chart,c,error)&&
            write(source/"set.locus.json",m)&&write(source/"song.wav","abc")&&write(source/"hard.json",c),error.empty()?"launch fixture":error.c_str());
        app::PackageRevisionContent content;app::ContentDigest digest;
        Check(app::DescribePackageRevision(source,content,error)&&
            app::ExportSongSetArchive(source,{source/"hard.json"},archive,error)&&
            app::HashContentFile(archive,app::kMaxPackageBytes,digest,error),"launch archive");
        const auto& d=content.difficulties.at(chart.difficultyId);
        revision={"10000000-0000-0000-0000-000000000001","20000000-0000-0000-0000-000000000001",
            "30000000-0000-0000-0000-000000000001","40000000-0000-0000-0000-000000000001",chart.difficultyId,
            d.gameplaySha256,content.manifest.sha256,d.file.sha256,content.audio.sha256,
            {digest.bytes,digest.sha256},3000,core::kChartDifficultyVersion};
    }
    ~LaunchFixture(){std::error_code ec;fs::remove_all(root,ec);}
    bool Empty() const {
        std::error_code ec;
        const bool empty=fs::is_empty(store/"staging",ec);
        return !ec&&empty;
    }
};
struct Control {
    std::atomic_bool entered{false}, release{false};
    std::atomic_int logins{0}, refreshes{0}, revokes{0}, restores{0}, remembers{0}, forgets{0};
    bool hasSaved = false, failRemember = false;
    std::atomic_bool mapEntered{false}, mapRelease{false}, mapCancelled{false};
    std::atomic_int mapCalls{0},mapDiscards{0};
    bool downloadJournal=false;
    std::atomic_bool downloadPending{false};
    std::atomic_int managementCalls{0},privacyCalls{0};
    std::atomic_bool privacyEntered{false},privacyRelease{false};
    bool blockPrivacy=false,failPrivacy=false;
    std::atomic_int publicationCalls{0};
    std::atomic_bool publicationEntered{false},publicationRelease{false};
    bool blockPublication=false;
    std::atomic_bool ownerSetEntered{false},ownerSetRelease{false};
    bool blockOwnerSet=false;
    std::vector<online::PublicationRequest> publicationRequests;
    std::vector<bool> publicationUploads;
    bool blockMap = false;
    LaunchFixture* fixture=nullptr;
    std::atomic_int prepares{0},issues{0},keys{0};
    std::atomic_bool prepareEntered{false},prepareRelease{false},issueEntered{false},issueRelease{false};
    bool blockPrepare=false,blockIssue=false,failFirstIssue=false,wrongReceipt=false;
    bool outbox=false;
    std::atomic_bool failSave{false},failSubmit{false},terminalSubmit{false};
    std::atomic_int saves{0},submits{0},scorePolls{0};
    bool blockScore=false;
    std::atomic_bool scoreEntered{false},scoreRelease{false};
    std::vector<online::AttemptRequest> requests; // inspect after terminal synchronized snapshot

    std::atomic_bool catalogEntered{false}, catalogRelease{false}, catalogCancelled{false};
    std::atomic_int catalogCalls{0};
    bool blockCatalog=false;
    bool blockLeaderboard=false,rankedCatalog=false;
    bool blockProfile=false,wrongProfile=false;
    bool blockRanking=false;
    std::atomic_bool rankingEntered{false},rankingRelease{false};
    std::atomic_bool profileEntered{false},profileRelease{false};
    std::atomic_bool leaderboardEntered{false},leaderboardRelease{false};
    std::atomic_int leaderboardCalls{0};
    online::FetchStatus catalogStatus=online::FetchStatus::Success;
    online::FetchStatus mapStatus = online::FetchStatus::Success;
    std::string revoked; // read only after synchronized terminal snapshot
    bool blockLogin = false, due = false, wrongOwner = false, failRefresh = false, failRevoke = false;
};
class Backend final : public SessionBackend {
public:
    explicit Backend(Control& control) : c(control) {}
    SignInResult SignIn(const std::atomic_bool& cancel) override {
        ++c.logins;
        c.entered = true;
        // Deliberately ignore cancellation in this fake to model a late
        // response from a blocking call; the manager must discard it.
        while (c.blockLogin && !c.release.load()) std::this_thread::sleep_for(1ms);
        (void)cancel;
        return {SignInStatus::Success, Session{{"player-a", "Alpha"}, {"access.a", "refresh.a", 120},
            Clock::now() + (c.due ? 20s : 120s)}};
    }
    SignInResult Restore(const std::atomic_bool& cancel) override {
        ++c.restores;
        if (!c.hasSaved) return {SignInStatus::NoSavedSession, {}};
        return SignIn(cancel);
    }
    bool Remember(const Session&) override { ++c.remembers; return !c.failRemember; }
    bool Forget() override { ++c.forgets; return true; }
    SignInResult Refresh(const Session&, const std::atomic_bool&) override {
        ++c.refreshes;
        if (c.failRefresh) return {SignInStatus::ExchangeFailed, {}};
        return {SignInStatus::Success, Session{{c.wrongOwner ? "player-b" : "player-a", "Alpha"},
            {"access.b", "refresh.b", 120}, Clock::now() + 120s}};
    }
    bool OpenAccountManagement() override {++c.managementCalls;return true;}
    PrivacyResult Privacy(const Session& current,PrivacyAction action,int expected,const std::atomic_bool&) override {
        Check(current.player.id=="player-a","privacy owner");
        ++c.privacyCalls;c.privacyEntered=true;
        while(c.blockPrivacy&&!c.privacyRelease.load())std::this_thread::sleep_for(1ms);
        if(c.failPrivacy&&action!=PrivacyAction::Refresh)return {online::FetchStatus::TransportFailed,{}};
        PrivacyPage page;
        if(action==PrivacyAction::Export)page.exportRequest=PrivacyReceipt{
            "10000000-0000-0000-0000-000000000001",expected+1,PrivacyState::Pending};
        if(action==PrivacyAction::Deletion)page.deletionRequest=PrivacyReceipt{
            "20000000-0000-0000-0000-000000000001",expected+1,PrivacyState::Pending};
        return {online::FetchStatus::Success,page};
    }
    online::OwnerSetResult FetchOwnerSet(const Session&,std::string_view id,const std::atomic_bool&) override {
        c.ownerSetEntered=true;
        while(c.blockOwnerSet&&!c.ownerSetRelease.load())std::this_thread::sleep_for(1ms);
        return {online::FetchStatus::Success,online::OwnerSet{
            "10000000-0000-0000-0000-000000000001",std::string(id),
            "20000000-0000-0000-0000-000000000001","Title","Artist"}};
    }
    online::OwnerSetResult ChangeOwnerSet(const Session&,const online::OwnerSet& base,bool withdraw,const std::atomic_bool&) override {
        auto updated=base;updated.visibility=withdraw?"withdrawn":"published";++updated.visibilityVersion;
        return {online::FetchStatus::Success,std::move(updated)};
    }
    online::PublicationResult PublishMap(const Session& current,const online::PublicationRequest& request,
        const fs::path&,bool upload,const std::atomic_bool&) override {
        Check(current.player.id=="player-a","publication owner");
        publicationRecord(request,upload);
        const int call=++c.publicationCalls;
        c.publicationEntered=true;
        while(c.blockPublication&&!c.publicationRelease.load())std::this_thread::sleep_for(1ms);
        if(call==1&&!c.blockPublication)return {online::PublicationStatus::TransportFailed,{}};
        online::PublicationReceipt receipt{request,"20000000-0000-0000-0000-000000000001",
            online::PublicationState::Queued,0,{}};
        if(call>=3){
            receipt.state=online::PublicationState::Succeeded;receipt.runs=1;
            receipt.publicationId="30000000-0000-0000-0000-000000000001";
        }
        return {online::PublicationStatus::Success,std::move(receipt)};
    }
    void publicationRecord(const online::PublicationRequest& request,bool upload) {
        c.publicationRequests.push_back(request);c.publicationUploads.push_back(upload);
    }
    online::ReviewResult FetchReview(const Session& current,const online::ReviewRequest& request,const std::atomic_bool&) override{
        Check(current.player.id=="player-a","review owner");
        online::ReviewPage page;page.queue=request.queue;page.capabilities=online::ReviewReviewer;
        online::ReviewState row;
        row.competitionId="10000000-0000-0000-0000-000000000001";
        row.revisionId=request.queue?"10000000-0000-0000-0000-000000000001":request.revisionId;
        row.ownerId="20000000-0000-0000-0000-000000000001";row.setId="30000000-0000-0000-0000-000000000001";
        row.title="Song";row.difficulty="Hard";row.status="pending";row.version=1;
        if(request.decision){row=request.decision->base;row.status="qualified";++row.version;}
        page.items.push_back(std::move(row));return {online::FetchStatus::Success,std::move(page)};
    }
    online::RankingResult FetchRanking(const Session& current,const std::atomic_bool&) override {
        Check(current.player.id=="player-a","ranking requesting owner");
        c.rankingEntered=true;
        while(c.blockRanking&&!c.rankingRelease.load())std::this_thread::sleep_for(1ms);
        online::RankingPage page;
        page.rankingVersion=page.performanceVersion=1;page.refreshedAt="2026-01-01T00:00:00Z";
        page.items.push_back({"20000000-0000-0000-0000-000000000001","Beta",39.5,2});
        return {online::FetchStatus::Success,std::move(page)};
    }
    online::ProfileResult FetchProfile(const Session& current,std::string_view id,const online::ProfileQuery& query,const std::atomic_bool&) override {
        Check(current.player.id=="player-a","profile requesting owner");
        c.profileEntered=true;
        while(c.blockProfile&&!c.profileRelease.load())std::this_thread::sleep_for(1ms);
        online::PublicProfile p;
        p.id=c.wrongProfile?"20000000-0000-0000-0000-000000000099":std::string(id);
        p.displayName="Beta";p.createdAt="2026-01-01T00:00:00Z";p.performanceVersion=1;p.history=query.history;
        if(query.history&&query.after.empty())p.next="10000000-0000-0000-0000-000000000002";
        return {online::FetchStatus::Success,std::move(p)};
    }
    online::LeaderboardResult FetchLeaderboard(const Session& current,std::string_view id,const online::LeaderboardQuery&,const std::atomic_bool&) override {
        Check(current.player.id=="player-a","leaderboard owner");
        ++c.leaderboardCalls;c.leaderboardEntered=true;
        while(c.blockLeaderboard&&!c.leaderboardRelease.load())std::this_thread::sleep_for(1ms);
        online::LeaderboardPage page;
        page.revisionId=std::string(id);page.performanceVersion=1;
        page.items.push_back({"10000000-0000-0000-0000-000000000002","20000000-0000-0000-0000-000000000001","Alpha",12.0,99.0,10,100,0});
        return {online::FetchStatus::Success,std::move(page)};
    }
    online::HistoryResult FetchHistory(const Session& current,std::string_view after,
        const std::atomic_bool& cancel) override {
        Check(current.player.id=="player-a"&&after.empty(),"history owner/cursor");
        if(cancel.load())return {online::FetchStatus::Cancelled,{}};
        online::HistoryPage page;
        online::HistoryEntry row;row.title="Verified score";row.pp=12.0;
        page.items.push_back(row);
        return {online::FetchStatus::Success,std::move(page)};
    }
    online::CatalogResult FetchCatalog(const Session& current,std::string_view after,
                                        const online::CatalogQuery& query,const std::atomic_bool& cancel) override {
        Check(current.player.id=="player-a","catalog owner");
        ++c.catalogCalls;
        c.catalogEntered=true;
        while(c.blockCatalog&&!c.catalogRelease.load()) std::this_thread::sleep_for(1ms);
        c.catalogCancelled=cancel.load();
        if(c.catalogStatus!=online::FetchStatus::Success) return {c.catalogStatus,{}};
        online::CatalogPage page;
        online::CatalogEntry row;
        row.revisionId=after.empty()?"10000000-0000-0000-0000-000000000001":
            "10000000-0000-0000-0000-000000000002";
        row.difficultyVersion=core::kChartDifficultyVersion;row.ranked=c.rankedCatalog&&after.empty();
        row.title=query.text;
        if(!query.detailSet.empty()&&c.fixture){
            const auto& r=c.fixture->revision;
            row.revisionId=r.revisionId;row.difficultyId=r.difficultyId;
            row.setId=r.setId;row.authoringDifficultyId=r.authoringDifficultyId;
            page.publicationId=r.publicationId;page.archiveBytes=r.archive.bytes;
            page.items.push_back(row);
            return {online::FetchStatus::Success,std::move(page)};
        }
        page.items.push_back(row);
        if(after.empty()) page.next=row.revisionId;
        return {online::FetchStatus::Success,std::move(page)};
    }
    online::PrepareResult PrepareMap(const Session& current,std::string_view id,
                                     const std::atomic_bool&) override {
        Check(c.fixture&&current.player.id=="player-a"&&id==c.fixture->revision.revisionId,"prepare binding");
        ++c.prepares;
        c.prepareEntered=true;
        while(c.blockPrepare&&!c.prepareRelease.load())std::this_thread::sleep_for(1ms);
        std::unique_ptr<online::PreparedRevision> lease;
        std::string error;
        Check(online::InstallRevision(c.fixture->store,c.fixture->revision,c.fixture->archive,error,nullptr,&lease),
            error.empty()?"fixture lease":error.c_str());
        return {online::FetchStatus::Success,std::move(lease)};
    }
    online::SpectatorPrepareResult PreparePublicReplay(const Session& current,const online::SpectatorSelection& selection,
        const std::atomic_bool&) override{
        Check(c.fixture&&current.player.id=="player-a","spectator owner");
        Check(selection.attemptId=="10000000-0000-0000-0000-000000000002"&&
            selection.playerId=="20000000-0000-0000-0000-000000000001","spectator selected public score");
        auto p=std::make_unique<online::PreparedSpectator>();
        std::string error;
        Check(online::InstallRevision(c.fixture->store,c.fixture->revision,c.fixture->archive,error,nullptr,&p->map),"spectator fixture lease");
        p->detail.attemptId=selection.attemptId;p->detail.playerId=selection.playerId;
        p->detail.revisionId=p->map->Identity().revisionId;p->detail.displayName="Alpha";
        p->trace.events.push_back({core::ReplayAction::Advance,1.0});
        return {online::FetchStatus::Success,std::move(p)};
    }
    std::optional<std::string> NewAttemptRequestId() override {
        return "60000000-0000-4000-8000-00000000000"+std::to_string(++c.keys);
    }
    online::AttemptResult Issue(const Session& current,const online::AttemptRequest& request,
                                const std::atomic_bool&) override {
        Check(current.player.id=="player-a","issue owner");
        c.requests.push_back(request);
        const int count=++c.issues;
        c.issueEntered=true;
        while(c.blockIssue&&!c.issueRelease.load())std::this_thread::sleep_for(1ms);
        if(c.failFirstIssue&&count==1)return {online::AttemptStatus::TransportFailed,{}};
        online::AttemptReceipt receipt;
        receipt.request=request;
        if(c.wrongReceipt)receipt.request.ratePercent=100;
        receipt.id="70000000-0000-4000-8000-000000000001";
        receipt.modSeed=1234;
        receipt.issuedAt="2026-01-01T00:00:00Z";
        receipt.expiresAt="2026-01-04T00:00:00Z";
        receipt.judgementVersion=core::kJudgementRulesVersion;
        receipt.difficultyVersion=core::kChartDifficultyVersion;
        receipt.performanceVersion=core::kPerformanceVersion;
        return {online::AttemptStatus::Success,std::move(receipt)};
    }
    bool SupportsReplayOutbox() const noexcept override {return c.outbox;}
    online::OutboxStatus SaveReplay(std::string_view owner,const online::AttemptReceipt& receipt,
        double offset,const core::ReplayTrace& trace,std::string& error) override {
        Check(owner=="player-a"&&c.fixture,"save owner");
        ++c.saves;
        if(c.failSave.load())return online::OutboxStatus::LocalFailure;
        return online::SavePendingReplay(c.fixture->store,"10000000-0000-0000-0000-000000000099",
            receipt,offset,trace,error);
    }
    bool PendingReplays(const Session& current,online::OutboxIndex& index,std::string& error) override {
        Check(current.player.id=="player-a"&&c.fixture,"list owner");
        // Startup may precede any downloaded map.
        if(!fs::exists(c.fixture->store)){index={};return true;}
        return online::ListPendingReplays(c.fixture->store,"10000000-0000-0000-0000-000000000099",index,error);
    }
    online::SubmissionResult SubmitReplay(const Session& current,std::string_view requestId,
        const std::atomic_bool&) override {
        Check(current.player.id=="player-a"&&c.fixture,"submit owner");
        ++c.submits;
        if(c.failSubmit.load())return {online::SubmissionStatus::TransportFailed,{}};
        if(c.terminalSubmit.load())return {online::SubmissionStatus::Terminal,online::AttemptState::Expired};
        online::PendingReplay pending;std::string error;
        Check(online::LoadPendingReplay(c.fixture->store,"10000000-0000-0000-0000-000000000099",
            requestId,pending,error),"submitted persisted trace");
        // Model confirmed server acceptance; actual receipt validation has
        // its own integration tests in replay_outbox_tests.
        Check(fs::remove(c.fixture->store/"outbox"/pending.playerId/(std::string(requestId)+".pending")),
            "remove confirmed fixture");
        return {online::SubmissionStatus::Accepted,online::AttemptState::Queued,pending.identity};
    }
    bool DiscardReplay(const Session& current,std::string_view id,std::string& error) override {
        Check(current.player.id=="player-a"&&c.fixture,"discard owner");
        return online::DiscardPendingReplay(c.fixture->store,"10000000-0000-0000-0000-000000000099",id,error);
    }
    online::ScoreResult PollScore(const Session& current,const online::AttemptReceipt& attempt,
        std::size_t keys,const std::atomic_bool&) override {
        Check(current.player.id=="player-a"&&attempt.replay&&keys==3,"score owner and accepted replay");
        ++c.scorePolls;c.scoreEntered=true;
        while(c.blockScore&&!c.scoreRelease.load())std::this_thread::sleep_for(1ms);
        online::VerifiedScore score;score.attemptId=attempt.id;
        score.grades.perfect=static_cast<int>(keys);score.pp=12.5;score.accuracyPercent=100;
        return {online::ScoreStatus::Verified,std::move(score)};
    }
    online::DownloadQueueSnapshot LoadMapDownload(const Session& current) override {
        Check(current.player.id=="player-a","download journal owner");
        if(!c.downloadJournal||!c.downloadPending.load())return {};
        online::Revision r;r.revisionId="10000000-0000-0000-0000-000000000001";
        r.archive.bytes=10;
        return {true,online::PendingDownload{std::move(r)}};
    }
    bool DiscardMapDownload(const Session& current,std::string_view id) override {
        Check(current.player.id=="player-a"&&id=="10000000-0000-0000-0000-000000000001",
            "discard download owner/identity");
        ++c.mapDiscards;c.downloadPending=false;
        return true;
    }
    online::FetchStatus FetchMap(const Session& current,std::string_view id,
                                 const std::atomic_bool& cancel,const online::MapProgress& progress) override {
        Check(current.player.id=="player-a" && (current.tokens.access=="access.a" || current.tokens.access=="access.b"),
            "map operation not bound to active account");
        Check(id=="10000000-0000-0000-0000-000000000001","wrong map identity");
        ++c.mapCalls;
        if(progress)progress({online::TransferPhase::Downloading,5,10});
        c.mapEntered=true;
        while(c.blockMap && !c.mapRelease.load()) std::this_thread::sleep_for(1ms);
        c.mapCancelled=cancel.load();
        if(c.downloadJournal)c.downloadPending=cancel.load()||c.mapStatus!=online::FetchStatus::Success;
        return c.mapStatus; // Deliberately return late success on cancellation.
    }
    bool Revoke(const Session& current, const std::atomic_bool&) override {
        c.revoked = current.tokens.refresh;
        ++c.revokes;
        return !c.failRevoke;
    }
private:
    Control& c;
};
template<class F> void Until(F predicate, const char* message) {
    const auto deadline = Clock::now() + 3s;
    while (!predicate()) {
        Check(Clock::now() < deadline, message);
        std::this_thread::sleep_for(1ms);
    }
}
void Wait(SessionManager& manager, SessionPhase phase) {
    Until([&]{ return manager.Snapshot().phase == phase; }, "session phase timeout");
}
}
int main() {
    {
        Control c;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(!manager.BeginPrivacy(PrivacyAction::Refresh,"player-a",0),"anonymous privacy");
        Check(manager.BeginAccountManagement(),"signed-out account console");
        Until([&]{return manager.ManagementSnapshot().phase==ManagementPhase::Opened;},"signed-out console worker");
        Check(c.managementCalls==1&&c.logins==0,"console does not implicitly sign in");
        Check(manager.BeginSignIn(),"privacy login");Wait(manager,SessionPhase::SignedIn);
        auto view=manager.PrivacySnapshot();
        Check(!manager.BeginPrivacy(PrivacyAction::Deletion,"player-a",view.revision),"confirmation without snapshot");
        Check(!manager.BeginPrivacy(PrivacyAction::Refresh,"player-b",view.revision),"foreign privacy owner");
        Check(manager.BeginPrivacy(PrivacyAction::Refresh,"player-a",view.revision),"privacy refresh");
        Until([&]{return manager.PrivacySnapshot().phase==MapFetchPhase::Succeeded;},"privacy refresh done");
        auto page=manager.PrivacySnapshot();
        Check(!manager.BeginPrivacy(PrivacyAction::Export,"player-a",view.revision),"stale privacy view");
        Check(manager.BeginPrivacy(PrivacyAction::Export,"player-a",page.revision),"export confirmation");
        Until([&]{return manager.PrivacySnapshot().phase==MapFetchPhase::Succeeded;},"export done");
        page=manager.PrivacySnapshot();
        Check(page.page&&page.page->exportRequest&&!page.page->deletionRequest,"export receipt");
        Check(!manager.BeginPrivacy(PrivacyAction::Export,"player-a",page.revision),"duplicate pending export");
        manager.SignOut();Wait(manager,SessionPhase::SignedOut);
        Check(!manager.PrivacySnapshot().page,"logout clears private receipt");
    }
    {
        Control c;c.failPrivacy=true;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn(),"privacy error login");Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginPrivacy(PrivacyAction::Refresh,"player-a",manager.PrivacySnapshot().revision),"privacy error refresh");
        Until([&]{return manager.PrivacySnapshot().phase==MapFetchPhase::Succeeded;},"privacy error ready");
        Check(manager.BeginPrivacy(PrivacyAction::Deletion,"player-a",manager.PrivacySnapshot().revision),"deletion request");
        Until([&]{return manager.PrivacySnapshot().phase==MapFetchPhase::Failed;},"ambiguous privacy failure");
        Check(c.privacyCalls==2&&!manager.BeginPrivacy(PrivacyAction::Deletion,"player-a",manager.PrivacySnapshot().revision),
            "no ambiguous write replay");
    }
    {
        Control c;c.blockPrivacy=true;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn(),"privacy cancel login");Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginPrivacy(PrivacyAction::Refresh,"player-a",manager.PrivacySnapshot().revision),"privacy blocked");
        Until([&]{return c.privacyEntered.load();},"privacy entered");
        manager.SignOut();
        c.privacyRelease=true;Wait(manager,SessionPhase::SignedOut);
        Check(!manager.PrivacySnapshot().page&&manager.PrivacySnapshot().phase==MapFetchPhase::Idle,"late private response discarded");
    }
    {
        ReplaySaveView save; ReplayQueueView queue; OnlineScoreView score;
        auto present=[&](bool failed=false,bool captureFailed=false) {
            return app::PresentOnlineResult(failed,captureFailed,"player","attempt",save,queue,score);
        };
        Check(present(true).status=="ONLINE FAILED" && present(false,true).status=="REPLAY NOT CAPTURED","online failure presentation");
        Check(present().status=="SAVING REPLAY","pending save");
        save.playerId="player";save.requestId="attempt";
        save.phase=ReplaySavePhase::Failed;
        Check(present().status=="SAVE FAILED / RETRYING","failed save");
        save.phase=ReplaySavePhase::Saved;
        score.playerId="player";score.requestId="other";score.status=online::ScoreStatus::Verified;
        score.score=std::make_shared<const online::VerifiedScore>();
        Check(!present().verifiedScore && present().status=="REPLAY SAVED / PENDING","foreign result rejected");
        score.requestId="attempt";
        Check(present().verifiedScore==score.score && present().status=="SERVER VERIFIED","matching verified score");
        save.requestId="other";
        Check(!present().verifiedScore && present().status=="SAVING REPLAY","foreign save ignored");
        save.requestId="attempt";
        score.status=online::ScoreStatus::Rejected;
        Check(!present().verifiedScore && present().status=="SERVER REJECTED","server rejection");
    }
    {
        Control c;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginRestore(), "restore start");
        Wait(manager, SessionPhase::SignedOut);
        Check(c.restores == 1 && c.logins == 0 && c.remembers == 0, "empty restore");
    }
    {
        Control c; c.hasSaved = true;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginRestore(), "restore start");
        Wait(manager, SessionPhase::SignedIn);
        Check(c.restores == 1 && c.remembers == 1, "restored session not saved");
        manager.SignOut();
        Wait(manager, SessionPhase::SignedOut);
        Check(c.forgets == 1 && c.revokes == 1, "restored session logout");
    }
    {
        Control c;
        {
            SessionManager manager(std::make_unique<Backend>(c));
            Check(manager.BeginSignIn(), "login");
            Wait(manager, SessionPhase::SignedIn);
            manager.SignOut();
        }
        Check(c.forgets >= 1, "shutdown skipped explicit logout");
    }
    {
        Control c; c.failRemember = true;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn(), "login");
        Wait(manager, SessionPhase::Failed);
        Check(!manager.Snapshot().player && manager.Snapshot().error == SignInStatus::CredentialStorageFailed &&
              c.forgets == 1 && c.revokes == 1, "failed write leaked session");
    }
    {
        Control c; c.blockLogin = true;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn() && !manager.BeginSignIn(), "duplicate login");
        Until([&]{ return c.entered.load(); }, "login did not start");
        manager.SignOut();
        Check(!manager.Snapshot().player && !manager.BeginSignIn(), "signout race");
        c.release = true;
        Wait(manager, SessionPhase::SignedOut);
        Check(c.revokes == 1 && c.revoked == "refresh.a" && !manager.Snapshot().player,
            "late login was not revoked");
        Check(manager.BeginSignIn(), "relogin failed");
        Wait(manager, SessionPhase::SignedIn);
        Check(manager.Snapshot().player->id == "player-a", "missing player");
        manager.SignOut();
        Wait(manager, SessionPhase::SignedOut);
        Check(c.revokes == 2, "second signout");
    }
    {
        Control c; c.due = true;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn(), "login");
        Until([&]{ return c.refreshes == 1 && manager.Snapshot().phase == SessionPhase::SignedIn; }, "refresh");
        manager.SignOut();
        Wait(manager, SessionPhase::SignedOut);
        Check(c.revoked == "refresh.b", "old refresh credential revoked instead of rotated one");
    }
    constexpr auto id="10000000-0000-0000-0000-000000000001";
    for(bool late:{false,true}){
        Control c;c.blockOwnerSet=late;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(!manager.BeginOwnerSet("local"),"anonymous owner library");
        Check(manager.BeginSignIn(),"owner library login");Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginOwnerSet("local"),"queue owner lookup");
        Until([&]{return c.ownerSetEntered.load();},"owner lookup started");
        if(late){
            manager.SignOut();
            Check(manager.OwnerSetSnapshot().phase==MapFetchPhase::Idle,"clear owner identity on signout");
            c.ownerSetRelease=true;Wait(manager,SessionPhase::SignedOut);
            Check(!manager.OwnerSetSnapshot().entry&&manager.OwnerSetSnapshot().playerId.empty(),"late owner identity discarded");
        }else{
            Until([&]{return manager.OwnerSetSnapshot().phase==MapFetchPhase::Succeeded;},"owner lookup succeeded");
            auto snapshot=manager.OwnerSetSnapshot();
            Check(snapshot.entry&&snapshot.entry->authoringId=="local"&&snapshot.playerId=="player-a","owner identity bound");
            Check(!manager.BeginSetVisibility(snapshot.revision+1,true),"stale visibility confirmation");
            Check(manager.BeginSetVisibility(snapshot.revision,true),"withdraw owner set");
            Until([&]{return manager.OwnerSetSnapshot().phase==MapFetchPhase::Succeeded;},"withdraw complete");
            auto hidden=manager.OwnerSetSnapshot();
            Check(hidden.entry&&hidden.entry->visibility=="withdrawn"&&hidden.entry->visibilityVersion==1,"withdraw receipt");
            Check(manager.BeginSetVisibility(hidden.revision,false),"restore owner set");
            Until([&]{return manager.OwnerSetSnapshot().phase==MapFetchPhase::Succeeded;},"restore complete");
            Check(manager.OwnerSetSnapshot().entry->visibility=="published","restore receipt");
        }
    }
    for(bool late:{false,true}){
        Control c;c.blockPublication=late;
        const online::PublicationRequest request{id,{123,std::string(64,'a')}};
        const auto path=fs::absolute("publication.locuspack");
        SessionManager manager(std::make_unique<Backend>(c));
        Check(!manager.BeginPublication(request,path),"anonymous publication");
        Check(manager.BeginSignIn(),"publication login");
        Wait(manager,SessionPhase::SignedIn);
        Check(!manager.BeginPublication(request,fs::path("relative")),"relative archive");
        Check(!manager.BeginPublication(request,path,"player-b"),"wrong publication owner");
        Check(manager.BeginPublication(request,path),"publication queued");
        Until([&]{return c.publicationEntered.load();},"publication started");
        if(late){
            Check(!manager.BeginCatalog()&&!manager.BeginPublication(request,path),"publication excludes content operations");
            manager.SignOut();
            Check(manager.PublicationSnapshot().phase==MapFetchPhase::Idle,"clear publication on logout");
            c.publicationRelease=true;
            Wait(manager,SessionPhase::SignedOut);
            Check(!manager.PublicationSnapshot().receipt&&manager.PublicationSnapshot().playerId.empty(),"late publication discarded");
        }else{
            Until([&]{return manager.PublicationSnapshot().phase==MapFetchPhase::Failed;},"ambiguous publication");
            auto view=manager.PublicationSnapshot();
            Check(view.status==online::PublicationStatus::TransportFailed&&
                !manager.BeginPublication({ "40000000-0000-0000-0000-000000000001",request.archive},path),
                "ambiguous publication cannot be replaced");
            Check(!manager.RefreshPublication(view.revision-1,true)&&manager.RefreshPublication(view.revision,true),"same UUID retry");
            Until([&]{return manager.PublicationSnapshot().phase==MapFetchPhase::Succeeded;},"queued receipt");
            view=manager.PublicationSnapshot();
            Check(view.receipt&&view.receipt->state==online::PublicationState::Queued&&view.playerId=="player-a","queued not published");
            Check(manager.RefreshPublication(view.revision,true),"poll known receipt");
            Until([&]{auto snapshot=manager.PublicationSnapshot();return snapshot.receipt&&
                snapshot.receipt->state==online::PublicationState::Succeeded;},"published receipt");
            Check(c.publicationRequests.size()==3&&c.publicationUploads==std::vector<bool>{true,true,false},"retry and poll mode");
            for(const auto& sent:c.publicationRequests)
                Check(sent.requestId==request.requestId&&sent.archive.sha256==request.archive.sha256,"immutable request");
            Check(!manager.RefreshPublication(manager.PublicationSnapshot().revision,true),"terminal cannot reupload");
        }
    }
    {
        Control c;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(!manager.BeginMapFetch(id),"anonymous fetch");
        Check(manager.BeginSignIn(),"login");
        Wait(manager,SessionPhase::SignedIn);
        Check(!manager.BeginMapFetch("../bad"),"invalid UUID");
        Check(manager.BeginMapFetch(id),"fetch");
        Until([&]{return manager.MapFetchSnapshot().phase==MapFetchPhase::Succeeded;},"map success");
        auto view=manager.MapFetchSnapshot();
        Check(view.playerId=="player-a"&&view.revisionId==id&&c.mapCalls==1,"map result binding");
        manager.SignOut();
        Check(manager.MapFetchSnapshot().phase==MapFetchPhase::Idle &&
              manager.MapFetchSnapshot().playerId.empty(),"logout leaked map result");
        Wait(manager,SessionPhase::SignedOut);
    }
    for (bool logout : {false,true}) {
        Control c; c.blockMap=true;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn(),"login");
        Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginMapFetch(id),"fetch");
        Until([&]{return c.mapEntered.load();},"map not running");
        Check(manager.MapFetchSnapshot().phase==MapFetchPhase::Running &&
            !manager.BeginMapFetch(id),"concurrent map fetch");
        if(logout) {
            manager.SignOut();
            Check(!manager.Snapshot().player && manager.MapFetchSnapshot().phase==MapFetchPhase::Idle,
                "logout did not immediately clear map state");
        } else {
            manager.CancelMapFetch();
            Check(!manager.BeginMapFetch(id),"cancel reused live cancellation flag");
        }
        c.mapRelease=true;
        if(logout) {
            Wait(manager,SessionPhase::SignedOut);
            Check(c.mapCancelled&&manager.MapFetchSnapshot().phase==MapFetchPhase::Idle,"late result after logout");
            Check(manager.BeginSignIn(),"relogin");
            Wait(manager,SessionPhase::SignedIn);
            Check(manager.MapFetchSnapshot().phase==MapFetchPhase::Idle,"old result in new session");
        } else {
            Until([&]{return manager.MapFetchSnapshot().phase==MapFetchPhase::Cancelled;},"map cancellation");
            Check(c.mapCancelled&&manager.Snapshot().phase==SessionPhase::SignedIn,"cancel affected account");
        }
        Check(manager.BeginMapFetch(id),"retry");
        Until([&]{return manager.MapFetchSnapshot().phase==MapFetchPhase::Succeeded;},"map retry");
        Check(c.mapCalls==2 && !c.mapCancelled,"retry cancellation flag");
    }
    {
        Control c; c.mapStatus=online::FetchStatus::Unauthorized;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn(),"login");
        Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginMapFetch(id),"fetch");
        Until([&]{return manager.MapFetchSnapshot().phase==MapFetchPhase::Failed;},"map failure");
        Check(manager.MapFetchSnapshot().status==online::FetchStatus::Unauthorized &&
              c.mapCalls==1,"failed fetch retried silently");
    }
    {
        Control c;c.downloadJournal=true;c.downloadPending=true;
        c.mapStatus=online::FetchStatus::TransportFailed;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn(),"recover download login");
        Wait(manager,SessionPhase::SignedIn);
        auto map=manager.MapFetchSnapshot();
        Check(map.pending&&map.phase==MapFetchPhase::Cancelled&&map.revisionId==id&&c.mapCalls==0,
            "recovered download is paused without network transfer");
        Check(!manager.BeginMapFetch("20000000-0000-0000-0000-000000000002")&&
            !manager.RetryMapFetch(map.revision-1)&&!manager.DiscardMapFetch(map.revision-1),
            "pending identity and stale commands guarded");
        Check(manager.RetryMapFetch(map.revision),"resume recovered download");
        Until([&]{return manager.MapFetchSnapshot().phase==MapFetchPhase::Failed;},"failed download");
        map=manager.MapFetchSnapshot();
        Check(map.pending&&c.downloadPending&&c.mapCalls==1,"failed transfer keeps intent");
        manager.SignOut();Wait(manager,SessionPhase::SignedOut);
        Check(!manager.MapFetchSnapshot().pending,"logout clears download view");
        Check(manager.BeginSignIn(),"return to owner");Wait(manager,SessionPhase::SignedIn);
        map=manager.MapFetchSnapshot();
        Check(map.pending&&manager.DiscardMapFetch(map.revision),"discard exact recovered request");
        Until([&]{return manager.MapFetchSnapshot().phase==MapFetchPhase::Idle;},"discard complete");
        Check(!manager.MapFetchSnapshot().pending&&!c.downloadPending&&c.mapDiscards==1,
            "discard leaves no pending request");
        c.mapStatus=online::FetchStatus::Success;
        Check(manager.BeginMapFetch(id),"new download after discard");
        Until([&]{return manager.MapFetchSnapshot().phase==MapFetchPhase::Succeeded;},"new download");
        Check(!manager.MapFetchSnapshot().pending&&c.mapCalls==2,"successful transfer retires request");
    }
    {
        Control c;
        c.blockCatalog=true;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn(),"search login");
        Wait(manager,SessionPhase::SignedIn);
        online::CatalogQuery old;old.text="old search";
        online::CatalogQuery latest;latest.text="new search";
        Check(manager.BeginCatalogSearch(old),"first search");
        Until([&]{return c.catalogEntered.load();},"old request started");
        Check(manager.BeginCatalogSearch(latest),"supersede in-flight search");
        const auto queued=manager.CatalogSnapshot();
        Check(queued.phase==MapFetchPhase::Queued&&!queued.page&&queued.query.text==latest.text,
            "old page not selectable during new query");
        c.catalogRelease=true;
        Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"new search result");
        auto view=manager.CatalogSnapshot();
        Check(view.page&&view.page->items[0].title==latest.text&&view.query.text==latest.text&&c.catalogCalls==2,
            "late old search never replaces new result");
        Check(manager.BeginCatalog(true),"filtered next page");
        Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"filtered next result");
        Check(manager.CatalogSnapshot().page->items[0].title==latest.text,"pagination preserves query");
    }
    {
        Control c;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(!manager.BeginHistory(),"anonymous history");
        Check(!manager.BeginCatalog(),"anonymous catalog");
        app::OnlineScreenController screen;
        Check(!screen.Enter(nullptr,true) && !screen.Enter(&manager,true),"online screen requires account");
        Check(manager.BeginSignIn(),"login");
        Wait(manager,SessionPhase::SignedIn);
        Check(!manager.BeginHistory(true),"history next without page");
        Check(manager.BeginHistory(),"request history");
        Until([&]{return manager.HistorySnapshot().phase==MapFetchPhase::Succeeded;},"history page");
        const auto history=manager.HistorySnapshot();
        Check(history.page&&history.playerId=="player-a"&&history.page->items.size()==1&&
            history.page->items[0].pp==12.0&&!manager.BeginHistory(true),"owner-bound history");
        Check(!manager.BeginCatalog(true),"next without page");
        Check(!screen.Enter(&manager,false),"online screen requires presenter");
        Check(screen.Enter(&manager,true),"online screen enters catalog");
        Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"catalog page");
        const auto first=manager.CatalogSnapshot();
        Check(first.page&&first.playerId=="player-a"&&first.page->next==id,"first catalog snapshot");
        const auto browser=manager.BrowserSnapshot();
        Check(browser.session.player&&browser.session.player->id==first.playerId&&
            browser.catalog.page==first.page&&browser.history.page==history.page,
            "coherent browser snapshot shares immutable pages");
        app::CatalogCommand download; download.action=app::CatalogAction::Download;
        download.revisionId=id; download.pageRevision=first.revision;
        screen.Apply(manager,download);
        Until([&]{return manager.MapFetchSnapshot().phase==MapFetchPhase::Succeeded;},"selected map");
        screen.Apply(manager,{app::CatalogAction::Next});
        Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"next result");
        const auto last=manager.CatalogSnapshot();
        Check(last.page&&last.page->next.empty()&&last.page->items[0].revisionId!=id&&
            c.catalogCalls==2&&!manager.BeginCatalog(true),"last page");
        Check(!manager.BeginCatalogMapFetch(id,first.revision)&&
            !manager.BeginCatalogMapFetch(id,last.revision),"stale selection");
        Check(first.page->items[0].revisionId==id,"immutable previous page");
        download.action=app::CatalogAction::Play;
        screen.Apply(manager,download);
        Check(!screen.PlaybackError().empty(),"stale launch reports an error");
        screen.Leave(&manager);
        manager.SignOut();
        const auto signedOut=manager.BrowserSnapshot();
        Check(!signedOut.session.player&&!signedOut.catalog.page&&!signedOut.history.page&&
            browser.catalog.page==first.page,"logout clears aggregate without mutating borrowed snapshots");
        Wait(manager,SessionPhase::SignedOut);
    }
    {
        Control c;SessionManager manager(std::make_unique<Backend>(c));
        Check(!manager.BeginReviewQueue(),"anonymous review queue");
        Check(manager.BeginSignIn(),"review sign-in");Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginReviewQueue(),"review queue");
        Until([&]{return manager.ReviewSnapshot().phase==MapFetchPhase::Succeeded;},"review queue ready");
        auto page=manager.ReviewSnapshot();
        auto target=page.page->items.front().revisionId;
        Check(!manager.BeginReviewDecision(page.revision-1,target,"qualify","Reason"),"stale review selection");
        Check(!manager.BeginReviewDecision(page.revision,target,"rank","Reason"),"invalid transition");
        Check(manager.BeginReviewDecision(page.revision,target,"qualify","Reason"),"review decision");
        Until([&]{return manager.ReviewSnapshot().phase==MapFetchPhase::Succeeded;},"review decision ready");
        page=manager.ReviewSnapshot();
        Check(page.page->items.front().status=="qualified"&&!page.request.decision,"successful decision is not retried");
        manager.SignOut();Wait(manager,SessionPhase::SignedOut);
        Check(!manager.ReviewSnapshot().page,"logout clears review");
    }
    for(int mode:{0,1,2}){
        Control c;c.blockRanking=mode!=0;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(!manager.BeginRanking(),"anonymous ranking");
        Check(manager.BeginSignIn(),"ranking login");
        Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginRanking(),"ranking request");
        Until([&]{return c.rankingEntered.load();},"ranking started");
        if(mode==2){
            manager.SignOut();
            Check(!manager.RankingSnapshot().page&&manager.RankingSnapshot().playerId.empty(),"logout clears ranking");
            c.rankingRelease=true;Wait(manager,SessionPhase::SignedOut);
            Check(!manager.RankingSnapshot().page,"late ranking ignored");
        }else if(mode==1){
            const online::PublicationRequest publication{id,{123,std::string(64,'a')}};
            Check(!manager.BeginCatalog()&&!manager.BeginHistory()&&!manager.BeginRanking()&&
                !manager.BeginMapFetch(id)&&!manager.BeginProfile(id)&&
                !manager.BeginLeaderboard(id,manager.CatalogSnapshot().revision)&&
                !manager.BeginPublication(publication,fs::absolute("publication.locuspack"))&&
                !manager.BeginOnlineLaunch(id,manager.CatalogSnapshot().revision,100,0),
                "ranking excludes every other user content operation and launch");
            manager.CancelRanking();c.rankingRelease=true;
            Until([&]{return manager.RankingSnapshot().phase==MapFetchPhase::Cancelled;},"ranking cancelled");
            Check(!manager.RankingSnapshot().page,"cancelled ranking ignored");
        }else{
            Until([&]{return manager.RankingSnapshot().phase==MapFetchPhase::Succeeded;},"ranking fetched");
            const auto view=manager.RankingSnapshot();
            Check(view.page&&view.playerId=="player-a"&&view.page->items.front().totalPp==39.5,"owner scoped ranking");
        }
    }
    for(int mode:{0,1,2,3}){
        Control c;c.blockProfile=mode==1||mode==2;c.wrongProfile=mode==3;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(!manager.BeginProfile(id),"anonymous profile");
        Check(manager.BeginSignIn(),"profile login");
        Wait(manager,SessionPhase::SignedIn);
        Check(!manager.BeginProfile("../bad"),"invalid profile target");
        Check(!manager.BeginProfile(id,true,0),"no unbound profile cursor");
        Check(manager.BeginProfile(id),"profile request");
        Until([&]{return c.profileEntered.load();},"profile started");
        if(mode==1){
            Check(!manager.BeginCatalog()&&!manager.BeginHistory()&&!manager.BeginProfile(id),"exclusive profile");
            manager.CancelProfile();c.profileRelease=true;
            Until([&]{return manager.ProfileSnapshot().phase==MapFetchPhase::Cancelled;},"profile cancelled");
            Check(!manager.ProfileSnapshot().profile,"cancelled profile ignored");
        }else if(mode==2){
            manager.SignOut();
            Check(!manager.ProfileSnapshot().profile&&manager.ProfileSnapshot().targetId.empty(),"logout clears profile");
            c.profileRelease=true;
            Wait(manager,SessionPhase::SignedOut);
            Check(!manager.ProfileSnapshot().profile,"late profile ignored");
        }else if(mode==3){
            Until([&]{return manager.ProfileSnapshot().phase==MapFetchPhase::Failed;},"wrong profile rejected");
            Check(manager.ProfileSnapshot().status==online::FetchStatus::InvalidDescriptor&&
                !manager.ProfileSnapshot().profile,"profile identity mismatch");
        }else{
            Until([&]{return manager.ProfileSnapshot().phase==MapFetchPhase::Succeeded;},"profile fetched");
            const auto profile=manager.ProfileSnapshot();
            Check(profile.playerId=="player-a"&&profile.targetId==id&&profile.profile&&
                profile.profile->displayName=="Beta"&&profile.profile->id==id,"owner and target scoped profile");
        }
    }
    {
        LaunchFixture fixture;Control c;c.fixture=&fixture;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn(),"spectator login");Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginCatalog(),"spectator catalog");
        Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"spectator catalog ready");
        const auto catalog=manager.CatalogSnapshot();
        Check(manager.BeginLeaderboard(catalog.page->items.front().revisionId,catalog.revision),"spectator board");
        Until([&]{return manager.LeaderboardSnapshot().phase==MapFetchPhase::Succeeded;},"spectator board ready");
        const auto board=manager.LeaderboardSnapshot();
        const auto attemptId=board.page->items.front().attemptId;
        Check(!manager.BeginPublicReplay(attemptId,board.revision-1,false),"stale spectator selection");
        Check(manager.BeginPublicReplay(attemptId,board.revision,false),"watch selected public score");
        Until([&]{return manager.LaunchSnapshot().phase==LaunchPhase::Ready;},"spectator ready");
        Check(c.issues==0&&c.keys==0,"spectator never issues attempt");
        auto lease=manager.TakeOnlineLaunch(manager.LaunchSnapshot().revision);
        Check(lease&&lease->IsSpectator(),"spectator-only lease");
        auto trace=lease->TakeSpectatorTrace();
        Check(trace&&!lease->TakeSpectatorTrace()&&!manager.CaptureOnlineReplay(*lease,std::move(*trace),1),
            "spectator trace transfers once and cannot submit");
        Check(manager.ReturnOnlineLaunch(lease),"spectator lease retired");
        Until([&]{return fixture.Empty();},"spectator stage cleaned");
    }
    for(int mode:{0,1,2}){
        Control c;c.rankedCatalog=true;c.blockLeaderboard=mode!=0;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(!manager.BeginLeaderboard(id,0),"anonymous leaderboard");
        Check(manager.BeginSignIn(),"leaderboard login");
        Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginCatalog(),"leaderboard catalog");
        Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"ranked catalog");
        const auto first=manager.CatalogSnapshot();
        Check(!manager.BeginLeaderboard(id,first.revision-1)&&
            !manager.BeginLeaderboard("20000000-0000-0000-0000-000000000001",first.revision),"stale/foreign board selection");
        Check(manager.BeginLeaderboard(id,first.revision),"selected leaderboard");
        Until([&]{return c.leaderboardEntered.load();},"leaderboard started");
        if(mode==2){
            Check(!manager.BeginCatalog()&&!manager.BeginHistory()&&!manager.BeginMapFetch(id),"exclusive leaderboard");
            manager.SignOut();
            Check(!manager.LeaderboardSnapshot().page&&manager.LeaderboardSnapshot().playerId.empty(),"logout clears board");
            c.leaderboardRelease=true;
            Wait(manager,SessionPhase::SignedOut);
            Check(!manager.LeaderboardSnapshot().page,"late board ignored");
        }else if(mode==1){
            manager.CancelLeaderboard();c.leaderboardRelease=true;
            Until([&]{return manager.LeaderboardSnapshot().phase==MapFetchPhase::Cancelled;},"board cancellation");
            Check(!manager.LeaderboardSnapshot().page,"cancelled board ignored");
        }else{
            Until([&]{return manager.LeaderboardSnapshot().phase==MapFetchPhase::Succeeded;},"board fetched");
            const auto board=manager.LeaderboardSnapshot();
            Check(board.playerId=="player-a"&&board.page&&board.page->revisionId==id&&
                board.page->items[0].pp==12.0&&c.leaderboardCalls==1,"bound ranked snapshot");
            Check(manager.BeginCatalog(true),"next unranked catalog");
            Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"unranked catalog");
            const auto next=manager.CatalogSnapshot();
            Check(!manager.BeginLeaderboard(id,first.revision)&&
                manager.BeginLeaderboard(next.page->items.front().revisionId,next.revision),"unranked board allowed, stale page denied");
            Until([&]{return manager.LeaderboardSnapshot().phase==MapFetchPhase::Succeeded;},"unranked board ready");
        }
    }
    for(bool logout:{false,true}) {
        Control c;c.blockCatalog=true;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn(),"login");
        Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginCatalog(),"catalog");
        Until([&]{return c.catalogEntered.load();},"catalog entered");
        Check(!manager.BeginCatalog()&&!manager.BeginMapFetch(id),"exclusive content operation");
        if(logout) manager.SignOut();
        else manager.CancelCatalog();
        c.catalogRelease=true;
        if(logout) {
            Wait(manager,SessionPhase::SignedOut);
            Check(manager.CatalogSnapshot().phase==MapFetchPhase::Idle&&!manager.CatalogSnapshot().page,
                "late catalog after logout");
        } else {
            Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Cancelled;},"catalog cancelled");
            Check(!manager.CatalogSnapshot().page&&manager.Snapshot().phase==SessionPhase::SignedIn,
                "catalog cancellation");
        }
        Check(c.catalogCancelled,"catalog cancel flag");
    }
    {
        LaunchFixture fixture;
        Control c;c.fixture=&fixture;
        const std::string origin(64,'a');
        SessionManager manager(std::make_unique<Backend>(c),origin);
        const auto& r=fixture.revision;
        online::InstalledTarget target{origin,r.setId,r.publicationId,r.authoringDifficultyId,r.gameplaySha256};
        const auto play=std::make_pair(125,core::ModFlags(32));
        Check(!manager.BeginInstalledCatalog(target,play),"anonymous installed launch");
        Check(manager.BeginSignIn(),"installed login");Wait(manager,SessionPhase::SignedIn);
        auto wrong=target;wrong.originKey=std::string(64,'b');
        Check(!manager.BeginInstalledCatalog(wrong,play),"foreign origin rejected");
        auto stale=target;stale.publicationId="40000000-0000-0000-0000-000000000002";
        Check(manager.BeginInstalledCatalog(stale,play),"stale publication lookup");
        Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"stale lookup done");
        Check(c.prepares==0&&c.issues==0&&manager.LaunchSnapshot().phase==LaunchPhase::Idle,
            "changed publication never auto-launches");
        auto corrupt=target;corrupt.gameplaySha256=std::string(64,'0');
        Check(manager.BeginInstalledCatalog(corrupt,play),"digest lookup");
        Until([&]{return manager.LaunchSnapshot().phase==LaunchPhase::Failed;},"digest rejected");
        Check(manager.LaunchSnapshot().preparationStatus==online::FetchStatus::IntegrityFailed&&c.issues==0,
            "mismatched digest never issues attempt");
        Until([&]{return fixture.Empty();},"digest lease retired");
        Check(manager.BeginInstalledCatalog(target,play),"installed exact launch");
        Until([&]{return manager.LaunchSnapshot().phase==LaunchPhase::Ready;},"installed launch ready");
        Check(c.prepares==2&&c.issues==1,"exact installed target issues one attempt");
        auto lease=manager.TakeOnlineLaunch(manager.LaunchSnapshot().revision);
        Check(lease&&lease->Map().Identity().publicationId==r.publicationId,"installed publication bound");
        Check(manager.ReturnOnlineLaunch(lease),"installed lease return");
    }
    {
        LaunchFixture fixture;
        Control c;c.fixture=&fixture;c.failFirstIssue=true;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(!manager.BeginOnlineLaunch(id,0,125,32),"anonymous launch");
        Check(manager.BeginSignIn(),"login");Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginCatalog(),"catalog");
        Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"launch catalog");
        const auto page=manager.CatalogSnapshot().revision;
        Check(!manager.BeginOnlineLaunch(id,page-1,125,32)&&!manager.BeginOnlineLaunch(id,page,100,64)&&
            !manager.BeginOnlineLaunch(id,page,100,3),"stale or assisted launch");
        Check(manager.BeginOnlineLaunch(id,page,125,32),"launch queued");
        Until([&]{return manager.LaunchSnapshot().phase==LaunchPhase::Retryable;},"ambiguous failure");
        const auto retry=manager.LaunchSnapshot();
        Check(retry.attemptStatus==online::AttemptStatus::TransportFailed&&c.prepares==1&&c.keys==1&&
            c.issues==1&&!manager.BeginCatalog()&&!manager.BeginMapFetch(id)&&
             !manager.BeginHistory()&&!manager.BeginRanking()&&!manager.BeginProfile(id)&&
            !manager.BeginOnlineLaunch(id,page,125,32)&&!manager.RetryOnlineLaunch(retry.revision-1),
            "retry holds exact operation");
        Check(manager.RetryOnlineLaunch(retry.revision),"retry");
        Until([&]{return manager.LaunchSnapshot().phase==LaunchPhase::Ready;},"launch ready");
        const auto ready=manager.LaunchSnapshot();
        Check(c.prepares==1&&c.keys==1&&c.issues==2&&c.requests[0].requestId==c.requests[1].requestId&&
            c.requests[0].gameplaySha256==c.requests[1].gameplaySha256&&c.requests[1].ratePercent==125,
            "retry reuses key and verified resources");
        Check(!manager.TakeOnlineLaunch(ready.revision-1),"stale take");
        app::OnlineAttemptSession attempt;
        Check(attempt.TryActivate(manager,[&](const auto& launch) {
            Check(launch.PlayerId()=="player-a"&&launch.Map().Identity().revisionId==id&&
                launch.Attempt().Mods().randomSeed==1234&&launch.Attempt().Mods().RatePercent()==125,
                "activation receives exact authorized attempt");
            return true;
        })==app::OnlineActivation::Activated && attempt &&
            !manager.TakeOnlineLaunch(ready.revision)&&!manager.BeginOnlineLaunch(id,page,125,32),
            "one shot handoff");
        Check(attempt.TryActivate(manager,[](const auto&){return false;})==app::OnlineActivation::NotReady,
            "active attempt cannot be replaced");
        const auto audio=attempt.Map().Audio();
        manager.SignOut();Wait(manager,SessionPhase::SignedOut);
        Check(manager.LaunchSnapshot().phase==LaunchPhase::Idle&&fs::exists(audio),"logout preserves leased resources");
        attempt.Release();
        Check(!attempt,"return lease after logout");
        Until([&]{return fixture.Empty();},"worker cleans returned resources");
        Check(!fs::exists(audio),"stage removed");
    }
    // A renderer/decoder activation failure must never strand a taken
    // attempt in the account manager, even if the activation throws.
    for (bool throws:{false,true}) {
        LaunchFixture fixture;Control c;c.fixture=&fixture;
        SessionManager manager(std::make_unique<Backend>(c));
        app::OnlineAttemptSession attempt;
        Check(attempt.TryActivate(manager,[](const auto&){return true;})==app::OnlineActivation::NotReady,
            "idle attempt does not call activation");
        Check(manager.BeginSignIn(),"activation login");Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginCatalog(),"activation catalog");
        Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"activation page");
        Check(manager.BeginOnlineLaunch(id,manager.CatalogSnapshot().revision,125,32),"activation launch");
        Until([&]{return manager.LaunchSnapshot().phase==LaunchPhase::Ready;},"activation ready");
        bool caught=false;
        try {
            Check(attempt.TryActivate(manager,[&](const auto&) {
                if (throws) throw std::runtime_error("decoder failure");
                return false;
            })==app::OnlineActivation::Failed,"activation failure");
        } catch (const std::runtime_error&) { caught=true; }
        Check(caught==throws && !attempt,"failed activation releases ownership");
        Until([&]{return fixture.Empty();},"failed activation staging cleaned");
        Check(manager.BeginCatalog(),"failed activation does not block catalog");
    }
    for (bool cancel:{false,true}) {
        LaunchFixture fixture;Control c;c.fixture=&fixture;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn(),"async launch login");Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginCatalog(),"async launch catalog");
        Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"async launch page");
        Check(manager.BeginOnlineLaunch(id,manager.CatalogSnapshot().revision,125,32),"async launch queued");
        Until([&]{return manager.LaunchSnapshot().phase==LaunchPhase::Ready;},"async launch ready");
        std::atomic_bool entered{false},unblock{false},alive{false};
        app::OnlineAttemptSession attempt;
        const auto caller=std::this_thread::get_id();
        unsigned commits=0;
        std::string error;
        const app::OnlineAttemptSession::Prepare prepare=[&](const auto& launch,const std::atomic_bool&) {
            entered.store(true);
            while (!unblock.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            alive.store(fs::exists(launch.Map().Audio()) && std::this_thread::get_id()!=caller);
            return app::OnlineAttemptSession::PreparedActivation{
                [&](double,std::string&) { ++commits;return std::this_thread::get_id()==caller; },{}};
        };
        Check(attempt.PollActivation(manager,true,prepare,0,error)==app::OnlineActivation::Pending &&
            !attempt && attempt.Preparing(),"taken lease is not an active game");
        Until([&]{return entered.load();},"async worker started");
        if (cancel) {
            attempt.CancelPreparation();
            Check(attempt.PollActivation(manager,false,prepare,0,error)==app::OnlineActivation::Pending,
                "cancel does not block or retire a running reader");
        }
        unblock.store(true);
        app::OnlineActivation final=app::OnlineActivation::Pending;
        Until([&]{final=attempt.PollActivation(manager,!cancel,prepare,1,error);
            return final!=app::OnlineActivation::Pending;},"async launch drained");
        Check(alive.load() && commits==(cancel?0u:1u) &&
            (cancel? final==app::OnlineActivation::NotReady && !attempt:
                final==app::OnlineActivation::Activated && bool(attempt)),
            "cancelled reader retains resources; only current result commits on owner");
        attempt.Release();
        Until([&]{return fixture.Empty();},"async launch resources retired");
    }
    for (bool variableRate:{false,true}) {
        LaunchFixture fixture;Control c;c.fixture=&fixture;c.outbox=true;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn(),"completion login");Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginCatalog(),"completion catalog");
        Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"completion page");
        Check(manager.BeginOnlineLaunch(id,manager.CatalogSnapshot().revision,125,32),"completion launch");
        Until([&]{return manager.LaunchSnapshot().phase==LaunchPhase::Ready;},"completion ready");
        {
            app::OnlineAttemptSession attempt;
            Check(attempt.TryActivate(manager,[](const auto&){return true;})==app::OnlineActivation::Activated,
                "completion activate");
            core::ReplayTrace trace;
            trace.judgementVersion=core::kJudgementRulesVersion;
            trace.offsetSeconds=attempt.Map().Chart().offsetSeconds;
            trace.ratePercent=125;trace.modFlags=32;trace.modSeed=1234;
            trace.events={{core::ReplayAction::Up,1.0},{core::ReplayAction::Finish,0.0}};
            auto bad=trace;
            bad.modSeed=variableRate ? 1234 : 999;
            Check(!attempt.Complete(std::move(bad),false,variableRate,3) &&
                attempt.Result(false).status=="REPLAY NOT CAPTURED",
                "invalid completion never queues a replay");
            Check(!attempt.Complete(std::move(trace),false,false,3) &&
                manager.ReplaySaveSnapshot().phase==ReplaySavePhase::Idle,
                "a rejected completed edge cannot be replayed");
            // Deliberately omit explicit Release: destructor must retire
            // the owned lease before the still-live manager shuts down.
        }
        Until([&]{return fixture.Empty();},"attempt destructor retires staging");
        Check(c.saves==0 && c.submits==0,"no rejected completion submitted");
    }
    for(bool duringIssue:{false,true}) for(bool logout:{false,true}) {
        LaunchFixture fixture;Control c;c.fixture=&fixture;c.blockPrepare=!duringIssue;c.blockIssue=duringIssue;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn(),"login");Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginCatalog(),"catalog");
        Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"catalog");
        Check(manager.BeginOnlineLaunch(id,manager.CatalogSnapshot().revision,125,32),"launch");
        Until([&]{return duringIssue?c.issueEntered.load():c.prepareEntered.load();},"operation entered");
        if(logout)manager.SignOut();else manager.CancelOnlineLaunch();
        c.prepareRelease=true;c.issueRelease=true;
        if(logout)Wait(manager,SessionPhase::SignedOut);
        else Until([&]{return manager.LaunchSnapshot().phase==LaunchPhase::Cancelled;},"cancelled launch");
        Until([&]{return fixture.Empty();},"late resources cleaned");
        Check(!manager.TakeOnlineLaunch(manager.LaunchSnapshot().revision)&&
            c.issues==(duringIssue?1:0),"late launch cannot publish");
    }
    {
        LaunchFixture fixture;Control c;c.fixture=&fixture;c.wrongReceipt=true;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn(),"login");Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginCatalog(),"catalog");
        Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"catalog");
        Check(manager.BeginOnlineLaunch(id,manager.CatalogSnapshot().revision,125,32),"launch");
        Until([&]{return manager.LaunchSnapshot().phase==LaunchPhase::Retryable;},"mismatched response");
        Check(manager.LaunchSnapshot().attemptStatus==online::AttemptStatus::InvalidResponse&&
            !manager.TakeOnlineLaunch(manager.LaunchSnapshot().revision),"no mismatched attempt");
        manager.CancelOnlineLaunch();
        Until([&]{return fixture.Empty();},"discard retry resources");
    }
    for(bool logout:{false,true}){
        LaunchFixture fixture;Control c;c.fixture=&fixture;c.outbox=true;c.failSubmit=true;
        std::string requestId;
        {
            SessionManager manager(std::make_unique<Backend>(c));
            Check(manager.BeginSignIn(),"outbox login");Wait(manager,SessionPhase::SignedIn);
            Check(manager.BeginCatalog(),"outbox catalog");
            Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"outbox page");
            Check(manager.BeginOnlineLaunch(id,manager.CatalogSnapshot().revision,125,32),"outbox launch");
            Until([&]{return manager.LaunchSnapshot().phase==LaunchPhase::Ready;},"outbox ready");
            app::OnlineAttemptSession attempt;
            Check(attempt.TryActivate(manager,[&](const auto& launch){
                requestId=launch.Attempt().request.requestId;
                return true;
            })==app::OnlineActivation::Activated,"outbox take");
            if(logout){manager.SignOut();Wait(manager,SessionPhase::SignedOut);}
            core::ReplayTrace trace;
            trace.judgementVersion=core::kJudgementRulesVersion;
            trace.offsetSeconds=attempt.Map().Chart().offsetSeconds;
            trace.ratePercent=125;trace.modFlags=32;trace.modSeed=1234;
            trace.events={{core::ReplayAction::Up,1.0},{core::ReplayAction::Finish,0.0}};
            Check(attempt.Complete(std::move(trace),false,false,0),"capture completed replay");
            Check(!attempt.Complete({},false,false,0),"capture once");
            attempt.Release();
            Check(!attempt,"release replay launch");
            if(!logout){
                Until([&]{return manager.ReplayQueueSnapshot().status==online::SubmissionStatus::TransportFailed;},"network failure");
                Check(manager.ReplaySaveSnapshot().phase==ReplaySavePhase::Saved,"durable before upload");
                const auto q=manager.ReplayQueueSnapshot();
                Check(q.entries&&q.entries->size()==1&&q.entries->front().requestId==requestId&&
                    q.entries->front().status==online::SubmissionStatus::TransportFailed,"individual queue status");
                Check(!manager.BeginQueueAction(ReplayQueueAction::Discard,requestId,q.revision-1)&&
                    !manager.BeginQueueAction(ReplayQueueAction::Retry,id,q.revision),"stale or absent command");
                const auto submits=c.submits.load();
                Check(manager.BeginQueueAction(ReplayQueueAction::Retry,requestId,q.revision),"manual retry");
                Until([&]{return manager.ReplayQueueSnapshot().commandStatus==QueueCommandStatus::Failed;},"manual retry failed");
                Check(c.submits==submits+1,"manual retry preserves original request");
            }
            // In logout case immediately destroy manager: it must drain save.
        }
        online::PendingReplay pending;std::string error;
        Check(online::LoadPendingReplay(fixture.store,"10000000-0000-0000-0000-000000000099",
            requestId,pending,error)&&pending.attempt.request.requestId==requestId,"survives shutdown");
        if(logout)Check(c.submits==0,"signed-out completion not submitted");
        c.failSubmit=false;
        c.terminalSubmit=logout;
        {
            SessionManager resumed(std::make_unique<Backend>(c));
            Check(resumed.BeginSignIn(),"resume login");Wait(resumed,SessionPhase::SignedIn);
            if(logout){
                Until([&]{return resumed.ReplayQueueSnapshot().status==online::SubmissionStatus::Terminal;},"terminal queue record");
                const auto q=resumed.ReplayQueueSnapshot();
                Check(q.entries&&q.entries->size()==1&&q.entries->front().state==online::AttemptState::Expired,"terminal visible");
                Check(resumed.BeginQueueAction(ReplayQueueAction::Discard,requestId,q.revision),"explicit discard");
                Until([&]{return resumed.ReplayQueueSnapshot().commandStatus==QueueCommandStatus::Done;},"discard completed");
                Check(!online::LoadPendingReplay(fixture.store,"10000000-0000-0000-0000-000000000099",requestId,pending,error),
                    "discard removes local record");
            }else{
                Until([&]{return resumed.ReplayQueueSnapshot().status==online::SubmissionStatus::Accepted;},"automatic resumption");
            }
            Check(resumed.ReplayQueueSnapshot().pending==0,"pending decremented");
        }
    }
    for(bool late:{false,true}){
        LaunchFixture fixture;Control c;c.fixture=&fixture;c.outbox=true;c.blockScore=late;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn(),"score login");Wait(manager,SessionPhase::SignedIn);
        Check(manager.BeginCatalog(),"score catalog");
        Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"score page");
        Check(manager.BeginOnlineLaunch(id,manager.CatalogSnapshot().revision,125,32),"score launch");
        Until([&]{return manager.LaunchSnapshot().phase==LaunchPhase::Ready;},"score ready");
        auto launch=manager.TakeOnlineLaunch(manager.LaunchSnapshot().revision);
        Check(bool(launch),"score take");
        core::ReplayTrace trace;
        trace.judgementVersion=core::kJudgementRulesVersion;
        trace.offsetSeconds=launch->Map().Chart().offsetSeconds;
        trace.ratePercent=125;trace.modFlags=32;trace.modSeed=1234;
        trace.events={{core::ReplayAction::Up,1.0},{core::ReplayAction::Finish,0.0}};
        auto bad=trace;bad.modSeed=999;
        Check(!manager.CaptureOnlineReplay(*launch,std::move(bad),3),"reject wrong replay seed");
        Check(manager.CaptureOnlineReplay(*launch,std::move(trace),3),"score capture");
        Check(!manager.CaptureOnlineReplay(*launch,std::move(trace),3),"manager capture once");
        Until([&]{return c.scoreEntered.load();},"score poll after accept");
        if(late){
            Check(manager.ReturnOnlineLaunch(launch),"leave during poll");
            c.scoreRelease=true;
            Until([&]{return fixture.Empty();},"late score drained");
            Check(!manager.ScoreSnapshot().score&&manager.ScoreSnapshot().requestId.empty(),"late score discarded");
        }else{
            Until([&]{return manager.ScoreSnapshot().status==online::ScoreStatus::Verified;},"verified result");
            const auto score=manager.ScoreSnapshot();
            Check(score.accepted&&score.score&&score.score->attemptId==launch->Attempt().id&&
                score.requestId==launch->Attempt().request.requestId&&score.score->pp==12.5&&
                c.scorePolls==1,"verified score published once");
            manager.SignOut();Wait(manager,SessionPhase::SignedOut);
            Check(!manager.ScoreSnapshot().score,"logout clears private score");
            Check(manager.ReturnOnlineLaunch(launch),"release after logout");
        }
    }
    for (bool wrongOwner : {false, true}) {
        Control c; c.due = true; c.wrongOwner = wrongOwner;
        c.failRefresh = !wrongOwner; c.failRevoke = true;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(manager.BeginSignIn(), "login");
        Wait(manager, SessionPhase::Failed);
        const auto view = manager.Snapshot();
        Check(!view.player && view.revocationUnconfirmed && c.refreshes == 1 && c.revokes == 1,
            "failed refresh did not clear identity/stop retry");
        Check(view.error == (wrongOwner ? SignInStatus::PlayerRejected : SignInStatus::ExchangeFailed),
            "wrong failure reason");
    }
    return 0;
}
