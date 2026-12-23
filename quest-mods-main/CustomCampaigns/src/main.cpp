#include "main.hpp"

#include "Campaign.hpp"
#include "CampaignMap.hpp"
#include "Hooks.hpp"
#include "UI/Menu.hpp"

#include "bsml/shared/BSML.hpp"
#include "custom-types/shared/register.hpp"
#include "scotland2/shared/modloader.h"

static modloader::ModInfo modInfo = {MOD_ID, VERSION, 0};

MOD_EXPORT void setup(CModInfo* info) {
    *info = modInfo.to_c();
    Paper::Logger::RegisterFileContextId(MOD_ID);
    logger.info("Custom Campaigns {}: registered mod metadata", VERSION);
}

MOD_EXPORT void late_load() {
    BSML::Init();
    custom_types::Register::AutoRegister();

    BSML::Register::RegisterMainMenu<CustomCampaigns::MenuFlow*>("Custom Campaigns", "Play community-made campaigns on the campaign map");

    CustomCampaigns::InstallHooks();

    try {
        CustomCampaigns::LoadCampaigns();
        CustomCampaigns::Map::RegisterUnlockedSongs();
    } catch (std::exception const& e) {
        logger.error("Startup loading failed: {}", e.what());
    }

    logger.info("Custom Campaigns hooks and menu registered");
}
