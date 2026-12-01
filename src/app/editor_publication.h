#pragma once
#include "app/account_session.h"
#include "app/publication_outbox.h"
#include <future>
#include <utility>

namespace locus::app {
// One durable pending publication per origin/player. Background disk work
// is separate from the account transport; neither borrows editor state.
class EditorPublication final {
public:
    explicit EditorPublication(std::filesystem::path data):data_(std::move(data)){}
    void Configure(std::string origin){origin_=std::move(origin);}
    void Click(account::SessionManager* account,const std::filesystem::path& root,
        const std::filesystem::path& folder,const std::string& setId,const std::string& title);
    void Tick(account::SessionManager* account);
    void ObserveSet(account::SessionManager* account,std::string_view authoringId);
    bool ChangeVisibility(account::SessionManager* account,std::uint64_t revision,bool withdraw);
    std::uint64_t VisibilityRevision() const noexcept {return visibilityRevision_;}
    const std::string& VisibilityButton() const noexcept {return visibilityButton_;}
    bool VisibilityEnabled() const noexcept {return visibilityEnabled_;}
    const std::string& IdentityStatus() const noexcept {return identityStatus_;}
    const std::string& Status() const noexcept {return status_;}
    const std::string& Button() const noexcept {return button_;}
    bool Enabled() const noexcept {return enabled_;}
    bool QueueAction() const noexcept {return pending_.has_value()||(!loaded_&&!owner_.empty());}
private:
    enum class Work { Load, Stage, Pause, Resume, Retire };
    struct Outcome {
        std::string owner,error;
        std::optional<online::PendingPublication> pending;
        Work kind=Work::Load;
        bool ok=false;
    };
    void Load();
    void ChangePause(bool paused);
    void Retire(const online::PublicationReceipt& receipt);
    void Reset(std::string owner);
    std::filesystem::path data_;
    std::string origin_;
    std::future<Outcome> work_;
    std::optional<online::PendingPublication> pending_;
    std::string owner_,status_,button_="PUBLISH";
    bool loaded_=false,submitted_=false,enabled_=false,manualRetry_=false;
    std::chrono::steady_clock::time_point next_{},identityNext_{};
    std::string identityOwner_,identityTarget_,identityStatus_;
    bool identityPending_=false,visibilityChanging_=false,visibilityEnabled_=false;
    std::uint64_t visibilityRevision_=0;
    std::string visibilityButton_="WITHDRAW ONLINE";
};
}
