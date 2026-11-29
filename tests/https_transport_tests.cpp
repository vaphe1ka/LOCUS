#include "app/https_transport.h"
#include <cstdlib>
#include <fstream>
#include <filesystem>
#include <thread>
#include <chrono>
#include <iostream>
#include <string>
using namespace locus::app::net;
namespace {
void Check(bool ok, const char* message) {
    if (!ok) { std::cerr << message << '\n'; std::exit(1); }
}
}
int main(int argc, char** argv) {
    auto parsed = ParseHttpsOrigin("https://127.0.0.1:5444");
    Check(parsed && parsed->host == "127.0.0.1" && parsed->port == 5444, "loopback HTTPS");
    parsed = ParseHttpsOrigin("https://api.example");
    Check(parsed && parsed->port == 443, "default HTTPS");
    for (const char* bad : {"http://api.example", "https://user@api.example", "https://api.example/",
        "https://api.example?x", "https://api.example#x", "https://api.example:0", "https://api.example:65536",
        "https://api.example:0443", "https://api.example:", "https://api.example\\evil", "https://a..b",
        "https://-a.example", "https://a.example.", "https://[::1]", "https://a%2eb", "https://a b"})
        Check(!ParseHttpsOrigin(bad), "invalid origin accepted");
    Check(ValidRequestPath("/api/v1/maps?after=a%20b&limit=50"), "valid path");
    for (const char* bad : {"", "https://evil.example", "//evil.example", "/\\evil", "/#fragment",
        "/%z0", "/a%2", "/a b", "/a\r\nHost:evil"})
        Check(!ValidRequestPath(bad), "invalid request path");
    Check(ValidBearer("header.payload.sig") && ValidBearer("abc+/=="), "valid bearer");
    for (const char* bad : {"", "==", "a=b", "a\r\nHost: evil", "a b", "a%20"})
        Check(!ValidBearer(bad), "invalid bearer");
    Check(FormEncode("a +&=%/") == "a+%2B%26%3D%25%2F", "form encoding");
    Check(FormEncode("\xC3\xA9") == "%C3%A9", "UTF-8 form encoding");
    const DownloadIdentity tiny{3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"};
    Check(ValidDownloadIdentity(tiny), "valid download identity");
    Check(!ValidDownloadIdentity({0, tiny.sha256}), "empty download identity");
    Check(!ValidDownloadIdentity({MaxDownloadBytes + 1, tiny.sha256}), "oversized download identity");
    Check(!ValidDownloadIdentity({3, std::string(64, 'A')}), "invalid digest accepted");
#ifdef _WIN32
    if (argc == 5) {
        std::atomic_bool cancel{false};
        auto client = HttpsTransport::Open(argv[1]);
        auto untrusted = HttpsTransport::Open(argv[2]);
        Check(bool(client) && bool(untrusted), "open transport");
        auto result = client->Get("/ok", "fixture.token", 64, cancel);
        Check(result.error == HttpError::None && result.status == 200 &&
              result.body == "{}" && result.contentType == "application/json", "trusted HTTPS GET");
        result = client->PostForm("/form", "code=" + FormEncode("a+b&c"), 64, cancel);
        Check(result.error == HttpError::None && result.status == 200 && result.body == "{}", "HTTPS POST form");
        const auto id=GenerateRequestId(), other=GenerateRequestId();
        Check(id&&other&&id->size()==36&&(*id)[14]=='4'&&
            std::string_view("89ab").find((*id)[19])!=std::string_view::npos&&*id!=*other,
            "CNG UUID v4");
        const std::string json=R"({"revisionId":"10000000-0000-0000-0000-000000000001","ratePercent":125,"modFlags":32})";
        result=client->PutJson("/attempt","fixture.token",json,64,cancel);
        Check(result.error==HttpError::None&&result.status==201&&result.body=="{}","authenticated JSON PUT");
        result=client->PutJson("/attempt","fixture.token",json,64,cancel);
        Check(result.error==HttpError::None&&result.status==200,"idempotent JSON PUT");
        result=client->PutJson("/redirect","fixture.token",json,64,cancel);
        Check(result.error==HttpError::Redirect&&result.status==307,"PUT redirect refused");
        Check(client->PutJson("/attempt",{},json,64,cancel).error==HttpError::InvalidInput&&
            client->PutJson("/attempt","bad token",json,64,cancel).error==HttpError::InvalidInput&&
            client->PutJson("/attempt","fixture.token",std::string(1025,'x'),64,cancel).error==HttpError::InvalidInput&&
            client->PutJson("/attempt","fixture.token","",64,cancel).error==HttpError::InvalidInput&&
            client->PutJson("/attempt","fixture.token","{}\n",64,cancel).error==HttpError::InvalidInput,
            "invalid PUT input rejected");
        cancel=true;
        Check(client->PutJson("/attempt","fixture.token",json,64,cancel).error==HttpError::Cancelled,"pre-cancelled PUT");
        cancel=false;
        Check(untrusted->PutJson("/attempt","fixture.token",json,64,cancel).error==HttpError::Transport,
            "untrusted PUT TLS");
        // Send binary NUL bytes and multiple chunks through the real TLS stack.
        std::string payload(5*1024*1024,'x');
        payload[0]='\0';payload[65536]='\0';
        const DownloadIdentity upload{payload.size(),"5ec386390c7da22a2f24911cc6588859fe18e5ad99102ce136bd634fa9d60334"};
        result=client->PutBinary("/replay","fixture.token",upload,payload,64,cancel);
        Check(result.error==HttpError::None&&result.status==202&&result.body=="{}","binary PUT");
        result=client->PutBinary("/replay-redirect","fixture.token",tiny,"abc",64,cancel);
        Check(result.error==HttpError::Redirect&&result.status==307,"binary PUT redirect");
        Check(client->PutBinary("/replay","fixture.token",tiny,"xyz",64,cancel).error==HttpError::IntegrityMismatch&&
            client->PutBinary("/replay","fixture.token",tiny,"ab",64,cancel).error==HttpError::InvalidInput&&
            client->PutBinary("/replay",{},tiny,"abc",64,cancel).error==HttpError::InvalidInput&&
            client->PutBinary("/replay","fixture.token",{MaxUploadBytes+1,tiny.sha256},"abc",64,cancel).error==HttpError::InvalidInput,
            "invalid binary PUT rejected before network");
        cancel=true;
        Check(client->PutBinary("/replay","fixture.token",tiny,"abc",64,cancel).error==HttpError::Cancelled,"pre-cancelled binary PUT");
        cancel=false;
        Check(untrusted->PutBinary("/replay","fixture.token",tiny,"abc",64,cancel).error==HttpError::Transport,"untrusted binary PUT");
        const auto uploadPath=std::filesystem::absolute(std::filesystem::u8path(argv[3])/"upload.locuspack");
        {
            std::ofstream file(uploadPath,std::ios::binary);
            file.write(payload.data(),static_cast<std::streamsize>(payload.size()));
            Check(bool(file),"upload fixture write");
        }
        result=client->PutFile("/replay","fixture.token",upload,uploadPath,64,cancel);
        Check(result.error==HttpError::None&&result.status==202&&result.body=="{}","streamed file PUT");
        Check(client->PutFile("/replay","fixture.token",{upload.bytes,tiny.sha256},uploadPath,64,cancel).error==
              HttpError::IntegrityMismatch,"file digest mismatch");
        Check(client->PutFile("/replay","fixture.token",tiny,uploadPath,64,cancel).error==
              HttpError::LocalIo,"file size mismatch");
        Check(client->PutFile("/replay",{},upload,uploadPath,64,cancel).error==
              HttpError::InvalidInput,"anonymous file PUT");
        Check(untrusted->PutFile("/replay","fixture.token",upload,uploadPath,64,cancel).error==
              HttpError::Transport,"untrusted file PUT");
        cancel=true;
        Check(client->PutFile("/replay","fixture.token",upload,uploadPath,64,cancel).error==
              HttpError::Cancelled,"pre-cancelled file PUT");
        cancel=false;
        Check(std::filesystem::remove(uploadPath),"file upload handle released");
        result = client->Get("/redirect", "fixture.token", 64, cancel);
        Check(result.error == HttpError::Redirect && result.status == 302 && result.body.empty(), "redirect followed");
        result = client->Get("/large", {}, 64, cancel);
        Check(result.error == HttpError::ResponseTooLarge && result.body.empty(), "body limit");
        result = client->Get("/encoded", {}, 64, cancel);
        Check(result.error == HttpError::UnsupportedEncoding, "unexpected encoding");
        result = client->Get("/denied", {}, 64, cancel);
        Check(result.error == HttpError::None && result.status == 403, "HTTP status lost");
        result = untrusted->Get("/ok", "fixture.token", 64, cancel);
        Check(result.error == HttpError::Transport, "untrusted TLS accepted");
        const auto folder = std::filesystem::u8path(argv[3]);
        const auto target = folder / std::filesystem::u8path("Проверено.locuspack");
        const DownloadIdentity large{5ULL * 1024 * 1024, argv[4]};
        Check(ValidDownloadIdentity(large), "large identity");
        result = client->Download("/binary", "fixture.token", large, target, cancel);
        Check(result.error == HttpError::None && result.status == 200 && result.body.empty() &&
              std::filesystem::file_size(target) == large.bytes, "streamed download");
        {
            std::ifstream file(target, std::ios::binary);
            char c = 0;
            while (file.get(c)) Check(c == 'x', "downloaded bytes differ");
            Check(file.eof(), "download read");
        }
        result = client->Download("/binary", "fixture.token", large, target, cancel);
        Check(result.error == HttpError::LocalIo && std::filesystem::file_size(target) == large.bytes,
              "existing file replaced");
        const auto failed = folder / "failed.locuspack";
        auto reject = [&](const char* path, HttpError expected) {
            const auto response = client->Download(path, "fixture.token", tiny, failed, cancel);
            Check(response.error == expected && !std::filesystem::exists(failed), path);
        };
        reject("/binary-wrong-bytes", HttpError::IntegrityMismatch);
        reject("/binary-wrong-hash", HttpError::InvalidResponse);
        reject("/binary-wrong-size", HttpError::InvalidResponse);
        reject("/binary-no-hash", HttpError::InvalidResponse);
        reject("/binary-duplicate", HttpError::InvalidResponse);
        reject("/binary-encoded", HttpError::UnsupportedEncoding);
        reject("/binary-type", HttpError::InvalidResponse);
        reject("/redirect", HttpError::Redirect);
        result = client->Download("/denied", "fixture.token", tiny, failed, cancel);
        Check(result.error == HttpError::None && result.status == 403 && !std::filesystem::exists(failed),
              "error downloaded");
        result = client->Download("/binary-short", "fixture.token", tiny, failed, cancel);
        Check(result.error != HttpError::None && !std::filesystem::exists(failed), "truncated download");
        result = untrusted->Download("/binary", "fixture.token", large, failed, cancel);
        Check(result.error == HttpError::Transport && !std::filesystem::exists(failed), "untrusted download");
        // Cancel a live transfer after the first chunk. The blocking read has
        // a finite WinHTTP timeout; no partial file may survive normal exit.
        std::thread stop([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            cancel.store(true);
        });
        result = client->Download("/binary-slow", "fixture.token", large, failed, cancel);
        stop.join();
        Check(result.error == HttpError::Cancelled && !std::filesystem::exists(failed), "live cancellation");
        cancel.store(true);
        Check(client->Download("/binary", "fixture.token", large, failed, cancel).error == HttpError::Cancelled &&
              !std::filesystem::exists(failed), "pre-cancelled download");
        Check(client->Download("/binary", "fixture.token", {0, large.sha256}, failed, cancel).error ==
              HttpError::InvalidInput, "invalid download size");
        Check(client->Download("/binary", {}, large, failed, cancel).error == HttpError::InvalidInput,
              "anonymous binary transfer");
        Check(client->Get("/ok", {}, 64, cancel).error == HttpError::Cancelled, "cancelled request");
        Check(client->Get("//evil.example", {}, 64, cancel).error == HttpError::InvalidInput, "absolute target accepted");
    }
#else
    (void)argc; (void)argv;
#endif
    return 0;
}
