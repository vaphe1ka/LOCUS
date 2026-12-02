#include "app/account_protocol.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <utility>

namespace locus::app::account {
namespace {
using namespace std::chrono_literals;
SignInResult Failure(SignInStatus status) { return {status, {}}; }
SignInStatus NetworkStatus(const net::HttpResult& result, SignInStatus fallback) {
    if (result.error == net::HttpError::Cancelled) return SignInStatus::Cancelled;
    if (result.error == net::HttpError::TimedOut) return SignInStatus::TimedOut;
    return fallback;
}
bool LaunchBrowser(const std::string& url) {
    const std::wstring wide(url.begin(), url.end());
    auto result = ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(result) > 32;
}
}
bool OpenAccountManagementWithBrowser(const Config& config) {
    const auto url=AccountManagementUrl(config);
    // Browser handles provider authentication. Never put API tokens,
    // credentials, account names or callback state in this URL.
    return url&&LaunchBrowser(*url);
}
SignInResult SignInWithBrowser(const Config& config, const std::atomic_bool& cancel) {
    if (cancel.load(std::memory_order_relaxed)) return Failure(SignInStatus::Cancelled);
    const auto target = DiscoveryTarget(config);
    if (!target) return Failure(SignInStatus::InvalidConfiguration);
    auto issuer = net::HttpsTransport::Open(target->origin);
    auto api = net::HttpsTransport::Open(config.apiOrigin);
    if (!issuer || !api) return Failure(SignInStatus::TransportFailed);
    const auto discovery = issuer->Get(target->discoveryPath, {}, DiscoveryLimit, cancel);
    const auto provider = ParseDiscovery(config, discovery);
    if (!provider) return Failure(NetworkStatus(discovery, SignInStatus::DiscoveryFailed));
    auto secrets = oauth::GenerateAuthorizationSecrets();
    auto listener = oauth::LoopbackListener::Open();
    if (!secrets || !listener) return Failure(SignInStatus::TransportFailed);
    const auto redirect = listener->RedirectUri();
    const auto url = AuthorizationUrl(config, *provider, redirect, *secrets);
    if (!url) return Failure(SignInStatus::InvalidConfiguration);
    if (cancel.load(std::memory_order_relaxed)) return Failure(SignInStatus::Cancelled);
    if (!LaunchBrowser(*url)) return Failure(SignInStatus::BrowserFailed);
    auto callback = listener->Wait(secrets->state, config.issuer, cancel, 5min);
    listener.reset();
    switch (callback.status) {
    case oauth::WaitStatus::Denied: return Failure(SignInStatus::Denied);
    case oauth::WaitStatus::Cancelled: return Failure(SignInStatus::Cancelled);
    case oauth::WaitStatus::TimedOut: return Failure(SignInStatus::TimedOut);
    case oauth::WaitStatus::Failed: return Failure(SignInStatus::TransportFailed);
    case oauth::WaitStatus::Code: break;
    }
    auto form = CodeForm(config, redirect, callback.code, secrets->verifier);
    SecureZeroMemory(callback.code.data(), callback.code.size());
    SecureZeroMemory(secrets->verifier.data(), secrets->verifier.size());
    if (!form) return Failure(SignInStatus::ExchangeFailed);
    const auto issuedBefore = std::chrono::steady_clock::now();
    auto exchange = issuer->PostForm(provider->tokenPath, *form, TokenLimit, cancel);
    SecureZeroMemory(form->data(), form->size());
    auto tokens = ParseTokens(exchange);
    SecureZeroMemory(exchange.body.data(), exchange.body.size());
    if (!tokens) return Failure(NetworkStatus(exchange, SignInStatus::ExchangeFailed));
    // Once a token was issued, pass ownership to the session worker even
    // when the following profile request fails. It can then revoke the
    // credential without ever publishing the failed identity.
    const auto expiresAt = issuedBefore + std::chrono::seconds(tokens->expiresIn);
    Session pending{{}, std::move(*tokens), expiresAt};
    const auto profile = api->Get("/api/v1/me", pending.tokens.access, PlayerLimit, cancel);
    auto player = ParsePlayer(profile);
    // Explicit interactive sign-in is also closed-beta onboarding. The
    // provider subject must own a live operator invite; no email matching.
    // Restore/refresh never attempt registration.
    if(!player&&profile.error==net::HttpError::None&&profile.status==403&&!cancel.load()){
        const auto status=api->Get("/api/v1/account/status",pending.tokens.access,PlayerLimit,cancel);
        if(auto reason=ParseSuspension(status);reason&&!cancel.load())
            return {SignInStatus::Suspended,std::move(pending),std::move(*reason)};
        if(status.error==net::HttpError::None&&status.status==403&&!cancel.load()){
            const auto joined=api->PutJson("/api/v1/account/register",pending.tokens.access,
                R"({"acceptInvite":true})",PlayerLimit,cancel);
            player=ParsePlayer(joined);
            if(!player&&!cancel.load()){
                if(joined.error==net::HttpError::None&&joined.status==503)
                    return {SignInStatus::Maintenance,std::move(pending)};
                if(joined.error==net::HttpError::None&&joined.status==409)
                    return {SignInStatus::InviteConflict,std::move(pending)};
                if(joined.error!=net::HttpError::None||joined.status==429||joined.status>=500)
                    return {NetworkStatus(joined,SignInStatus::TransportFailed),std::move(pending)};
            }
        }
    }
    if (!player || cancel.load(std::memory_order_relaxed)) {
        if(profile.error==net::HttpError::None&&profile.status==403&&!cancel.load(std::memory_order_relaxed)){
            auto reason=ParseSuspension(api->Get("/api/v1/account/status",pending.tokens.access,PlayerLimit,cancel));
            if(reason&&!cancel.load(std::memory_order_relaxed))
                return {SignInStatus::Suspended,std::move(pending),std::move(*reason)};
        }
        return {cancel.load(std::memory_order_relaxed) ? SignInStatus::Cancelled :
            NetworkStatus(profile, profile.status == 401 || profile.status == 403 ?
                SignInStatus::PlayerRejected : SignInStatus::TransportFailed),
            std::move(pending)};
    }
    if (expiresAt <= std::chrono::steady_clock::now())
        return {SignInStatus::TimedOut, std::move(pending)};
    pending.player = std::move(*player);
    return {SignInStatus::Success, std::move(pending)};
}
} // namespace locus::app::account
