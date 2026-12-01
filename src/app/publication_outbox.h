#pragma once
#include "app/online_publication.h"
#include <functional>

namespace locus::app::online {
// One immutable pending package per trusted origin and server owner.
// These operations run on a background worker; no credentials are stored.
struct PublicationDraft {
    std::string playerId,authoringId,title;
    std::optional<std::string> setId,basePublicationId;
};
struct PendingPublication {
    PublicationDraft draft;
    PublicationRequest request;
    std::filesystem::path archive;
    bool paused=false;
};
using PublicationExporter=std::function<bool(const std::filesystem::path&,std::string&)>;
bool LoadPublication(const std::filesystem::path& data,std::string_view origin,std::string_view owner,
    std::optional<PendingPublication>& result,std::string& error);
bool StagePublication(const std::filesystem::path& data,std::string_view origin,
    const PublicationDraft& draft,std::string_view requestId,const PublicationExporter& exportArchive,
    PendingPublication& result,std::string& error);
bool SetPublicationPaused(const std::filesystem::path& data,std::string_view origin,
    const PendingPublication& expected,bool paused,std::string& error);
// Removal is allowed only with an exact terminal server receipt. Local pause
// never removes a record or implies withdrawal of a committed publication.
bool RetirePublication(const std::filesystem::path& data,std::string_view origin,
    const PendingPublication& expected,const PublicationReceipt& receipt,std::string& error);
}
