#include "app/account_session.h"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace locus::app::account {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

// Best-effort clearing of the worker's owned token buffers. This does not
// claim to erase every transient allocator/transport copy of a credential.
void Clear(std::string& value) noexcept {
    volatile char* bytes = value.data();
    for (std::size_t i = 0; i < value.size(); ++i) bytes[i] = 0;
    value.clear();
}
void Discard(std::optional<Session>& session) noexcept {
    if (session) {
        Clear(session->tokens.access);
        Clear(session->tokens.refresh);
        session.reset();
    }
}
bool Usable(const Session& session) {
    return !session.player.id.empty() && !session.player.displayName.empty() &&
        net::ValidBearer(session.tokens.access) && net::ValidBearer(session.tokens.refresh) &&
        session.tokens.expiresIn >= 30 && session.tokens.expiresIn <= 600 &&
        session.expiresAt > Clock::now() + 5s;
}
Clock::time_point RefreshAt(const Session& session) {
    return session.expiresAt - std::min(30s, std::chrono::seconds(session.tokens.expiresIn / 2));
}
}

SessionManager::SessionManager(std::unique_ptr<SessionBackend> backend)
    : backend_(std::move(backend)) {
    if (!backend_) throw std::invalid_argument("Account session backend required");
    worker_ = std::thread([this] { Run(); });
}
SessionManager::~SessionManager() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        shutdown_ = true;
        desired_ = false;
        cancel_.store(true, std::memory_order_relaxed);
        stop_.store(true, std::memory_order_relaxed);
        mapCancel_.store(true);
        catalogCancel_.store(true);
    }
    wake_.notify_one();
    worker_.join();
}
void SessionManager::Publish(SessionPhase phase, std::optional<Player> player,
                             SignInStatus error, bool unconfirmed) {
    view_ = {phase, std::move(player), error, unconfirmed, view_.revision + 1};
}
bool SessionManager::BeginSignIn() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (shutdown_ || (view_.phase != SessionPhase::SignedOut && view_.phase != SessionPhase::Failed))
        return false;
    cancel_.store(false, std::memory_order_relaxed);
    desired_ = true;
    logoutRequested_ = false;
    restoring_ = false;
    Publish(SessionPhase::SigningIn);
    wake_.notify_one();
    return true;
}
bool SessionManager::BeginRestore() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (shutdown_ || view_.phase != SessionPhase::SignedOut) return false;
    cancel_.store(false, std::memory_order_relaxed);
    desired_ = true;
    logoutRequested_ = false;
    restoring_ = true;
    Publish(SessionPhase::Restoring);
    wake_.notify_one();
    return true;
}
void SessionManager::SignOut() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (view_.phase == SessionPhase::SignedOut || view_.phase == SessionPhase::SigningOut) return;
    // A failed local credential deletion must be retried by the worker.
    logoutRequested_ = true;
    desired_ = false;
    cancel_.store(true, std::memory_order_relaxed);
    ClearContentLocked();
    // Clear the public identity now, even if a blocking transport call has
    // not yet returned. No new login until the old operation is drained.
    Publish(SessionPhase::SigningOut);
    wake_.notify_one();
}
SessionView SessionManager::Snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return view_;
}

namespace {
bool Busy(MapFetchPhase phase) {
    return phase==MapFetchPhase::Queued || phase==MapFetchPhase::Running;
}
}
void SessionManager::ClearContentLocked() {
    mapCancel_.store(true);
    catalogCancel_.store(true);
    mapFetch_={MapFetchPhase::Idle,{},{},online::FetchStatus::Success,mapFetch_.revision+1};
    catalog_={MapFetchPhase::Idle,{},{},online::FetchStatus::Success,{},catalog_.revision+1};
}
bool SessionManager::BeginMapFetch(std::string_view id) {
    std::lock_guard<std::mutex> lock(mutex_);
    return QueueMapLocked(id);
}
bool SessionManager::QueueMapLocked(std::string_view id) {
    if (!online::PackagePath(id) || shutdown_ || !desired_ || view_.phase!=SessionPhase::SignedIn || !view_.player ||
        Busy(mapFetch_.phase) || Busy(catalog_.phase)) return false;
    mapCancel_.store(false);
    mapFetch_={MapFetchPhase::Queued,std::string(id),view_.player->id,
        online::FetchStatus::Success,mapFetch_.revision+1};
    wake_.notify_one();
    return true;
}
void SessionManager::CancelMapFetch() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (mapFetch_.phase!=MapFetchPhase::Queued && mapFetch_.phase!=MapFetchPhase::Running) return;
    mapCancel_.store(true);
    if (mapFetch_.phase==MapFetchPhase::Queued) {
        mapFetch_.phase=MapFetchPhase::Cancelled;
        mapFetch_.status=online::FetchStatus::Cancelled;
        ++mapFetch_.revision;
    }
    wake_.notify_one();
}
MapFetchView SessionManager::MapFetchSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return mapFetch_;
}

bool SessionManager::BeginCatalog(bool nextPage) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (shutdown_ || !desired_ || view_.phase!=SessionPhase::SignedIn || !view_.player ||
        Busy(mapFetch_.phase) || Busy(catalog_.phase)) return false;
    if (nextPage && (!catalog_.page || catalog_.page->next.empty() ||
        catalog_.playerId!=view_.player->id)) return false;
    auto after=nextPage?catalog_.page->next:std::string{};
    catalogCancel_.store(false);
    catalog_={MapFetchPhase::Queued,view_.player->id,std::move(after),online::FetchStatus::Success,
        catalog_.page,catalog_.revision+1};
    wake_.notify_one();
    return true;
}
void SessionManager::CancelCatalog() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!Busy(catalog_.phase)) return;
    catalogCancel_.store(true);
    if (catalog_.phase==MapFetchPhase::Queued) {
        catalog_.phase=MapFetchPhase::Cancelled;
        catalog_.status=online::FetchStatus::Cancelled;
        ++catalog_.revision;
    }
    wake_.notify_one();
}
CatalogView SessionManager::CatalogSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return catalog_;
}
bool SessionManager::BeginCatalogMapFetch(std::string_view id,std::uint64_t revision) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (catalog_.revision!=revision || !catalog_.page || !view_.player ||
        catalog_.playerId!=view_.player->id || Busy(catalog_.phase)) return false;
    const auto& rows=catalog_.page->items;
    if (std::none_of(rows.begin(),rows.end(),[id](const auto& row){return row.revisionId==id;})) return false;
    return QueueMapLocked(id);
}

void SessionManager::Run() {
    std::optional<Session> session;
    std::unique_lock<std::mutex> lock(mutex_);
    auto forget = [&]() {
        try { return backend_->Forget(); }
        catch (...) { return false; }
    };
    auto revoke = [&](const Session& value) {
        try { return backend_->Revoke(value, stop_); }
        catch (...) { return false; }
    };
    while (!shutdown_) {
        if (!desired_) {
            if (view_.phase == SessionPhase::SigningOut) {
                lock.unlock();
                const bool forgotten = forget();
                const bool confirmed = !session || revoke(*session);
                Discard(session);
                if (forgotten) backend_->Close();
                lock.lock();
                if (forgotten) logoutRequested_ = false;
                if (!shutdown_) Publish(forgotten ? SessionPhase::SignedOut : SessionPhase::Failed, {},
                    forgotten ? SignInStatus::Success : SignInStatus::CredentialStorageFailed, !confirmed);
                continue;
            }
            wake_.wait(lock, [this] { return shutdown_ || desired_ || view_.phase == SessionPhase::SigningOut; });
            continue;
        }

        const bool refreshing = session.has_value();
        const bool restoring = !refreshing && restoring_;
        restoring_ = false;
        if (refreshing) {
            wake_.wait_until(lock, RefreshAt(*session), [this] {
                return shutdown_ || !desired_ || mapFetch_.phase==MapFetchPhase::Queued || catalog_.phase==MapFetchPhase::Queued;
            });
            if (shutdown_ || !desired_) continue;
            // Refresh first when due, even with queued content work.
            if (Clock::now()<RefreshAt(*session) && catalog_.phase==MapFetchPhase::Queued) {
                const auto after=catalog_.after, owner=catalog_.playerId;
                catalog_.phase=MapFetchPhase::Running;
                ++catalog_.revision;
                lock.unlock();
                online::CatalogResult result;
                std::shared_ptr<const online::CatalogPage> page;
                try {
                    result=backend_->FetchCatalog(*session,after,catalogCancel_);
                    if(result.status==online::FetchStatus::Success && result.page)
                        page=std::make_shared<const online::CatalogPage>(std::move(*result.page));
                    else if(result.status==online::FetchStatus::Success)
                        result.status=online::FetchStatus::InvalidDescriptor;
                } catch (...) { result.status=online::FetchStatus::TransportFailed; }
                lock.lock();
                if (shutdown_ || !desired_ || catalog_.phase!=MapFetchPhase::Running ||
                    catalog_.playerId!=owner || catalog_.after!=after) continue;
                if(catalogCancel_.load()) result.status=online::FetchStatus::Cancelled;
                catalog_.status=result.status;
                if(result.status==online::FetchStatus::Success) catalog_.page=std::move(page);
                catalog_.phase=result.status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
                    result.status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
                ++catalog_.revision;
                continue;
            }
            if (Clock::now()<RefreshAt(*session) && mapFetch_.phase==MapFetchPhase::Queued) {
                const auto id=mapFetch_.revisionId;
                const auto owner=mapFetch_.playerId;
                mapFetch_.phase=MapFetchPhase::Running;
                ++mapFetch_.revision;
                lock.unlock();
                auto status=online::FetchStatus::TransportFailed;
                try { status=backend_->FetchMap(*session,id,mapCancel_); } catch (...) {}
                lock.lock();
                if (shutdown_ || !desired_ || mapFetch_.phase!=MapFetchPhase::Running ||
                    mapFetch_.playerId!=owner || mapFetch_.revisionId!=id) continue;
                if (mapCancel_.load()) status=online::FetchStatus::Cancelled;
                mapFetch_.status=status;
                mapFetch_.phase=status==online::FetchStatus::Success?MapFetchPhase::Succeeded:
                    status==online::FetchStatus::Cancelled?MapFetchPhase::Cancelled:MapFetchPhase::Failed;
                ++mapFetch_.revision;
                continue;
            }
            Publish(SessionPhase::Refreshing, session->player);
        }
        lock.unlock();
        SignInResult result;
        try {
            result = refreshing ? backend_->Refresh(*session, cancel_) :
                restoring ? backend_->Restore(cancel_) : backend_->SignIn(cancel_);
        } catch (...) {
            result.status = SignInStatus::TransportFailed;
        }
        lock.lock();
        if (shutdown_) {
            Discard(result.session);
            break;
        }
        if (!desired_) {
            // Sign-out won the race. Keep any newly rotated credential
            // exclusively for revocation; never publish its identity.
            if (result.session) {
                Discard(session);
                session = std::move(result.session);
            }
            continue;
        }
        if (restoring && result.status == SignInStatus::NoSavedSession && !result.session) {
            desired_ = false;
            lock.unlock();
            backend_->Close();
            lock.lock();
            if (!shutdown_ && view_.phase != SessionPhase::SigningOut)
                Publish(SessionPhase::SignedOut);
            continue;
        }
        const bool wrongOwner = refreshing && result.session &&
            session->player.id != result.session->player.id;
        const bool reusedRefresh = refreshing && result.session &&
            session->tokens.refresh == result.session->tokens.refresh;
        if (result.status == SignInStatus::Success && result.session && !wrongOwner &&
            !reusedRefresh && Usable(*result.session)) {
            // Persist only an accepted identity. Never hold the UI mutex
            // across credential-store operations. Sign-out can still win.
            lock.unlock();
            bool remembered = false;
            try { remembered = backend_->Remember(*result.session); } catch (...) {}
            lock.lock();
            Discard(session);
            session = std::move(result.session);
            if (shutdown_) break;
            if (!desired_) continue;
            if (remembered) {
                Publish(SessionPhase::SignedIn, session->player);
                continue;
            }
            result.session.reset();
            result.status = SignInStatus::CredentialStorageFailed;
        }
        const auto error = wrongOwner ? SignInStatus::PlayerRejected :
            result.status == SignInStatus::Success ? SignInStatus::ExchangeFailed : result.status;
        // A refresh request can have consumed the old token even if its
        // response was lost. Do not retry it, and do not retain old access.
        if (result.session) {
            Discard(session);
            session = std::move(result.session);
        }
        desired_ = false;
        ClearContentLocked();
        Publish(SessionPhase::SigningOut, {}, error);
        lock.unlock();
        const bool forgotten = forget();
        const bool confirmed = !session || revoke(*session);
        Discard(session);
        if (forgotten) backend_->Close();
        lock.lock();
        if (!shutdown_) Publish(SessionPhase::Failed, {},
            forgotten ? error : SignInStatus::CredentialStorageFailed, !confirmed);
    }
    const bool pendingLogout = logoutRequested_;
    lock.unlock();
    // Explicit logout followed immediately by application exit still
    // deletes the saved token. Do not block shutdown on remote revocation.
    if (pendingLogout) (void)forget();
    Discard(session);
    backend_->Close();
}
} // namespace locus::app::account
