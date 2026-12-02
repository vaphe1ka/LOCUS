#pragma once
#include "app/online_screen_controller.h"
#include <RmlUi/Core/ElementDocument.h>

namespace locus::app {
// Native presenter owns DOM selection only; SessionManager owns requests,
// account identity and storage. Commands carry the rendered generation.
class NativeCatalogUi {
public:
    void Attach(Rml::ElementDocument* document);
    bool Sync(const account::SessionView& session,const account::CatalogView& catalog,
              const account::MapFetchView& fetch,const account::LaunchView& launch={},
              std::string_view playbackError={},const account::ReplayQueueView& queue={},const account::HistoryView& history={},const account::LeaderboardView& leaderboard={},const account::PublicProfileView& profile={},const account::RankingView& ranking={},const account::ReviewView& review={});
    void Click(Rml::Element* target);
    CatalogCommand TakeCommand();
    void Search();
    std::shared_ptr<const online::CatalogPage> ThumbnailPage() const noexcept;
private:
    void Details();
    void ResetSearch();
    void QueueDetails();
    void HistoryDetails();
    void LeaderboardDetails(bool allowed,bool ranked);
    void ProfileDetails(bool available);
    void RankingDetails(bool available);
    void ReviewDetails(bool available);
    bool ClickQueue(Rml::Element* target,std::string_view action);
    void SyncMods(bool editable,bool frozen);
    bool ClickMod(Rml::Element* target,std::string_view action);
    Rml::ElementDocument* document_=nullptr;
    std::shared_ptr<const online::CatalogPage> page_;
    std::string selected_, owner_;
    account::CatalogView catalog_;
    account::MapFetchView fetch_;
    account::LaunchView launch_;
    std::string playbackError_;
    bool signedIn_=false, modsEditable_=false;
    core::PlayMods mods_;
    std::string modsOwner_;
    account::ReplayQueueView queue_;
    std::shared_ptr<const std::vector<account::ReplayQueueEntry>> queueRows_;
    std::string queueSelected_,confirmDiscard_;
    bool queueOpen_=false,queueEditable_=false,historyOpen_=false;
    account::HistoryView history_;
    account::LeaderboardView leaderboard_;
    bool leaderboardOpen_=false;
    bool profileOpen_=false,profileFromBoard_=false;
    bool rankingOpen_=false,profileFromRanking_=false;
    account::RankingView ranking_;
    account::ReviewView review_;
    std::shared_ptr<const online::ReviewPage> reviewRows_;
    std::uint64_t reviewRevision_=~std::uint64_t(0);
    std::string reviewSelected_,reviewError_;
    bool reviewOpen_=false;
    std::optional<CatalogCommand> reportDraft_;
    std::shared_ptr<const online::RankingPage> rankingRows_;
    std::uint64_t rankingRevision_=~std::uint64_t(0);
    std::string profileTarget_;
    account::PublicProfileView profile_;
    std::shared_ptr<const online::PublicProfile> profileRows_;
    std::uint64_t profileRevision_=~std::uint64_t(0);
    std::shared_ptr<const online::LeaderboardPage> leaderboardRows_;
    std::uint64_t leaderboardRevision_=~std::uint64_t(0);
    std::shared_ptr<const online::HistoryPage> historyRows_;
    std::uint64_t historyRevision_=~std::uint64_t(0);
    std::uint64_t queueRevision_=~std::uint64_t(0);
    std::uint64_t sessionRevision_=~std::uint64_t(0), catalogRevision_=~std::uint64_t(0),
        fetchRevision_=~std::uint64_t(0), launchRevision_=~std::uint64_t(0);
    CatalogCommand pending_;
    bool searchEditable_=false;
    online::CatalogStatus searchStatus_=online::CatalogStatus::All;
    online::CatalogSort searchSort_=online::CatalogSort::Identity;
    std::string searchError_;
};
}
