#include "app/online_attempt_session.h"
#include <stdexcept>
#include <chrono>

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
            active_=true;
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

void OnlineAttemptSession::CancelPreparation() noexcept {
    if (cancelled_) cancelled_->store(true,std::memory_order_relaxed);
}

OnlineActivation OnlineAttemptSession::PollActivation(account::SessionManager& owner,bool allow,
        const Prepare& prepare,double now,std::string& error) {
    if (active_) return OnlineActivation::NotReady;
    if (worker_.valid()) {
        const auto view=owner.LaunchSnapshot();
        if (!allow || view.phase!=account::LaunchPhase::Taken ||
            view.playerId!=launch_->PlayerId() ||
            view.revisionId!=launch_->Map().Identity().revisionId)
            CancelPreparation();
        if (worker_.wait_for(std::chrono::seconds(0))!=std::future_status::ready)
            return OnlineActivation::Pending;
        PreparedActivation prepared;
        try { prepared=worker_.get(); }
        catch (const std::exception& e) { prepared.error=e.what(); }
        catch (...) { prepared.error="Online preparation failed."; }
        if (cancelled_->load(std::memory_order_relaxed)) {
            Release();
            return OnlineActivation::NotReady;
        }
        error.clear();
        try {
            if (prepared.commit && prepared.commit(now,error)) {
                cancelled_.reset();
                active_=true;
                completed_=captureFailed_=false;
                return OnlineActivation::Activated;
            }
            if (!prepared.error.empty()) error=std::move(prepared.error);
            if (error.empty()) error="Cannot prepare online playback.";
        } catch (const std::exception& e) { error=e.what(); }
        catch (...) { error="Online activation failed."; }
        Release();
        return OnlineActivation::Failed;
    }
    if (!allow || launch_) return OnlineActivation::NotReady;
    const auto view=owner.LaunchSnapshot();
    if (view.phase!=account::LaunchPhase::Ready) return OnlineActivation::NotReady;
    auto candidate=owner.TakeOnlineLaunch(view.revision);
    if (!candidate) return OnlineActivation::NotReady;
    owner_=&owner;
    launch_=std::move(candidate);
    try {
        cancelled_=std::make_shared<std::atomic_bool>(false);
        worker_=std::async(std::launch::async,[prepare,lease=launch_.get(),stop=cancelled_] {
            return prepare(*lease,*stop);
        });
    } catch (const std::exception& e) {
        error=e.what();
        Release();
        return OnlineActivation::Failed;
    }
    return OnlineActivation::Pending;
}

void OnlineAttemptSession::Release() {
    CancelPreparation();
    if (worker_.valid()) {
        try { (void)worker_.get(); } catch (...) {}
    }
    cancelled_.reset();
    if (!launch_) return;
    // The manager excludes a second taken/retired lease. Failure here
    // means an ownership invariant was violated, not a network error.
    if (!owner_->ReturnOnlineLaunch(launch_))
        throw std::logic_error("Online attempt lease ownership violated");
    owner_=nullptr;
    active_=completed_=captureFailed_=false;
}

bool OnlineAttemptSession::Complete(std::optional<core::ReplayTrace> trace,bool failed,
                                   bool variableRate,std::size_t expectedKeys) {
    if (!active_ || completed_ || launch_->IsSpectator()) return false;
    completed_=true;
    captureFailed_=!trace || failed || variableRate ||
        !owner_->CaptureOnlineReplay(*launch_,std::move(*trace),expectedKeys);
    return !captureFailed_;
}

OnlineResultPresentation OnlineAttemptSession::Result(bool failed) const {
    if (!active_) return {};
    if(const auto* d=launch_->SpectatorDetail())return {"REPLAY / "+d->displayName,launch_->SpectatorScore()};
    const auto view=owner_->DeliverySnapshot();
    return PresentOnlineResult(failed,captureFailed_,launch_->PlayerId(),
        launch_->Attempt().request.requestId,view.save,view.queue,view.score);
}

} // namespace locus::app
