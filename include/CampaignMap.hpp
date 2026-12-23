#pragma once

// Shows a custom campaign on the game's own campaign screens (node map, mission detail, results),
// the way the PC mod does: the base game's nodes are hidden, the campaign's nodes and unlock gates are
// built from copies of them, and everything is put back when the campaign is closed.

#include <memory>
#include <optional>
#include <string>

#include "Campaign.hpp"

#include "GlobalNamespace/GameplayModifiers.hpp"
#include "GlobalNamespace/MissionDataSO.hpp"
#include "GlobalNamespace/MissionNode.hpp"
#include "HMUI/FlowCoordinator.hpp"

namespace CustomCampaigns::Map {
    bool IsActive();
    std::shared_ptr<Campaign> ActiveCampaign();

    // Builds the campaign map and presents the campaign screens over parent. Every song must be installed.
    bool Open(std::shared_ptr<Campaign> campaign, HMUI::FlowCoordinator* parent, std::string& error);
    // Dismisses the campaign screens and restores the base game campaign.
    void Close();

    // -1 when the data / node isn't from the open custom campaign
    int MissionIndex(GlobalNamespace::MissionDataSO* data);
    int MissionIndex(GlobalNamespace::MissionNode* node);
    std::optional<std::string> MissionIdFor(GlobalNamespace::MissionNode* node);
    bool ContainsMissionId(std::string const& missionId);
    // Custom song speed for modifiers built for a mission
    std::optional<float> SpeedFor(GlobalNamespace::GameplayModifiers* modifiers);

    // After a mission ends: songs locked behind cleared missions get unlocked
    void MissionFinished(int missionIndex, bool cleared);
    // At start: unlock songs of missions cleared in earlier sessions
    void RegisterUnlockedSongs();
}
