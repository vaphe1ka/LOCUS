#include "app/https_transport.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <utility>

namespace locus::app::net {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr std::size_t MaxBody = 4 * 1024 * 1024;
struct Handle {
    HINTERNET value = nullptr;
    ~Handle() { if (value) WinHttpCloseHandle(value); }
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};
std::wstring WideAscii(std::string_view value) {
    return std::wstring(value.begin(), value.end());
}
bool Option(HINTERNET handle, DWORD option, DWORD value) {
    return WinHttpSetOption(handle, option, &value, sizeof(value)) != FALSE;
}
HttpResult Failure(HttpError error) { return {error, 0, {}, {}}; }
HttpResult LastFailure() {
    return Failure(GetLastError() == ERROR_WINHTTP_TIMEOUT ? HttpError::TimedOut : HttpError::Transport);
}
// An exclusive new staging file. Delete by handle on every normal failure
// (including cancellation), never unlink a path which we did not create.
struct DownloadFile {
    HANDLE value = INVALID_HANDLE_VALUE;
    bool keep = false;
    ~DownloadFile() {
        if (value == INVALID_HANDLE_VALUE) return;
        if (!keep) {
            FILE_DISPOSITION_INFO disposition{};
            disposition.DeleteFile = TRUE;
            SetFileInformationByHandle(value, FileDispositionInfo, &disposition, sizeof(disposition));
        }
        CloseHandle(value);
    }
    bool Open(const std::filesystem::path& path) {
        value = CreateFileW(path.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (value == INVALID_HANDLE_VALUE || GetFileType(value) != FILE_TYPE_DISK) return false;
        // Mark the file for deletion while it is incomplete. A process
        // crash also closes the handle. Clear only after verified flush.
        FILE_DISPOSITION_INFO disposition{};
        disposition.DeleteFile = TRUE;
        return SetFileInformationByHandle(value, FileDispositionInfo, &disposition, sizeof(disposition)) != FALSE;
    }
    bool Write(const char* data, DWORD count) {
        DWORD written = 0;
        return WriteFile(value, data, count, &written, nullptr) && written == count;
    }
    bool Commit() {
        if (!FlushFileBuffers(value)) return false;
        FILE_DISPOSITION_INFO disposition{};
        disposition.DeleteFile = FALSE;
        if (!SetFileInformationByHandle(value, FileDispositionInfo, &disposition, sizeof(disposition))) return false;
        keep = true;
        return true;
    }
};

// Windows CNG: incremental SHA-256 without whole-object allocation.
struct DownloadHash {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    ~DownloadHash() {
        if (hash) BCryptDestroyHash(hash);
        if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    bool Open() {
        return BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 &&
            BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    }
    bool Add(const char* data, DWORD count) {
        return BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(data)), count, 0) >= 0;
    }
    bool Finish(std::string_view expected) {
        std::array<unsigned char, 32> bytes{};
        if (BCryptFinishHash(hash, bytes.data(), static_cast<ULONG>(bytes.size()), 0) < 0) return false;
        constexpr char hex[] = "0123456789abcdef";
        for (std::size_t i = 0; i < bytes.size(); ++i)
            if (expected[2*i] != hex[bytes[i] >> 4] || expected[2*i+1] != hex[bytes[i] & 15]) return false;
        return true;
    }
};

// Query an optional, bounded ASCII response header. Reject malformed values.
bool Header(HINTERNET request, DWORD query, std::string& value,
            LPCWSTR name = WINHTTP_HEADER_NAME_BY_INDEX, bool unique = false) {
    std::array<wchar_t, 512> buffer{};
    DWORD bytes = static_cast<DWORD>(sizeof(buffer)), index = 0;
    if (!WinHttpQueryHeaders(request, query, name,
                             buffer.data(), &bytes, unique ? &index : WINHTTP_NO_HEADER_INDEX)) {
        return GetLastError() == ERROR_WINHTTP_HEADER_NOT_FOUND;
    }
    if (bytes % sizeof(wchar_t) != 0 || bytes >= sizeof(buffer)) return false;
    for (std::size_t i = 0; i < bytes / sizeof(wchar_t); ++i) {
        const auto c = buffer[i];
        if (c < 0x20 || c > 0x7e) return false;
        value.push_back(static_cast<char>(c));
    }
    if (unique) {
        // A second field is ambiguous, even if it has the same value.
        bytes = static_cast<DWORD>(sizeof(buffer));
        if (WinHttpQueryHeaders(request, query, name, buffer.data(), &bytes, &index) ||
            GetLastError() != ERROR_WINHTTP_HEADER_NOT_FOUND) return false;
    }
    return true;
}
}

std::optional<std::string> GenerateRequestId() {
    std::array<unsigned char,16> bytes{};
    if (BCryptGenRandom(nullptr,bytes.data(),static_cast<ULONG>(bytes.size()),
        BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0) return {};
    bytes[6]=static_cast<unsigned char>((bytes[6]&0x0f)|0x40);
    bytes[8]=static_cast<unsigned char>((bytes[8]&0x3f)|0x80);
    constexpr char hex[]="0123456789abcdef";
    std::string id;
    id.reserve(36);
    for(std::size_t i=0;i<bytes.size();++i) {
        if(i==4||i==6||i==8||i==10) id+='-';
        id+=hex[bytes[i]>>4];id+=hex[bytes[i]&15];
    }
    return id;
}
struct HttpsTransport::DownloadTarget {
    const DownloadIdentity& expected;
    const std::filesystem::path& destination;
    const TransferProgress& progress;
};
struct HttpsTransport::UploadSource {
    HANDLE value = INVALID_HANDLE_VALUE;
    ~UploadSource() { if(value!=INVALID_HANDLE_VALUE) CloseHandle(value); }
    bool Open(const std::filesystem::path& path,std::uint64_t expected) {
        value=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
            FILE_FLAG_SEQUENTIAL_SCAN|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        BY_HANDLE_FILE_INFORMATION info{};
        LARGE_INTEGER length{};
        return value!=INVALID_HANDLE_VALUE&&GetFileType(value)==FILE_TYPE_DISK&&
            GetFileInformationByHandle(value,&info)&&
            !(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))&&
            GetFileSizeEx(value,&length)&&length.QuadPart>0&&
            static_cast<std::uint64_t>(length.QuadPart)==expected;
    }
    bool Read(char* data,DWORD count) {
        DWORD got=0;
        return ReadFile(value,data,count,&got,nullptr)&&got==count;
    }
    bool Rewind() {
        LARGE_INTEGER zero{};
        return SetFilePointerEx(value,zero,nullptr,FILE_BEGIN)!=FALSE;
    }
};
struct HttpsTransport::Impl {
    Handle session;
    Handle connection;
};
HttpsTransport::HttpsTransport(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
HttpsTransport::~HttpsTransport() = default;

std::unique_ptr<HttpsTransport> HttpsTransport::Open(std::string_view trustedOrigin) {
    const auto origin = ParseHttpsOrigin(trustedOrigin);
    if (!origin) return {};
    auto impl = std::make_unique<Impl>();
    // Direct connections in the private slice: no WPAD or ambient proxy credentials.
    impl->session.value = WinHttpOpen(L"LOCUS/1", WINHTTP_ACCESS_TYPE_NO_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!impl->session.value) return {};
    auto session = impl->session.value;
    constexpr DWORD tls12 = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
    if (!Option(session, WINHTTP_OPTION_SECURE_PROTOCOLS, tls12 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3)) {
        if (GetLastError() != ERROR_INVALID_PARAMETER ||
            !Option(session, WINHTTP_OPTION_SECURE_PROTOCOLS, tls12)) return {};
    }
#else
    if (!Option(session, WINHTTP_OPTION_SECURE_PROTOCOLS, tls12)) return {};
#endif
    // Finite per-phase timeouts. No certificate-ignore flags are ever set.
    if (!WinHttpSetTimeouts(session, 5000, 5000, 5000, 5000)) return {};
    const auto host = WideAscii(origin->host);
    impl->connection.value = WinHttpConnect(session, host.c_str(), origin->port, 0);
    if (!impl->connection.value) return {};
    return std::unique_ptr<HttpsTransport>(new HttpsTransport(std::move(impl)));
}

HttpResult HttpsTransport::Get(std::string_view path, std::string_view bearer,
                               std::size_t maxResponse, const std::atomic_bool& cancel) {
    return Request(Method::Get, path, bearer, {}, maxResponse, cancel);
}
HttpResult HttpsTransport::PostForm(std::string_view path, std::string_view encodedForm,
                                    std::size_t maxResponse, const std::atomic_bool& cancel) {
    return Request(Method::PostForm, path, {}, encodedForm, maxResponse, cancel);
}
HttpResult HttpsTransport::PutJson(std::string_view path,std::string_view bearer,
                                  std::string_view body,std::size_t maxResponse,const std::atomic_bool& cancel) {
    if(!ValidBearer(bearer)||body.empty()||body.size()>1024) return Failure(HttpError::InvalidInput);
    return Request(Method::PutJson,path,bearer,body,maxResponse,cancel);
}
HttpResult HttpsTransport::PutBinary(std::string_view path,std::string_view bearer,
    const DownloadIdentity& expected,std::string_view body,std::size_t maxResponse,const std::atomic_bool& cancel) {
    if(!ValidRequestPath(path)||!ValidBearer(bearer)||!ValidDownloadIdentity(expected)||
        expected.bytes>MaxUploadBytes||expected.bytes!=body.size()||!maxResponse||maxResponse>MaxBody)
        return Failure(HttpError::InvalidInput);
    if(cancel.load())return Failure(HttpError::Cancelled);
    DownloadHash hash;
    if(!hash.Open())return Failure(HttpError::IntegrityMismatch);
    for(std::size_t at=0;at<body.size();){
        if(cancel.load())return Failure(HttpError::Cancelled);
        const auto count=static_cast<DWORD>(std::min<std::size_t>(65536,body.size()-at));
        if(!hash.Add(body.data()+at,count))return Failure(HttpError::IntegrityMismatch);
        at+=count;
    }
    if(!hash.Finish(expected.sha256))return Failure(HttpError::IntegrityMismatch);
    return Request(Method::PutBinary,path,bearer,body,maxResponse,cancel,nullptr,&expected);
}
HttpResult HttpsTransport::PutFile(std::string_view path,std::string_view bearer,
    const DownloadIdentity& expected,const std::filesystem::path& source,
    std::size_t maxResponse,const std::atomic_bool& cancel) {
    if(!ValidRequestPath(path)||!ValidBearer(bearer)||!ValidDownloadIdentity(expected)||
        !source.is_absolute()||!source.has_filename()||!maxResponse||maxResponse>MaxBody)
        return Failure(HttpError::InvalidInput);
    if(cancel.load())return Failure(HttpError::Cancelled);
    UploadSource file;
    if(!file.Open(source,expected.bytes))return Failure(HttpError::LocalIo);
    DownloadHash hash;
    if(!hash.Open())return Failure(HttpError::IntegrityMismatch);
    std::array<char,65536> buffer{};
    for(std::uint64_t at=0;at<expected.bytes;) {
        if(cancel.load())return Failure(HttpError::Cancelled);
        const auto count=static_cast<DWORD>(std::min<std::uint64_t>(buffer.size(),expected.bytes-at));
        if(!file.Read(buffer.data(),count))return Failure(HttpError::LocalIo);
        if(!hash.Add(buffer.data(),count))return Failure(HttpError::IntegrityMismatch);
        at+=count;
    }
    if(!hash.Finish(expected.sha256))return Failure(HttpError::IntegrityMismatch);
    if(!file.Rewind())return Failure(HttpError::LocalIo);
    return Request(Method::PutBinary,path,bearer,{},maxResponse,cancel,nullptr,&expected,&file);
}
HttpResult HttpsTransport::Download(std::string_view path, std::string_view bearer,
                                    const DownloadIdentity& expected,
                                    const std::filesystem::path& destination,
                                    const std::atomic_bool& cancel,const TransferProgress& progress) {
    if (!ValidDownloadIdentity(expected) || !ValidBearer(bearer) ||
        destination.empty() || !destination.is_absolute() || !destination.has_filename())
        return Failure(HttpError::InvalidInput);
    const DownloadTarget target{expected, destination,progress};
    return Request(Method::Get, path, bearer, {}, 0, cancel, &target);
}

HttpResult HttpsTransport::Request(Method method, std::string_view path, std::string_view bearer,
                                   std::string_view body, std::size_t maxResponse,
                                   const std::atomic_bool& cancel, const DownloadTarget* download,const DownloadIdentity* upload,UploadSource* uploadFile) {
    if (!ValidRequestPath(path) || (!bearer.empty() && !ValidBearer(bearer)) ||
        (!download && (maxResponse == 0 || maxResponse > MaxBody)) || body.size() > (upload?MaxUploadBytes:65536) ||
        (method != Method::Get && body.empty() && !uploadFile)) return Failure(HttpError::InvalidInput);
    if(!upload) for (unsigned char c : body)
        if (c < (method==Method::PutJson?0x20:0x21) || c > 0x7e) return Failure(HttpError::InvalidInput);
    const auto deadline = Clock::now() + ((download||upload) ? 180s : 20s);
    auto stopped = [&]() -> HttpError {
        if (cancel.load(std::memory_order_relaxed)) return HttpError::Cancelled;
        if (Clock::now() >= deadline) return HttpError::TimedOut;
        return HttpError::None;
    };
    if (auto error = stopped(); error != HttpError::None) return Failure(error);
    Handle request;
    const auto target = WideAscii(path);
    const auto verb=(method==Method::PutJson||method==Method::PutBinary)?L"PUT":method==Method::PostForm?L"POST":L"GET";
    request.value = WinHttpOpenRequest(impl_->connection.value, verb,
        target.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!request.value) return LastFailure();
    const auto r = request.value;
    if (!Option(r, WINHTTP_OPTION_DISABLE_FEATURE,
                WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION) ||
        !Option(r, WINHTTP_OPTION_AUTOLOGON_POLICY, WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH) ||
        !Option(r, WINHTTP_OPTION_ENABLE_FEATURE, WINHTTP_ENABLE_SSL_REVOCATION) ||
        !Option(r, WINHTTP_OPTION_MAX_RESPONSE_HEADER_SIZE, 32768) ||
        !Option(r, WINHTTP_OPTION_RECEIVE_RESPONSE_TIMEOUT, 10000))
        return LastFailure();

    std::wstring headers = download ? L"Accept: application/octet-stream\r\n" : L"Accept: application/json\r\n";
    headers += L"Accept-Encoding: identity\r\nCache-Control: no-store\r\n";
    if (method==Method::PostForm) headers += L"Content-Type: application/x-www-form-urlencoded\r\n";
    if (method==Method::PutJson) headers += L"Content-Type: application/json\r\n";
    if(upload) headers += L"Content-Type: application/octet-stream\r\nX-Content-SHA256: "+WideAscii(upload->sha256)+L"\r\n";
    if (!bearer.empty()) headers += L"Authorization: Bearer " + WideAscii(bearer) + L"\r\n";
    const auto size = static_cast<DWORD>(uploadFile?upload->bytes:body.size());
    const BOOL sent = WinHttpSendRequest(r, headers.c_str(), static_cast<DWORD>(headers.size()),
        (body.empty()||upload) ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()), upload?0:size, size, 0);
    const DWORD sendError = sent ? ERROR_SUCCESS : GetLastError();
    SecureZeroMemory(headers.data(), headers.size() * sizeof(wchar_t));
    if (!sent) { SetLastError(sendError); return LastFailure(); }
    if (auto error = stopped(); error != HttpError::None) return Failure(error);
    if(upload) {
        std::array<char,65536> buffer{};
        for(std::uint64_t at=0;at<size;) {
            if(auto error=stopped();error!=HttpError::None)return Failure(error);
            const auto count=static_cast<DWORD>(std::min<std::uint64_t>(buffer.size(),size-at));
            const char* data=nullptr;
            if(uploadFile) {
                if(!uploadFile->Read(buffer.data(),count))return Failure(HttpError::LocalIo);
                data=buffer.data();
            } else data=body.data()+static_cast<std::size_t>(at);
            DWORD written=0;
            if(!WinHttpWriteData(r,data,count,&written))return LastFailure();
            if(written!=count)return Failure(HttpError::Transport);
            at+=written;
        }
    }
    if (auto error = stopped(); error != HttpError::None) return Failure(error);
    if (!WinHttpReceiveResponse(r, nullptr)) return LastFailure();
    if (auto error = stopped(); error != HttpError::None) return Failure(error);
    DWORD status = 0, bytes = sizeof(status);
    if (!WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &status, &bytes, WINHTTP_NO_HEADER_INDEX)) return LastFailure();
    if (status >= 300 && status < 400) return {HttpError::Redirect, status, {}, {}};

    HttpResult result{HttpError::None, status, {}, {}};
    std::string encoding;
    if (!Header(r, WINHTTP_QUERY_CONTENT_ENCODING, encoding, WINHTTP_HEADER_NAME_BY_INDEX, download||upload) ||
        (!encoding.empty() && encoding != "identity")) return Failure(HttpError::UnsupportedEncoding);
    if (!Header(r, WINHTTP_QUERY_CONTENT_TYPE, result.contentType, WINHTTP_HEADER_NAME_BY_INDEX, download||upload))
        return Failure(HttpError::Transport);
    if (download) {
        // Error responses have no file and no buffered body.
        if (status != 200) return result;
        std::string length, digest, transfer;
        if (result.contentType != "application/octet-stream" ||
            !Header(r, WINHTTP_QUERY_CONTENT_LENGTH, length, WINHTTP_HEADER_NAME_BY_INDEX, true) ||
            !Header(r, WINHTTP_QUERY_CUSTOM, digest, L"X-Content-SHA256", true) ||
            !Header(r, WINHTTP_QUERY_TRANSFER_ENCODING, transfer, WINHTTP_HEADER_NAME_BY_INDEX, true) ||
            !transfer.empty() || length != std::to_string(download->expected.bytes) ||
            digest != download->expected.sha256)
            return Failure(HttpError::InvalidResponse);

        DownloadHash hash;
        if (!hash.Open()) return Failure(HttpError::IntegrityMismatch);
        DownloadFile file;
        if (!file.Open(download->destination)) return Failure(HttpError::LocalIo);
        std::array<char, 65536> buffer{};
        std::uint64_t total = 0;
        auto reported=std::chrono::steady_clock::now();
        if(download->progress)download->progress(0,download->expected.bytes);
        while (true) {
            if (auto error = stopped(); error != HttpError::None) return Failure(error);
            DWORD received = 0;
            const auto want = static_cast<DWORD>(std::min<std::uint64_t>(
                buffer.size(), download->expected.bytes - total + 1));
            if (!WinHttpReadData(r, buffer.data(), want, &received)) return LastFailure();
            if (auto error = stopped(); error != HttpError::None) return Failure(error);
            if (!received) break;
            if (received > download->expected.bytes - total) return Failure(HttpError::ResponseTooLarge);
            if (!hash.Add(buffer.data(), received)) return Failure(HttpError::IntegrityMismatch);
            if (!file.Write(buffer.data(), received)) return Failure(HttpError::LocalIo);
            total += received;
            const auto now=std::chrono::steady_clock::now();
            if(download->progress&&(total==download->expected.bytes||now-reported>=std::chrono::milliseconds(100))){
                download->progress(total,download->expected.bytes);
                reported=now;
            }
        }
        if (total != download->expected.bytes || !hash.Finish(download->expected.sha256))
            return Failure(HttpError::IntegrityMismatch);
        if (auto error = stopped(); error != HttpError::None) return Failure(error);
        if (!file.Commit()) return Failure(HttpError::LocalIo);
        return result;
    }
    std::array<char, 8192> buffer{};
    while (true) {
        if (auto error = stopped(); error != HttpError::None) return Failure(error);
        DWORD received = 0;
        // Read at most one byte beyond the limit to detect oversized responses.
        const auto want = static_cast<DWORD>(std::min(buffer.size(), maxResponse - result.body.size() + 1));
        if (!WinHttpReadData(r, buffer.data(), want, &received)) return LastFailure();
        if (auto error = stopped(); error != HttpError::None) return Failure(error);
        if (!received) return result;
        if (received > maxResponse - result.body.size()) return Failure(HttpError::ResponseTooLarge);
        result.body.append(buffer.data(), received);
    }
}
} // namespace locus::app::net
