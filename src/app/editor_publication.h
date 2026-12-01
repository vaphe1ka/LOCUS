#pragma once
#include "app/account_session.h"
#include <future>
#include <utility>

namespace locus::app {
// One publication per desktop session. Owns the staged archive until a
// terminal receipt or logout; the account worker owns all network access.
// Destroy after the account worker is joined.
class EditorPublication final {
public:
    explicit EditorPublication(std::filesystem::path staging):staging_(std::move(staging)){}
    ~EditorPublication();
    void Click(account::SessionManager* account,const std::filesystem::path& root,
        const std::filesystem::path& folder,const std::string& setId,const std::string& title);
    void Tick(account::SessionManager* account);
    // Refresh only the visible saved set; no network or disk work on the UI thread.
    void ObserveSet(account::SessionManager* account,std::string_view authoringId);
    const std::string& IdentityStatus() const noexcept {return identityStatus_;}
    const std::string& Status() const noexcept {return status_;}
    const std::string& Button() const noexcept {return button_;}
    bool Enabled() const noexcept {return enabled_;}
    bool Active() const noexcept {return preparing_.valid()||request_.has_value();}
private:
    struct Prepared {
        std::filesystem::path folder;
        online::PublicationRequest request;
        std::string error;
    };
    void Clean() noexcept;
    static Prepared Prepare(std::filesystem::path staging,std::filesystem::path root,
        std::filesystem::path folder,std::string id,std::string requestId);
    std::filesystem::path staging_,ownedFolder_;
    std::future<Prepared> preparing_;
    std::optional<online::PublicationRequest> request_;
    std::string owner_,title_,status_,button_="PUBLISH";
    bool submitted_=false,enabled_=false,abandoned_=false;
    std::chrono::steady_clock::time_point next_{},identityNext_{};
    std::string identityOwner_,identityTarget_,identityStatus_;
    bool identityPending_=false;
};
}
