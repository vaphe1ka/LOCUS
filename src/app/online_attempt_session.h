#pragma once
#include "app/online_screen_controller.h"
#include <atomic>
#include <functional>
#include <future>
#include <memory>
#include <optional>

namespace locus::app {

enum class OnlineActivation { NotReady, Pending, Failed, Activated };

// Main-thread owner of a single authorized attempt. The account manager
// must outlive this owner. An activation callback commits the prepared map
// to the actual transport; it must leave playback unchanged on failure.
// Stop all media consumers before Release() on normal navigation.
class OnlineAttemptSession {
public:
    OnlineAttemptSession()=default;
    ~OnlineAttemptSession();
    OnlineAttemptSession(const OnlineAttemptSession&)=delete;
    OnlineAttemptSession& operator=(const OnlineAttemptSession&)=delete;
    explicit operator bool() const noexcept { return active_; }
    bool Preparing() const noexcept { return worker_.valid(); }
    const online::PreparedRevision& Map() const noexcept { return launch_->Map(); }
    bool IsSpectator() const noexcept {return active_&&launch_->IsSpectator();}
    std::optional<core::ReplayTrace> TakeSpectatorTrace(){return IsSpectator()?launch_->TakeSpectatorTrace():std::nullopt;}

    OnlineActivation TryActivate(account::SessionManager& owner,
        const std::function<bool(const account::OnlineLaunch&)>& activate);
    // Prepare may read only the immutable lease and its own snapshots on a
    // worker. The returned commit runs on the owner thread.
    struct PreparedActivation {
        std::function<bool(double,std::string&)> commit;
        std::string error;
    };
    using Prepare=std::function<PreparedActivation(const account::OnlineLaunch&,const std::atomic_bool&)>;
    OnlineActivation PollActivation(account::SessionManager& owner,bool allow,
        const Prepare& prepare,double now,std::string& error);
    void CancelPreparation() noexcept;
    // Explicit shutdown may join; navigation uses PollActivation(false).
    void Release();
    // The completed edge is consumed once, even when capture fails.
    bool Complete(std::optional<core::ReplayTrace> trace,bool failed,
                  bool variableRate,std::size_t expectedKeys);
    OnlineResultPresentation Result(bool failed) const;
private:
    account::SessionManager* owner_=nullptr;
    std::unique_ptr<account::OnlineLaunch> launch_;
    bool active_=false,completed_=false,captureFailed_=false;
    std::shared_ptr<std::atomic_bool> cancelled_;
    std::future<PreparedActivation> worker_;
};

} // namespace locus::app
