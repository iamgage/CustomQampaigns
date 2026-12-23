#pragma once

// Missions marked "allowStandardLevel" are played as a normal Solo level, like on PC, so leaderboard mods such as
// BeatLeader see a normal play and can take the score. The mission's objectives are checked here and handed back
// to the campaign screens when the level ends, and the mission detail shows the leaderboard for the map.

#include "GlobalNamespace/CampaignFlowCoordinator.hpp"
#include "GlobalNamespace/MissionNode.hpp"
#include "System/Action.hpp"
#include "TMPro/TextMeshProUGUI.hpp"
#include "UnityEngine/MonoBehaviour.hpp"
#include "custom-types/shared/macros.hpp"

namespace CustomCampaigns::StandardLevel {
    /// From the CampaignFlowCoordinator::StartLevel hook: true when the mission was started as a normal level
    bool TryStart(GlobalNamespace::CampaignFlowCoordinator* flow, System::Action* beforeSceneSwitch);
    /// A mission node was selected: shows the map's leaderboard next to missions that allow normal levels
    void MissionSelected(GlobalNamespace::MissionNode* node);
    /// The campaign is closing: takes the leaderboard off its screens
    void Closing();

    void InstallHooks();
}

DECLARE_CLASS_CODEGEN(CustomCampaigns, ObjectivePanel, UnityEngine::MonoBehaviour) {
    DECLARE_INSTANCE_FIELD(TMPro::TextMeshProUGUI*, text);
    DECLARE_INSTANCE_FIELD(float, timer);
    DECLARE_INSTANCE_METHOD(void, Update);
};
