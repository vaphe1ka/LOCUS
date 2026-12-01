#pragma once
#include "app/online_attempt.h"
#include "core/replay.h"
#include <vector>
#include <memory>

namespace locus::app::online {
// A durable record, independent of credentials and of the playback stage.
// The directory is private, scoped to a trusted API origin and owner.
// The worker exclusively owns mutations; no UI-thread I/O.
struct PendingReplay {
    std::string playerId;
    AttemptReceipt attempt;
    net::DownloadIdentity identity;
    std::string bytes;
};
inline constexpr std::size_t OutboxMaxRecords=64;
inline constexpr std::uint64_t OutboxMaxBytes=256ULL*1024*1024;
enum class OutboxStatus { Saved, AlreadySaved, Conflict, Invalid, Capacity, LocalFailure };
struct OutboxIndex {
    std::vector<std::string> requestIds;
    std::uint64_t bytes=0;
};
// root is returned by StoreForOrigin; it must already exist.
// The owner is a canonical server UUID. Missing queue is an empty index.
bool ListPendingReplays(const std::filesystem::path& root,std::string_view playerId,
                        OutboxIndex& index,std::string& error);
// Hold this lease from first issuance until playback has ended and any
// captured replay has been saved. A second process may sign in after logout
// but cannot reconcile an intent still owned by the first process.
class AttemptIntentLease {
public:
    ~AttemptIntentLease();
    AttemptIntentLease(const AttemptIntentLease&)=delete;
    static std::unique_ptr<AttemptIntentLease> Acquire(const std::filesystem::path& root,
        std::string_view playerId,std::string& error);
    bool Matches(const std::filesystem::path& root,std::string_view playerId) const noexcept;
private:
    struct Impl;
    explicit AttemptIntentLease(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};
// A single durable issuance intent per origin and owner. Persist before
// any PUT. The authenticated worker exclusively owns the journal; an
// unresolved or corrupt record is never overwritten by another attempt.
bool SaveAttemptIntent(const std::filesystem::path& root,std::string_view playerId,
                       const AttemptRequest& request,std::string& error);
bool LoadAttemptIntent(const std::filesystem::path& root,std::string_view playerId,
                       std::optional<AttemptRequest>& request,std::string& error);
bool ClearAttemptIntent(const std::filesystem::path& root,std::string_view playerId,
                        const AttemptRequest& request,std::string& error);
// Caller passes only a completed live run from TurnJudge::CompletedReplay.
// Actual scoring completeness is verified by the server, not the file format.
OutboxStatus SavePendingReplay(const std::filesystem::path& root,std::string_view playerId,
                               const AttemptReceipt& attempt,double expectedOffset,
                               const core::ReplayTrace& trace,std::string& error);
bool LoadPendingReplay(const std::filesystem::path& root,std::string_view playerId,
                       std::string_view requestId,PendingReplay& output,std::string& error);
// Explicit user-confirmed discard, not a successful submission. Only a
// canonical regular file in the current owner's private outbox is eligible,
// even if its payload is corrupt. No recursive or arbitrary-path deletion.
bool DiscardPendingReplay(const std::filesystem::path& root,std::string_view playerId,
                          std::string_view requestId,std::string& error);
// Accept only a matching server receipt. Uploading is not durable acceptance;
// failed/rejected/expired and ambiguous responses retain the local record.
bool AcceptedReplay(const PendingReplay& pending,const net::HttpResult& response);
bool RemoveAcceptedReplay(const std::filesystem::path& root,const PendingReplay& pending,
                          const net::HttpResult& response,std::string& error);
}
