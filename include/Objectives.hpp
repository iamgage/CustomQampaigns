#pragma once

// Custom Campaigns' own mission objectives (accuracy, perfect cuts, spins, walls...), checked in the mission level
// next to the base game's objectives, shown in its objective UI and saved in its results.

#include <string>

#include "GlobalNamespace/MissionObjectiveChecker.hpp"
#include "GlobalNamespace/MissionObjectiveTypeSO.hpp"
#include "GlobalNamespace/NoteController.hpp"
#include "GlobalNamespace/ObjectiveValueFormatterSO.hpp"
#include "GlobalNamespace/ObstacleController.hpp"
#include "GlobalNamespace/ScoringElement.hpp"
#include "GlobalNamespace/SimpleValueMissionObjectiveChecker.hpp"
#include "custom-types/shared/macros.hpp"

namespace CustomCampaigns::Objectives {
    enum Kind {
        Accuracy = 0,
        MaintainAccuracy,
        PerfectCuts,
        Spins,
        BombsHit,
        HeadInWall,
        SaberInWall,
        WallHeadbutts,
    };

    /// Kind for a campaign requirement type ("accuracy", "spins"...), -1 when it isn't a custom objective
    int KindForType(std::string const& type);
    /// Kind for an objective type name ("Accuracy", "Spins"...), -1 for the game's own objectives
    int KindForObjectiveName(std::string const& name);
    /// The objective type for a custom requirement, new for every objective so each one gets its own checker
    GlobalNamespace::MissionObjectiveTypeSO* CreateType(std::string const& type);
    /// Plain number formatter, for objective types made without one
    GlobalNamespace::ObjectiveValueFormatterSO* PlainFormatter();

    void InstallHooks();
}

DECLARE_CLASS_CODEGEN(CustomCampaigns, ObjectiveChecker, GlobalNamespace::SimpleValueMissionObjectiveChecker) {
    DECLARE_INSTANCE_FIELD(int, kind);

    DECLARE_OVERRIDE_METHOD_MATCH(void, Init, &GlobalNamespace::MissionObjectiveChecker::Init);
    DECLARE_INSTANCE_METHOD(void, Update);
    DECLARE_INSTANCE_METHOD(void, LateUpdate);
    DECLARE_INSTANCE_METHOD(void, OnDestroy);

   public:
    void Resolve();
    void OnRelativeScore();
    void OnScoringFinished(GlobalNamespace::ScoringElement* element);
    void OnHeadEnteredObstacle(GlobalNamespace::ObstacleController* obstacle);
    void OnNoteCut(GlobalNamespace::NoteController* note);
    void SetValue(int value);
    void UpdateAccuracyStatus();
    void UpdateSpins();
    void UpdateSaberInWall();
};
