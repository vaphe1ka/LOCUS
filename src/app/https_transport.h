#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace locus::app::net {
// A trusted configuration origin, not a URL obtained from arbitrary content.
// ASCII DNS/IPv4 only; no userinfo, path, query, fragment or implicit HTTP.
struct HttpsOrigin {
    std::string host;
    std::uint16_t port = 443;
};
std::optional<HttpsOrigin> ParseHttpsOrigin(std::string_view url);
bool ValidRequestPath(std::string_view path);
bool ValidBearer(std::string_view token);
std::string FormEncode(std::string_view value);

enum class HttpError { None, InvalidInput, Cancelled, TimedOut, Transport, Redirect, ResponseTooLarge, UnsupportedEncoding, InvalidResponse, IntegrityMismatch, LocalIo };
struct HttpResult {
    HttpError error = HttpError::Transport;
    unsigned int status = 0;
    std::string body;
    std::string contentType;
};

// Independent expected identity from authenticated revision metadata.
// The file is a private staging path, not an installed song.
// Bound the binary PUT buffer independently of the much larger map archive.
inline constexpr std::uint64_t MaxUploadBytes = 18000036ULL;
inline constexpr std::uint64_t MaxDownloadBytes = 320ULL * 1024 * 1024;
struct DownloadIdentity {
    std::uint64_t bytes = 0;
    std::string sha256;
};
bool ValidDownloadIdentity(const DownloadIdentity& identity);
using TransferProgress=std::function<void(std::uint64_t received,std::uint64_t total)>;

#ifdef _WIN32
// Cryptographic UUID v4 for idempotent request identities; no fallback RNG.
std::optional<std::string> GenerateRequestId();

// Single-owner synchronous transport, for a background account/network worker.
// Reuses the WinHTTP session/connection. No concurrent use, no UI-thread I/O.
class HttpsTransport {
public:
    static std::unique_ptr<HttpsTransport> Open(std::string_view trustedOrigin);
    ~HttpsTransport();
    HttpsTransport(const HttpsTransport&) = delete;
    HttpsTransport& operator=(const HttpsTransport&) = delete;

    HttpResult Get(std::string_view path, std::string_view bearer,
                   std::size_t maxResponse, const std::atomic_bool& cancel);
    HttpResult PostForm(std::string_view path, std::string_view encodedForm,
                        std::size_t maxResponse, const std::atomic_bool& cancel);
    // Compact JSON, authenticated, bounded to the server issue contract.
    HttpResult PutJson(std::string_view path, std::string_view bearer,
                       std::string_view body, std::size_t maxResponse,
                       const std::atomic_bool& cancel);
    // Caller owns an immutable, bounded buffer throughout the request.
    // Exact SHA-256 and size checked before any network traffic. The body
    // is sent in bounded chunks; no automatic retry after ambiguous failure.
    HttpResult PutBinary(std::string_view path,std::string_view bearer,
                         const DownloadIdentity& expected,std::string_view body,
                         std::size_t maxResponse,const std::atomic_bool& cancel);
    // Stream a regular local archive up to MaxDownloadBytes, using the
    // same read handle for SHA-256 and transmission; deny writers/deletion.
    HttpResult PutFile(std::string_view path,std::string_view bearer,
                       const DownloadIdentity& expected,const std::filesystem::path& source,
                       std::size_t maxResponse,const std::atomic_bool& cancel);
    // On success (None, 200), a new verified file exists at destination.
    // Never replaces an existing file. The caller exclusively owns the
    // staging directory and handles crash-leftovers before installation.
    HttpResult Download(std::string_view path, std::string_view bearer,
                        const DownloadIdentity& expected,
                        const std::filesystem::path& destination,
                        const std::atomic_bool& cancel,const TransferProgress& progress={});
private:
    struct Impl;
    struct DownloadTarget;
    struct UploadSource;
    explicit HttpsTransport(std::unique_ptr<Impl> impl);
    enum class Method { Get, PostForm, PutJson, PutBinary };
    HttpResult Request(Method method, std::string_view path, std::string_view bearer,
                       std::string_view body, std::size_t maxResponse,
                       const std::atomic_bool& cancel, const DownloadTarget* download = nullptr,
                       const DownloadIdentity* upload = nullptr, UploadSource* uploadFile = nullptr);
    std::unique_ptr<Impl> impl_;
};
#endif
} // namespace locus::app::net
