#include "app/account_session.h"
#include <cstdlib>
#include <iostream>
#include <thread>

using namespace locus::app::account;
namespace online = locus::app::online;
using namespace std::chrono_literals;
namespace {
void Check(bool ok, const char* message) {
    if (!ok) { std::cerr << message << '\n'; std::exit(1); }
}
using Clock = std::chrono::steady_clock;
struct Control {
    std::atomic_bool entered{false}, release{false};
    std::atomic_int logins{0}, refreshes{0}, revokes{0}, restores{0}, remembers{0}, forgets{0};
    bool hasSaved = false, failRemember = false;
    std::atomic_bool mapEntered{false}, mapRelease{false}, mapCancelled{false};
    std::atomic_int mapCalls{0};
    bool blockMap = false;
    std::atomic_bool catalogEntered{false}, catalogRelease{false}, catalogCancelled{false};
    std::atomic_int catalogCalls{0};
    bool blockCatalog=false;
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
    online::CatalogResult FetchCatalog(const Session& current,std::string_view after,
                                        const std::atomic_bool& cancel) override {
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
        page.items.push_back(row);
        if(after.empty()) page.next=row.revisionId;
        return {online::FetchStatus::Success,std::move(page)};
    }
    online::FetchStatus FetchMap(const Session& current,std::string_view id,
                                 const std::atomic_bool& cancel) override {
        Check(current.player.id=="player-a" && (current.tokens.access=="access.a" || current.tokens.access=="access.b"),
            "map operation not bound to active account");
        Check(id=="10000000-0000-0000-0000-000000000001","wrong map identity");
        ++c.mapCalls;
        c.mapEntered=true;
        while(c.blockMap && !c.mapRelease.load()) std::this_thread::sleep_for(1ms);
        c.mapCancelled=cancel.load();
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
        Control c;
        SessionManager manager(std::make_unique<Backend>(c));
        Check(!manager.BeginCatalog(),"anonymous catalog");
        Check(manager.BeginSignIn(),"login");
        Wait(manager,SessionPhase::SignedIn);
        Check(!manager.BeginCatalog(true),"next without page");
        Check(manager.BeginCatalog(),"catalog");
        Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"catalog page");
        const auto first=manager.CatalogSnapshot();
        Check(first.page&&first.playerId=="player-a"&&first.page->next==id,"first catalog snapshot");
        Check(manager.BeginCatalogMapFetch(id,first.revision),"selected revision fetch");
        Until([&]{return manager.MapFetchSnapshot().phase==MapFetchPhase::Succeeded;},"selected map");
        Check(manager.BeginCatalog(true),"next page");
        Until([&]{return manager.CatalogSnapshot().phase==MapFetchPhase::Succeeded;},"next result");
        const auto last=manager.CatalogSnapshot();
        Check(last.page&&last.page->next.empty()&&last.page->items[0].revisionId!=id&&
            c.catalogCalls==2&&!manager.BeginCatalog(true),"last page");
        Check(!manager.BeginCatalogMapFetch(id,first.revision)&&
            !manager.BeginCatalogMapFetch(id,last.revision),"stale selection");
        Check(first.page->items[0].revisionId==id,"immutable previous page");
        manager.SignOut();
        Check(!manager.CatalogSnapshot().page,"logout clears catalog");
        Wait(manager,SessionPhase::SignedOut);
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
