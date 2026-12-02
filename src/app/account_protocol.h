#pragma once
#include "app/https_transport.h"
#include "app/native_oauth.h"
#include <optional>
#include <string>
#include <string_view>

namespace locus::app::account {
// Trusted application/operator configuration. Not supplied by a map or URL.
struct Config {
    std::string issuer;
    std::string apiOrigin;
    std::string clientId;
};
struct Provider {
    std::string origin;
    std::string discoveryPath;
    std::string authorizationPath;
    std::string tokenPath;
    std::string revocationPath;
};
struct Tokens {
    std::string access;
    std::string refresh;
    unsigned int expiresIn = 0;
};
struct Player {
    std::string id;
    std::string displayName;
    bool readOnly=false;
};

constexpr std::size_t DiscoveryLimit = 64 * 1024;
constexpr std::size_t TokenLimit = 64 * 1024;
constexpr std::size_t PlayerLimit = 16 * 1024;

enum class ConfigState { Offline, Ready, Invalid };
struct ConfigSelection {
    ConfigState state=ConfigState::Offline;
    std::optional<Config> config;
};
// Build-selected release origins have precedence and never fall back to
// environment on invalid configuration. Developer overrides exist only in
// builds without a selected release pair.
ConfigSelection SelectConfig(std::string_view releaseIssuer,std::string_view releaseApi,
    const char* devIssuer,const char* devApi);
std::optional<Provider> DiscoveryTarget(const Config& config);
// Keycloak's realm account console, derived only from trusted configuration.
std::optional<std::string> AccountManagementUrl(const Config& config);
std::optional<Provider> ParseDiscovery(const Config& config, const net::HttpResult& response);
std::optional<std::string> AuthorizationUrl(const Config& config, const Provider& provider,
    std::string_view redirectUri, const oauth::AuthorizationSecrets& secrets);
std::optional<std::string> CodeForm(const Config& config, std::string_view redirectUri,
    std::string_view code, std::string_view verifier);
std::optional<std::string> RefreshForm(const Config& config, std::string_view refresh);
std::optional<std::string> RevocationForm(const Config& config, std::string_view refresh);
std::optional<Tokens> ParseTokens(const net::HttpResult& response);
std::optional<Player> ParsePlayer(const net::HttpResult& response);
// Engaged (including empty reason) only for a valid suspended-account reply.
std::optional<std::string> ParseSuspension(const net::HttpResult& response);

// Private receipt contract; neither tokens nor exported personal data are
// part of this bounded snapshot.
enum class PrivacyAction { None, Refresh, Export, Deletion };
enum class PrivacyState { Pending, Fulfilled, Declined };
struct PrivacyReceipt {
    std::string id;
    int version=0;
    PrivacyState state=PrivacyState::Pending;
};
struct PrivacyPage {
    std::optional<PrivacyReceipt> exportRequest,deletionRequest;
};
std::optional<PrivacyPage> ParsePrivacy(const net::HttpResult& response);
std::optional<std::string> PrivacyPath(PrivacyAction action);
std::optional<std::string> PrivacyBody(PrivacyAction action,int expectedVersion);

enum class SignInStatus { Success, InvalidConfiguration, DiscoveryFailed, BrowserFailed,
    Denied, Cancelled, TimedOut, ExchangeFailed, PlayerRejected, TransportFailed,
    NoSavedSession, CredentialStorageFailed, SessionBusy, Suspended, InviteConflict, Maintenance };
struct Session {
    Player player;
    Tokens tokens;
    // Conservative monotonic deadline, measured from the token request start.
    std::chrono::steady_clock::time_point expiresAt;
};
struct SignInResult {
    SignInStatus status = SignInStatus::TransportFailed;
    // On failure, a returned credential is for revocation only. Never use
    // it to authenticate or publish a player unless status is Success.
    std::optional<Session> session;
    std::string suspensionReason;
};
#ifdef _WIN32
// Blocking operation for the single account worker only. No UI thread calls,
// no automatic retry of an authorization code, no credential persistence.
SignInResult SignInWithBrowser(const Config& config, const std::atomic_bool& cancel);
bool OpenAccountManagementWithBrowser(const Config& config);
#endif
} // namespace locus::app::account
