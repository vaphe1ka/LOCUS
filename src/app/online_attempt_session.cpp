#include "app/online_attempt_session.h"
#include <stdexcept>

namespace locus::app {

OnlineAttemptSession::~OnlineAttemptSession() {
    // Exceptional unwinding also returns a taken lease while its manager
    // is alive. Normal teardown stops transport and artwork first.
    Release();
}

OnlineActivation OnlineAttemptSession::TryActivate(account::SessionManager& owner,
    const std::function<bool(const account::OnlineLaunch&)>& activate) {
    if (launch_) return OnlineActivation::NotReady;
    const auto view=owner.LaunchSnapshot();
    if (view.phase!=account::LaunchPhase::Ready) return OnlineActivation::NotReady;
    auto candidate=owner.TakeOnlineLaunch(view.revision);
    if (!candidate) return OnlineActivation::NotReady;
    // Own the taken lease immediately, including during activation failure.
    owner_=&owner;
    launch_=std::move(candidate);
    try {
        if (activate(*launch_)) {
            completed_=captureFailed_=false;
            return OnlineActivation::Activated;
        }
    } catch (...) {
        Release();
        throw;
    }
    Release();
    return OnlineActivation::Failed;
}

void OnlineAttemptSession::Release() {
    if (!launch_) return;
    // The manager excludes a second taken/retired lease. Failure here
    // means an ownership invariant was violated, not a network error.
    if (!owner_->ReturnOnlineLaunch(launch_))
        throw std::logic_error("Online attempt lease ownership violated");
    owner_=nullptr;
    completed_=captureFailed_=false;
}

bool OnlineAttemptSession::Complete(std::optional<core::ReplayTrace> trace,bool failed,
                                   bool variableRate,std::size_t expectedKeys) {
    if (!launch_ || completed_) return false;
    completed_=true;
    captureFailed_=!trace || failed || variableRate ||
        !owner_->CaptureOnlineReplay(*launch_,std::move(*trace),expectedKeys);
    return !captureFailed_;
}

OnlineResultPresentation OnlineAttemptSession::Result(bool failed) const {
    if (!launch_) return {};
    return PresentOnlineResult(failed,captureFailed_,launch_->PlayerId(),
        launch_->Attempt().request.requestId,owner_->ReplaySaveSnapshot(),
        owner_->ReplayQueueSnapshot(),owner_->ScoreSnapshot());
}

} // namespace locus::app
