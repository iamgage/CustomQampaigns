#include "Hooks.hpp"

#include "CampaignMap.hpp"
#include "Downloader.hpp"
#include "Objectives.hpp"
#include "StandardLevel.hpp"
#include "main.hpp"

#include "beatsaber-hook/shared/hooking.hpp"

#include "GlobalNamespace/AchievementsEvaluationHandler.hpp"
#include "GlobalNamespace/CampaignFlowCoordinator.hpp"
#include "GlobalNamespace/CampaignProgressModel.hpp"
#include "GlobalNamespace/GameplayModifiers.hpp"
#include "GlobalNamespace/IMissionNode.hpp"
#include "GlobalNamespace/MissionCompletionResults.hpp"
#include "GlobalNamespace/MissionLevelDetailViewController.hpp"
#include "GlobalNamespace/MissionLevelScenesTransitionSetupData.hpp"
#include "GlobalNamespace/MissionNode.hpp"
#include "GlobalNamespace/MissionNodeVisualController.hpp"
#include "GlobalNamespace/MissionSelectionMapViewController.hpp"
#include "GlobalNamespace/MissionSelectionNavigationController.hpp"
#include "HMUI/ViewController.hpp"
#include "System/Action_2.hpp"
#include "UnityEngine/UI/Button.hpp"

using namespace GlobalNamespace;

namespace {
    template <class F>
    void Guard(char const* what, F&& fn) {
        try {
            fn();
        } catch (std::exception const& e) {
            logger.error("{} threw: {}", what, e.what());
        } catch (...) {
            logger.error("{} threw", what);
        }
    }
}

// Progress of custom missions is saved under an id made from the mission, like the PC mod
MAKE_HOOK_MATCH(MissionNode_get_missionId, &MissionNode::get_missionId, StringW, MissionNode* self) {
    if (CustomCampaigns::Map::IsActive()) {
        if (auto id = CustomCampaigns::Map::MissionIdFor(self))
            return StringW(*id);
    }
    return MissionNode_get_missionId(self);
}

// Back from the mission map closes the custom campaign and puts the base game's map back
MAKE_HOOK_MATCH(
    CampaignFlowCoordinator_BackButtonWasPressed, &CampaignFlowCoordinator::BackButtonWasPressed, void, CampaignFlowCoordinator* self,
    HMUI::ViewController* topViewController
) {
    if (CustomCampaigns::Map::IsActive() && topViewController &&
        topViewController == static_cast<HMUI::ViewController*>(self->_missionSelectionNavigationController.unsafe_ptr())) {
        Guard("closing the campaign", []() { CustomCampaigns::Map::Close(); });
        return;
    }
    CampaignFlowCoordinator_BackButtonWasPressed(self, topViewController);
}

// "All missions unlocked" campaigns
MAKE_HOOK_MATCH(CampaignProgressModel_IsMissionCleared, &CampaignProgressModel::IsMissionCleared, bool, CampaignProgressModel* self, StringW missionId) {
    if (CustomCampaigns::Map::IsActive()) {
        auto campaign = CustomCampaigns::Map::ActiveCampaign();
        if (campaign && campaign->allUnlocked && CustomCampaigns::Map::ContainsMissionId(static_cast<std::string>(missionId)))
            return true;
    }
    return CampaignProgressModel_IsMissionCleared(self, missionId);
}

// Missions with a custom song speed
MAKE_HOOK_MATCH(GameplayModifiers_get_songSpeedMul, &GameplayModifiers::get_songSpeedMul, float, GameplayModifiers* self) {
    if (auto speed = CustomCampaigns::Map::SpeedFor(self))
        return *speed;
    return GameplayModifiers_get_songSpeedMul(self);
}

// Custom missions don't count towards the game's campaign achievements
MAKE_HOOK_MATCH(
    AchievementsEvaluationHandler_HandleCampaignOverallStatsDataDidUpdate, &AchievementsEvaluationHandler::HandleCampaignOverallStatsDataDidUpdate,
    void, AchievementsEvaluationHandler* self, MissionCompletionResults* results, IMissionNode* missionNode
) {
    if (CustomCampaigns::Map::IsActive() && CustomCampaigns::Map::MissionIndex(reinterpret_cast<MissionNode*>(missionNode)) >= 0)
        return;
    AchievementsEvaluationHandler_HandleCampaignOverallStatsDataDidUpdate(self, results, missionNode);
}

// Selecting a node whose song went missing shouldn't try to preview a song that isn't there
MAKE_HOOK_MATCH(
    MissionSelectionMapViewController_HandleMissionNodeSelectionManagerDidSelectMissionNode,
    &MissionSelectionMapViewController::HandleMissionNodeSelectionManagerDidSelectMissionNode, void, MissionSelectionMapViewController* self,
    MissionNodeVisualController* visual
) {
    if (CustomCampaigns::Map::IsActive() && visual) {
        auto node = visual->_missionNode.unsafe_ptr();
        int index = CustomCampaigns::Map::MissionIndex(node);
        auto campaign = CustomCampaigns::Map::ActiveCampaign();
        if (index >= 0 && campaign && !CustomCampaigns::Downloader::FindLevel(campaign->missions[index])) {
            logger.warn("Song for mission {} is missing", campaign->missions[index].name);
            self->_selectedMissionNode = node;
            if (auto event = self->didSelectMissionLevelEvent)
                event->Invoke(self, node);
            Guard("leaderboard", [node]() { CustomCampaigns::StandardLevel::MissionSelected(node); });
            return;
        }
    }
    MissionSelectionMapViewController_HandleMissionNodeSelectionManagerDidSelectMissionNode(self, visual);
    if (CustomCampaigns::Map::IsActive() && visual) {
        auto node = visual->_missionNode.unsafe_ptr();
        Guard("leaderboard", [node]() { CustomCampaigns::StandardLevel::MissionSelected(node); });
    }
}

// The detail panel reads the song; if that fails for a custom mission, keep the screen usable
MAKE_HOOK_MATCH(MissionLevelDetailViewController_RefreshContent, &MissionLevelDetailViewController::RefreshContent, void, MissionLevelDetailViewController* self) {
    if (!CustomCampaigns::Map::IsActive()) {
        MissionLevelDetailViewController_RefreshContent(self);
        return;
    }
    try {
        MissionLevelDetailViewController_RefreshContent(self);
    } catch (...) {
        logger.error("Mission detail failed to show, the song is probably missing");
        if (self->_playButton)
            self->_playButton->set_interactable(false);
    }
}

// Songs locked behind a mission unlock once it's cleared
MAKE_HOOK_MATCH(
    CampaignFlowCoordinator_HandleMissionLevelSceneDidFinish, &CampaignFlowCoordinator::HandleMissionLevelSceneDidFinish, void,
    CampaignFlowCoordinator* self, MissionLevelScenesTransitionSetupData* setupData, MissionCompletionResults* results
) {
    int index = -1;
    if (CustomCampaigns::Map::IsActive() && self->_missionSelectionNavigationController)
        index = CustomCampaigns::Map::MissionIndex(self->_missionSelectionNavigationController->get_selectedMissionNode().unsafe_ptr());

    CampaignFlowCoordinator_HandleMissionLevelSceneDidFinish(self, setupData, results);

    if (index >= 0 && results)
        Guard("unlocking songs", [index, results]() { CustomCampaigns::Map::MissionFinished(index, results->get_IsMissionComplete()); });
}

namespace CustomCampaigns {
    void InstallHooks() {
        INSTALL_HOOK(logger, MissionNode_get_missionId);
        INSTALL_HOOK(logger, CampaignFlowCoordinator_BackButtonWasPressed);
        INSTALL_HOOK(logger, CampaignProgressModel_IsMissionCleared);
        INSTALL_HOOK(logger, GameplayModifiers_get_songSpeedMul);
        INSTALL_HOOK(logger, AchievementsEvaluationHandler_HandleCampaignOverallStatsDataDidUpdate);
        INSTALL_HOOK(logger, MissionSelectionMapViewController_HandleMissionNodeSelectionManagerDidSelectMissionNode);
        INSTALL_HOOK(logger, MissionLevelDetailViewController_RefreshContent);
        INSTALL_HOOK(logger, CampaignFlowCoordinator_HandleMissionLevelSceneDidFinish);
        Objectives::InstallHooks();
        StandardLevel::InstallHooks();
    }
}
