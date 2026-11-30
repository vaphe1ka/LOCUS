#pragma once
#include "app/online_screen_controller.h"
#include <functional>
#include <optional>

namespace locus::app {

enum class OnlineActivation { NotReady, Failed, Activated };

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
    explicit operator bool() const noexcept { return bool(launch_); }
    const online::PreparedRevision& Map() const noexcept { return launch_->Map(); }
    const account::OnlineLaunch* Current() const noexcept { return launch_.get(); }

    OnlineActivation TryActivate(account::SessionManager& owner,
        const std::function<bool(const account::OnlineLaunch&)>& activate);
    void Release();
    // The completed edge is consumed once, even when capture fails.
    bool Complete(std::optional<core::ReplayTrace> trace,bool failed,
                  bool variableRate,std::size_t expectedKeys);
    OnlineResultPresentation Result(bool failed) const;
private:
    account::SessionManager* owner_=nullptr;
    std::unique_ptr<account::OnlineLaunch> launch_;
    bool completed_=false,captureFailed_=false;
};

} // namespace locus::app
