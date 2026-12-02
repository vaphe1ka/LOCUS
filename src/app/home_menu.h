#pragma once

#include "app/player_profile_view.h"
#include "app/account_view.h"

namespace locus::app {

// Home presentation data only. RmlUi owns layout, focus and activation.
struct HomeMenuUi {
    PlayerProfileView profile;
    account::HomeView account;
    account::PrivacyView privacy;
    std::string privacyOwner;
    bool privacyEnabled=false;
    bool accountSettingsAvailable=false,managementEnabled=false;
    account::ManagementView management;
};

} // namespace locus::app
