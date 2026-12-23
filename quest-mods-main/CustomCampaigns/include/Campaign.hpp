#pragma once

// Campaign files, in the format the PC Campaign Editor writes:
//   <campaign>/info.json            name, descriptions, node positions, unlock gates, map height ...
//   <campaign>/0.json, 1.json ...   one mission per node, in node order
//   <campaign>/cover.png            list picture
//   <campaign>/map background.png   picture behind the node map

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "UnityEngine/Color.hpp"

namespace CustomCampaigns {

    struct MapPosition {
        std::vector<int> childNodes;
        float x = 0;
        float y = 0;
        float scale = 1;
        std::string letterPortion;
        int numberPortion = 0;
        std::string nodeDefaultColor;
        std::string nodeHighlightColor;
        std::string nodeOutlineLocation;
        std::string nodeBackgroundLocation;
    };

    struct UnlockGate {
        int clearsToPass = 0;
        float x = 0;
        float y = 0;
    };

    struct Requirement {
        std::string type;  // "blocksMissed", "score", "accuracy" ...
        int count = 0;
        bool isMax = false;
    };

    struct Modifiers {
        bool fastNotes = false;
        int songSpeed = 0;  // GameplayModifiers.SongSpeed: Normal, Faster, Slower, SuperFast
        bool noBombs = false;
        bool disappearingArrows = false;
        bool strictAngles = false;
        bool noObstacles = false;
        bool batteryEnergy = false;
        bool failOnSaberClash = false;
        bool instaFail = false;
        bool noFail = false;
        bool noArrows = false;
        bool ghostNotes = false;
        bool proMode = false;
        bool zenMode = false;
        bool smallCubes = false;
        int energyType = 0;           // Bar, Battery
        int enabledObstacleType = 0;  // All, FullHeightOnly, NoObstacles
        float speedMul = 1;
    };

    struct Mission {
        std::string name;
        std::string songid;  // BeatSaver key (or the folder name for customDownloadURL maps)
        std::string hash;
        std::string customDownloadURL;
        std::string characteristic = "Standard";
        int difficulty = 0;  // Easy, Normal, Hard, Expert, ExpertPlus
        Modifiers modifiers;
        std::vector<Requirement> requirements;
        bool unlockMap = false;
        bool allowStandardLevel = false;  // played as a normal level, so leaderboard mods (BeatLeader) can take the score
        bool hasUnlockableItems = false;
        int alternatives = 0;  // "N.x.json" files next to this mission (not supported yet)
        std::string rawJson;

        // Filled when the song is found or downloaded
        std::string resolvedHash;
    };

    struct Campaign {
        std::filesystem::path path;
        std::string folderName;
        std::string name;
        std::string desc;
        std::string bigDesc;
        bool allUnlocked = false;
        std::vector<MapPosition> mapPositions;
        std::vector<UnlockGate> unlockGates;
        int mapHeight = 500;
        float backgroundAlpha = 1;
        UnityEngine::Color lightColor = UnityEngine::Color(0.188f, 0.620f, 1.0f, 1.0f);
        std::vector<Mission> missions;
        std::string loadError;

        std::filesystem::path CoverPath() const { return path / "cover.png"; }
        std::filesystem::path BackgroundPath() const { return path / "map background.png"; }
    };

    // Folder holding the campaigns, created on first use
    std::filesystem::path CampaignsFolder();
    // Folder for this mod's own saved data
    std::filesystem::path DataFolder();

    // Extracts any new campaign zips, then (re)reads every campaign folder.
    std::vector<std::shared_ptr<Campaign>> const& LoadCampaigns();
    std::vector<std::shared_ptr<Campaign>> const& Campaigns();

    // Objective types the base game can check during a mission
    bool IsBaseObjective(std::string const& type);
    // "Miss", "Accuracy" ...
    std::string ObjectiveLabel(std::string const& type);

    // The id the game stores this mission's progress under (same formula as the PC mod)
    std::string MissionId(Mission const& mission, MapPosition const& position);
}
