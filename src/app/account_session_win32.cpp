#include "app/account_session.h"
#include "app/account_credentials.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <utility>

namespace locus::app::account {
namespace {
using Clock = std::chrono::steady_clock;
void Clear(std::string& value) {
    SecureZeroMemory(value.data(), value.size());
    value.clear();
}
SignInStatus Error(const net::HttpResult& result, SignInStatus fallback) {
    if (result.error == net::HttpError::Cancelled) return SignInStatus::Cancelled;
    if (result.error == net::HttpError::TimedOut) return SignInStatus::TimedOut;
    return fallback;
}

class AuthenticatedRevisionSource final : public online::RevisionSource {
public:
    AuthenticatedRevisionSource(net::HttpsTransport& transport,const std::string& bearer):transport_(transport),bearer_(bearer){}
    net::HttpResult Describe(std::string_view path,const std::atomic_bool& stop) override {
        return transport_.Get(path,bearer_,online::DescriptorLimit,stop);
    }
    net::HttpResult Download(std::string_view path,const net::DownloadIdentity& expected,
        const std::filesystem::path& target,const std::atomic_bool& stop,const net::TransferProgress& progress) override {
        return transport_.Download(path,bearer_,expected,target,stop,progress);
    }
private:
    net::HttpsTransport& transport_;
    const std::string& bearer_;
};

class WindowsBackend final : public SessionBackend {
public:
    explicit WindowsBackend(Config config, std::filesystem::path directory)
        : config_(std::move(config)), store_(config_), directory_(std::move(directory)) {}
    bool OpenAccountManagement() override { return OpenAccountManagementWithBrowser(config_); }
    SignInResult SignIn(const std::atomic_bool& cancel) override {
        const auto lease = Acquire();
        if (lease != SignInStatus::Success) return {lease, {}};
        if (!store_.Erase()) return {SignInStatus::CredentialStorageFailed, {}};
        // Reset cached endpoints between interactive sessions.
        provider_.reset();
        issuer_.reset();
        api_.reset();
        return SignInWithBrowser(config_, cancel);
    }
    SignInResult Restore(const std::atomic_bool& cancel) override {
        const auto lease = Acquire();
        if (lease != SignInStatus::Success) return {lease, {}};
        // Consume first, so an unavailable provider cannot leave a token
        // eligible for automatic replay after an ambiguous request.
        SavedCredential saved;
        const auto status = store_.Consume(saved);
        if (status == CredentialStatus::Missing) return {SignInStatus::NoSavedSession, {}};
        if (status != CredentialStatus::Ok) return {SignInStatus::CredentialStorageFailed, {}};
        Session previous{{std::move(saved.playerId), {}}, {{}, std::move(saved.refresh), 0}, {}};
        auto result = Exchange(previous, cancel);
        if (result.status == SignInStatus::Success && result.session &&
            result.session->player.id != previous.player.id)
            result.status = SignInStatus::PlayerRejected;
        // On ambiguous exchange failure, let the manager try to revoke the
        // old credential; it must never retry the refresh itself.
        if (!result.session) result.session = std::move(previous);
        else Clear(previous.tokens.refresh);
        return result;
    }
    bool Remember(const Session& current) override {
        return leased_ && store_.Save(current.player.id, current.tokens.refresh);
    }
    bool Forget() override {
        // Never delete a credential owned by another process.
        return !leased_ || store_.Erase();
    }
    void Close() noexcept override {
        store_.Close();
        leased_ = false;
    }
    SignInResult Refresh(const Session& current, const std::atomic_bool& cancel) override {
        if (!leased_ || !store_.Erase()) return {SignInStatus::CredentialStorageFailed, {}};
        return Exchange(current, cancel);
    }
private:
    SignInStatus Acquire() {
        if (!DiscoveryTarget(config_)) return SignInStatus::InvalidConfiguration;
        const auto status = store_.Acquire();
        leased_ = status == CredentialStatus::Ok;
        return leased_ ? SignInStatus::Success : status == CredentialStatus::Busy ?
            SignInStatus::SessionBusy : SignInStatus::CredentialStorageFailed;
    }
    SignInResult Exchange(const Session& current, const std::atomic_bool& cancel) {
        if (!Connect(cancel)) return {SignInStatus::DiscoveryFailed, {}};
        auto form = RefreshForm(config_, current.tokens.refresh);
        if (!form) return {SignInStatus::ExchangeFailed, {}};
        const auto start = Clock::now();
        auto response = issuer_->PostForm(provider_->tokenPath, *form, TokenLimit, cancel);
        Clear(*form);
        auto tokens = ParseTokens(response);
        Clear(response.body);
        if (!tokens) return {Error(response, SignInStatus::ExchangeFailed), {}};
        const auto expiry = start + std::chrono::seconds(tokens->expiresIn);
        // Even on profile failure return the rotated credential to the owner
        // for cleanup. It will never publish a failed result.
        Session next{current.player, std::move(*tokens), expiry};
        if (next.tokens.refresh == current.tokens.refresh)
            return {SignInStatus::ExchangeFailed, std::move(next)};
        const auto profile = api_->Get("/api/v1/me", next.tokens.access, PlayerLimit, cancel);
        auto player = ParsePlayer(profile);
        if (!player){
            if(profile.error==net::HttpError::None&&profile.status==403&&!cancel.load()){
                auto reason=ParseSuspension(api_->Get("/api/v1/account/status",next.tokens.access,PlayerLimit,cancel));
                if(reason&&!cancel.load())return {SignInStatus::Suspended,std::move(next),std::move(*reason)};
            }
            return {Error(profile, profile.status == 401 || profile.status == 403 ?
                SignInStatus::PlayerRejected : SignInStatus::TransportFailed), std::move(next)};
        }
        next.player = std::move(*player);
        return {SignInStatus::Success, std::move(next)};
    }
public:
    online::OwnerSetResult FetchOwnerSet(const Session& current,std::string_view id,
        const std::atomic_bool& cancel) override {
        if(cancel.load())return {online::FetchStatus::Cancelled,{}};
        if(!leased_)return {online::FetchStatus::Unauthorized,{}};
        const auto path=online::OwnerSetPath(id);
        if(!path)return {online::FetchStatus::InvalidDescriptor,{}};
        if(!api_)api_=net::HttpsTransport::Open(config_.apiOrigin);
        if(!api_)return {online::FetchStatus::TransportFailed,{}};
        return online::ReadOwnerSet(api_->Get(*path,current.tokens.access,online::OwnerSetResponseLimit,cancel),id);
    }
    online::OwnerSetResult ChangeOwnerSet(const Session& current,const online::OwnerSet& base,bool withdraw,
        const std::atomic_bool& cancel) override {
        if(cancel.load())return {online::FetchStatus::Cancelled,{}};
        if(!leased_)return {online::FetchStatus::Unauthorized,{}};
        const auto path=online::SetVisibilityPath(base),body=online::SetVisibilityBody(base,withdraw);
        if(!path||!body)return {online::FetchStatus::InvalidDescriptor,{}};
        if(!api_)api_=net::HttpsTransport::Open(config_.apiOrigin);
        if(!api_)return {online::FetchStatus::TransportFailed,{}};
        return online::ReadSetVisibility(api_->PutJson(*path,current.tokens.access,*body,online::OwnerSetResponseLimit,cancel),base,withdraw);
    }
    online::PublicationResult PublishMap(const Session& current,const online::PublicationRequest& request,
        const std::filesystem::path& archive,bool upload,const std::atomic_bool& cancel) override {
        using S=online::PublicationStatus;
        if(cancel.load())return {S::Cancelled,{}};
        if(!leased_)return {S::Unauthorized,{}};
        if(!api_)api_=net::HttpsTransport::Open(config_.apiOrigin);
        if(!api_)return {S::TransportFailed,{}};
        return upload?online::SubmitPublication(*api_,current.tokens.access,request,archive,cancel):
            online::PollPublication(*api_,current.tokens.access,request,cancel);
    }
    online::ReviewResult FetchReview(const Session& current,const online::ReviewRequest& request,
        const std::atomic_bool& cancel) override {
        using F=online::FetchStatus;
        if(cancel.load())return {F::Cancelled,{}};
        if(!leased_)return {F::Unauthorized,{}};
        auto path=online::ReviewPath(request);
        if(!path)return {F::InvalidDescriptor,{}};
        if(!api_)api_=net::HttpsTransport::Open(config_.apiOrigin);
        if(!api_)return {F::TransportFailed,{}};
        const auto capabilities=api_->Get("/api/v1/moderation/capabilities",current.tokens.access,8192,cancel);
        const auto status=online::ReviewHttpStatus(capabilities);
        if(status!=F::Success)return {status,{}};
        auto roles=online::ParseReviewCapabilities(capabilities);
        if(!roles)return {F::InvalidDescriptor,{}};
        if(request.queue&&!( *roles & (online::ReviewModerator|online::ReviewReviewer)))return {F::Unauthorized,{}};
        if(request.moderation&&!online::CanReadModeration(request.moderation->kind,*roles))return {F::Unauthorized,{}};
        net::HttpResult response;
        if(request.decision||(request.moderation&&(request.moderation->decision||request.moderation->submission))){
            auto body=online::ReviewBody(request);
            if(!body)return {F::InvalidDescriptor,{}};
            auto writePath=path;
            if(request.moderation&&request.moderation->kind==online::ModerationKind::Score)
                writePath=online::ModerationScoreDecisionPath(*request.moderation);
            if(!writePath)return {F::InvalidDescriptor,{}};
            if(request.moderation&&request.moderation->kind==online::ModerationKind::OwnReport&&request.moderation->decision)
                *writePath+="/appeal";
            response=api_->PutJson(*writePath,current.tokens.access,*body,online::ReviewResponseLimit,cancel);
            // Score decisions return an acknowledgement, not evidence. Fetch
            // the authoritative detail once; never automatically resend a PUT.
            if(request.moderation&&request.moderation->kind==online::ModerationKind::Score&&
                online::ReviewHttpStatus(response)==F::Success){
                if(!online::ValidateScoreDecisionAck(response,*request.moderation))return {F::InvalidDescriptor,{}};
                response=api_->Get(*path,current.tokens.access,online::ReviewResponseLimit,cancel);
            }
        }else response=api_->Get(*path,current.tokens.access,online::ReviewResponseLimit,cancel);
        return online::ReadReview(response,request,*roles);
    }
    PrivacyResult Privacy(const Session& session,PrivacyAction action,int expected,const std::atomic_bool& cancel) override {
        using F=online::FetchStatus;
        if(cancel.load())return {F::Cancelled,{}};
        if(!leased_)return {F::Unauthorized,{}};
        const auto path=PrivacyPath(action);
        if(!path)return {F::InvalidDescriptor,{}};
        if(!api_)api_=net::HttpsTransport::Open(config_.apiOrigin);
        if(!api_)return {F::TransportFailed,{}};
        net::HttpResult response;
        if(action==PrivacyAction::Refresh)response=api_->Get(*path,session.tokens.access,PlayerLimit,cancel);
        else {
            const auto body=PrivacyBody(action,expected);
            if(!body)return {F::InvalidDescriptor,{}};
            response=api_->PutJson(*path,session.tokens.access,*body,PlayerLimit,cancel);
        }
        if(response.error==net::HttpError::Cancelled)return {F::Cancelled,{}};
        if(response.error!=net::HttpError::None)return {F::TransportFailed,{}};
        if(response.status==401||response.status==403)return {F::Unauthorized,{}};
        if(response.status==429)return {F::RateLimited,{}};
        if(response.status!=200)return {F::Unavailable,{}};
        auto page=ParsePrivacy(response);
        return page?PrivacyResult{F::Success,std::move(page)}:PrivacyResult{F::InvalidDescriptor,{}};
    }
    online::RankingResult FetchRanking(const Session&,const std::atomic_bool& cancel) override {
        if(cancel.load())return {online::FetchStatus::Cancelled,{}};
        if(!leased_)return {online::FetchStatus::Unauthorized,{}};
        if(!api_)api_=net::HttpsTransport::Open(config_.apiOrigin);
        if(!api_)return {online::FetchStatus::TransportFailed,{}};
        return online::ReadRanking(api_->Get(online::RankingPath(),{},online::RankingResponseLimit,cancel));
    }
    online::ProfileResult FetchProfile(const Session&,std::string_view id,const online::ProfileQuery& query,const std::atomic_bool& cancel) override {
        if(cancel.load())return {online::FetchStatus::Cancelled,{}};
        if(!leased_)return {online::FetchStatus::Unauthorized,{}};
        const auto path=online::ProfilePath(id,query);
        if(!path)return {online::FetchStatus::InvalidDescriptor,{}};
        if(!api_)api_=net::HttpsTransport::Open(config_.apiOrigin);
        if(!api_)return {online::FetchStatus::TransportFailed,{}};
        return online::ReadPublicProfile(api_->Get(*path,{},online::ProfileResponseLimit,cancel),id,query);
    }
    online::LeaderboardResult FetchLeaderboard(const Session&,std::string_view id,
        const online::LeaderboardQuery& query,const std::atomic_bool& cancel) override {
        if(cancel.load())return {online::FetchStatus::Cancelled,{}};
        if(!leased_)return {online::FetchStatus::Unauthorized,{}};
        auto path=online::LeaderboardPath(id,query);
        if(!path)return {online::FetchStatus::InvalidDescriptor,{}};
        if(!api_)api_=net::HttpsTransport::Open(config_.apiOrigin);
        if(!api_)return {online::FetchStatus::TransportFailed,{}};
        // Public endpoint: never send the account bearer unnecessarily.
        return online::ReadLeaderboard(api_->Get(*path,{},online::LeaderboardResponseLimit,cancel),id,query);
    }
    online::HistoryResult FetchHistory(const Session& current,std::string_view after,
        const std::atomic_bool& cancel) override {
        if(cancel.load())return {online::FetchStatus::Cancelled,{}};
        if(!leased_)return {online::FetchStatus::Unauthorized,{}};
        auto path=online::HistoryPath(after);
        if(!path)return {online::FetchStatus::InvalidDescriptor,{}};
        if(!api_)api_=net::HttpsTransport::Open(config_.apiOrigin);
        if(!api_)return {online::FetchStatus::TransportFailed,{}};
        return online::ReadHistory(api_->Get(*path,current.tokens.access,online::HistoryResponseLimit,cancel),after);
    }
    online::CatalogResult FetchCatalog(const Session& current,std::string_view after,
                                        const online::CatalogQuery& query,const std::atomic_bool& cancel) override {
        if(cancel.load()) return {online::FetchStatus::Cancelled,{}};
        if(!leased_) return {online::FetchStatus::Unauthorized,{}};
        auto path=online::CatalogPath(after,query);
        if(!path) return {online::FetchStatus::InvalidDescriptor,{}};
        if(!api_) api_=net::HttpsTransport::Open(config_.apiOrigin);
        if(!api_) return {online::FetchStatus::TransportFailed,{}};
        const auto limit=query.detailSet.empty()?online::CatalogResponseLimit:online::SetDetailResponseLimit;
        auto result=online::ReadCatalog(api_->Get(*path,current.tokens.access,limit,cancel),after,query);
        if(result.page&&!cancel.load()){
            if(const auto root=online::StoreForOrigin(directory_,config_.apiOrigin))
                online::AnnotateCachedCatalog(*root,*result.page);
            if(const auto thumb=online::ThumbnailPath(*result.page))
                online::ReadThumbnail(*result.page,api_->Get(*thumb,current.tokens.access,online::ThumbnailBytes,cancel));
        }
        if(cancel.load())return {online::FetchStatus::Cancelled,{}};
        return result;
    }
    online::DownloadQueueSnapshot LoadMapDownload(const Session& current) override {
        if(!leased_)return {false,{}};
        const auto root=online::StoreForOrigin(directory_,config_.apiOrigin);
        return root?online::LoadPendingDownload(*root,current.player.id):online::DownloadQueueSnapshot{false,{}};
    }
    bool DiscardMapDownload(const Session& current,std::string_view id) override {
        if(!leased_)return false;
        const auto root=online::StoreForOrigin(directory_,config_.apiOrigin);
        return root&&online::DiscardPendingDownload(*root,current.player.id,id);
    }
    online::FetchStatus FetchMap(const Session& current,std::string_view id,
                                 const std::atomic_bool& cancel,const online::MapProgress& progress) override {
        return Map(current,id,cancel,false,progress).status;
    }
    online::PrepareResult PrepareMap(const Session& current,std::string_view id,
                                     const std::atomic_bool& cancel) override {
        return Map(current,id,cancel,true);
    }
    online::SpectatorPrepareResult PreparePublicReplay(const Session& current,const online::SpectatorSelection& selection,
        const std::atomic_bool& cancel) override {
        if(cancel.load())return {online::FetchStatus::Cancelled,{}};
        if(!leased_)return {online::FetchStatus::Unauthorized,{}};
        const auto root=online::StoreForOrigin(directory_,config_.apiOrigin);
        if(!root)return {online::FetchStatus::LocalFailure,{}};
        if(!api_)api_=net::HttpsTransport::Open(config_.apiOrigin);
        if(!api_)return {online::FetchStatus::TransportFailed,{}};
        AuthenticatedRevisionSource source(*api_,current.tokens.access);
        return online::PrepareSpectator(source,*root,selection,cancel);
    }
    bool SupportsReplayOutbox() const noexcept override {return !directory_.empty();}
    online::OutboxStatus SaveReplay(std::string_view owner,const online::AttemptReceipt& attempt,
        double offset,const core::ReplayTrace& trace,std::string& error) override {
        const auto root=online::StoreForOrigin(directory_,config_.apiOrigin);
        if(!root){error="Online store unavailable.";return online::OutboxStatus::LocalFailure;}
        const auto result=online::SavePendingReplay(*root,owner,attempt,offset,trace,error);
        if((result==online::OutboxStatus::Saved||result==online::OutboxStatus::AlreadySaved)&&
            intentLease_&&intentLease_->Matches(*root,owner)){
            // Replay is already durable. A failed journal cleanup is safe:
            // recovery will find the exact outbox record before abandoning.
            std::string ignored;
            online::ClearAttemptIntent(*root,owner,attempt.request,ignored);
            intentLease_.reset();
        }
        return result;
    }
    online::AttemptRecoveryStatus RecoverAttempt(const Session& current,const std::atomic_bool& cancel) override {
        using R=online::AttemptRecoveryStatus;
        if(cancel.load())return R::Cancelled;
        if(!leased_)return R::Unauthorized;
        const auto root=online::StoreForOrigin(directory_,config_.apiOrigin);
        if(!root)return R::LocalFailure;
        if(intentLease_)return R::Busy;
        std::string error;
        std::optional<online::AttemptRequest> previous;
        if(!online::LoadAttemptIntent(*root,current.player.id,previous,error))return R::LocalFailure;
        if(!previous)return R::Clean;
        auto lease=online::AttemptIntentLease::Acquire(*root,current.player.id,error);
        if(!lease)return R::Busy;
        if(!api_)api_=net::HttpsTransport::Open(config_.apiOrigin);
        if(!api_)return R::TransportFailed;
        return online::RecoverAttemptIntent(*api_,current.tokens.access,*root,current.player.id,cancel);
    }
    void ReleaseAttemptIntent() noexcept override {intentLease_.reset();}
    bool PendingReplays(const Session& current,online::OutboxIndex& index,std::string& error) override {
        if(!leased_){error="Account unavailable.";return false;}
        const auto root=online::StoreForOrigin(directory_,config_.apiOrigin);
        if(!root){error="Online store unavailable.";return false;}
        return online::ListPendingReplays(*root,current.player.id,index,error);
    }
    online::SubmissionResult SubmitReplay(const Session& current,std::string_view requestId,
        const std::atomic_bool& cancel) override {
        using S=online::SubmissionStatus;
        if(cancel.load())return {S::Cancelled,{}};
        if(!leased_)return {S::Unauthorized,{}};
        const auto root=online::StoreForOrigin(directory_,config_.apiOrigin);
        if(!root)return {S::LocalFailure,{}};
        if(!api_)api_=net::HttpsTransport::Open(config_.apiOrigin);
        if(!api_)return {S::TransportFailed,{}};
        return online::SubmitPendingReplay(*api_,current.tokens.access,*root,current.player.id,requestId,cancel);
    }
    bool DiscardReplay(const Session& current,std::string_view id,std::string& error) override {
        if(!leased_){error="Account unavailable.";return false;}
        const auto root=online::StoreForOrigin(directory_,config_.apiOrigin);
        if(!root){error="Online store unavailable.";return false;}
        return online::DiscardPendingReplay(*root,current.player.id,id,error);
    }
    online::ScoreResult PollScore(const Session& current,const online::AttemptReceipt& attempt,
        std::size_t expectedKeys,const std::atomic_bool& cancel) override {
        using S=online::ScoreStatus;
        if(cancel.load())return {S::Cancelled,{}};
        if(!leased_)return {S::Unauthorized,{}};
        if(!api_)api_=net::HttpsTransport::Open(config_.apiOrigin);
        if(!api_)return {S::TransportFailed,{}};
        return online::PollVerifiedScore(*api_,current.tokens.access,attempt,expectedKeys,cancel);
    }
    std::optional<std::string> NewAttemptRequestId() override {return net::GenerateRequestId();}
    online::AttemptResult Issue(const Session& current,const online::AttemptRequest& request,
                                const std::atomic_bool& cancel) override {
        using A=online::AttemptStatus;using R=online::AttemptRecoveryStatus;
        if(cancel.load())return {A::Cancelled,{}};
        if(!leased_)return {A::Unauthorized,{}};
        const auto root=online::StoreForOrigin(directory_,config_.apiOrigin);
        if(!root)return {A::LocalFailure,{}};
        std::string error;
        if(!intentLease_)intentLease_=online::AttemptIntentLease::Acquire(*root,current.player.id,error);
        if(!intentLease_||!intentLease_->Matches(*root,current.player.id))return {A::LocalFailure,{}};
        std::optional<online::AttemptRequest> previous;
        if(!online::LoadAttemptIntent(*root,current.player.id,previous,error))return {A::LocalFailure,{}};
        if(!api_)api_=net::HttpsTransport::Open(config_.apiOrigin);
        if(!api_)return {A::TransportFailed,{}};
        if(previous&&previous->requestId!=request.requestId){
            const auto recovered=online::RecoverAttemptIntent(*api_,current.tokens.access,*root,current.player.id,cancel);
            switch(recovered){
            case R::Clean:case R::Reconciled:break;
            case R::Cancelled:return {A::Cancelled,{}};
            case R::Unauthorized:return {A::Unauthorized,{}};
            case R::RateLimited:return {A::RateLimited,{}};
            case R::TransportFailed:return {A::TransportFailed,{}};
            default:return {A::LocalFailure,{}};
            }
        }
        if(!online::SaveAttemptIntent(*root,current.player.id,request,error))return {A::LocalFailure,{}};
        // The atomic journal is durable before the first network PUT.
        return online::IssueAttempt(*api_,current.tokens.access,request,cancel);
    }
private:
    online::PrepareResult Map(const Session& current,std::string_view id,
                               const std::atomic_bool& cancel,bool prepare,const online::MapProgress& progress={}) {
        if (cancel.load()) return {online::FetchStatus::Cancelled,{}};
        if (!leased_) return {online::FetchStatus::Unauthorized,{}};
        const auto root=online::StoreForOrigin(directory_,config_.apiOrigin);
        if (!root) return {online::FetchStatus::LocalFailure,{}};
        // Interactive sign-in uses its own transport; lazy API connection
        // is independent of discovery/refresh and always uses trusted origin.
        if (!api_) api_=net::HttpsTransport::Open(config_.apiOrigin);
        if (!api_) return {online::FetchStatus::TransportFailed,{}};
        AuthenticatedRevisionSource source(*api_,current.tokens.access);
        if(prepare)return online::PrepareRevision(source,*root,id,cancel);
        return {online::FetchRevision(source,*root,id,cancel,progress,current.player.id),{}};
    }
public:
    bool Revoke(const Session& current, const std::atomic_bool& cancel) override {
        if (!Connect(cancel)) return false;
        auto form = RevocationForm(config_, current.tokens.refresh);
        if (!form) return false;
        auto result = issuer_->PostForm(provider_->revocationPath, *form, TokenLimit, cancel);
        Clear(*form);
        Clear(result.body);
        return result.error == net::HttpError::None && result.status == 200;
    }
private:
    bool Connect(const std::atomic_bool& cancel) {
        if (provider_ && issuer_ && api_) return true;
        const auto target = DiscoveryTarget(config_);
        if (!target) return false;
        auto issuer = net::HttpsTransport::Open(target->origin);
        auto api = net::HttpsTransport::Open(config_.apiOrigin);
        if (!issuer || !api) return false;
        auto provider = ParseDiscovery(config_, issuer->Get(target->discoveryPath, {}, DiscoveryLimit, cancel));
        if (!provider) return false;
        provider_ = std::move(provider);
        issuer_ = std::move(issuer);
        api_ = std::move(api);
        return true;
    }
    Config config_;
    CredentialStore store_;
    std::filesystem::path directory_;
    bool leased_ = false;
    std::unique_ptr<online::AttemptIntentLease> intentLease_;
    std::optional<Provider> provider_;
    std::unique_ptr<net::HttpsTransport> issuer_, api_;
};
}
std::unique_ptr<SessionBackend> CreateWindowsSessionBackend(Config config, std::filesystem::path directory) {
    return std::make_unique<WindowsBackend>(std::move(config),std::move(directory));
}
} // namespace locus::app::account
