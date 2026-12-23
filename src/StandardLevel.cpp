#include "StandardLevel.hpp"

#include <cmath>
#include <optional>
#include <vector>

#include "CampaignMap.hpp"
#include "Downloader.hpp"
#include "Objectives.hpp"
#include "main.hpp"

#include "beatsaber-hook/shared/hooking.hpp"
#include "bsml/shared/BSML-Lite/Creation/Misc.hpp"
#include "bsml/shared/BSML-Lite/Creation/Text.hpp"
#include "custom-types/shared/delegate.hpp"
#include "metacore-bs/shared/game.hpp"

#include "GlobalNamespace/BadCutsMissionObjectiveChecker.hpp"
#include "GlobalNamespace/BeatmapKey.hpp"
#include "GlobalNamespace/BeatmapLevelsModel.hpp"
#include "GlobalNamespace/ColorScheme.hpp"
#include "GlobalNamespace/ColorSchemesSettings.hpp"
#include "GlobalNamespace/ComboController.hpp"
#include "GlobalNamespace/ComboMissionObjectiveChecker.hpp"
#include "GlobalNamespace/FullComboMissionObjectiveChecker.hpp"
#include "GlobalNamespace/GameMode.hpp"
#include "GlobalNamespace/GameplayAdditionalInformation.hpp"
#include "GlobalNamespace/GameplayModifiers.hpp"
#include "GlobalNamespace/GameplaySetupViewController.hpp"
#include "GlobalNamespace/HandsMovementMissionObjectiveChecker.hpp"
#include "GlobalNamespace/LevelCompletionResults.hpp"
#include "GlobalNamespace/MenuTransitionsHelper.hpp"
#include "GlobalNamespace/MissMissionObjectiveChecker.hpp"
#include "GlobalNamespace/MissionCompletionResults.hpp"
#include "GlobalNamespace/MissionDataSO.hpp"
#include "GlobalNamespace/MissionObjective.hpp"
#include "GlobalNamespace/MissionObjectiveChecker.hpp"
#include "GlobalNamespace/MissionObjectiveResult.hpp"
#include "GlobalNamespace/MissionObjectiveTypeSO.hpp"
#include "GlobalNamespace/MissionSelectionNavigationController.hpp"
#include "GlobalNamespace/ObjectiveValueFormatterSO.hpp"
#include "GlobalNamespace/OverrideEnvironmentSettings.hpp"
#include "GlobalNamespace/PlatformLeaderboardViewController.hpp"
#include "GlobalNamespace/PlayerSpecificSettings.hpp"
#include "GlobalNamespace/PlaymodeOptions.hpp"
#include "GlobalNamespace/SaberActivityCounter.hpp"
#include "GlobalNamespace/ScoreController.hpp"
#include "GlobalNamespace/ScoreMissionObjectiveChecker.hpp"
#include "GlobalNamespace/SoloFreePlayFlowCoordinator.hpp"
#include "GlobalNamespace/StandardLevelScenesTransitionSetupData.hpp"
#include "HMUI/ViewController.hpp"
#include "System/Action_2.hpp"
#include "TMPro/FontStyles.hpp"
#include "TMPro/TextAlignmentOptions.hpp"
#include "UnityEngine/Canvas.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Quaternion.hpp"
#include "UnityEngine/RenderMode.hpp"
#include "UnityEngine/Resources.hpp"
#include "UnityEngine/Time.hpp"
#include "UnityEngine/Transform.hpp"
#include "UnityEngine/Vector3.hpp"

DEFINE_TYPE(CustomCampaigns, ObjectivePanel);

using namespace GlobalNamespace;
using namespace UnityEngine;
using Status = MissionObjectiveChecker::Status;
using Comparison = MissionObjective::ReferenceValueComparisonType;
using LevelEndAction = LevelCompletionResults::LevelEndAction;
using LevelDelegate = System::Action_2<StandardLevelScenesTransitionSetupData*, LevelCompletionResults*>*;

namespace CustomCampaigns::StandardLevel {
    namespace {
        struct Running {
            CampaignFlowCoordinator* flow = nullptr;
            MissionDataSO* data = nullptr;
            bool submissionDisabled = false;
        };
        std::optional<Running> s_Running;

        struct Result {
            MissionObjective* objective;
            bool cleared;
            int value;
        };
        std::vector<Result> s_Results;
        bool s_ResultsTaken = false;
        std::vector<UnityW<MissionObjectiveChecker>> s_Checkers;

        bool s_LeaderboardShown = false;

        template <class F>
        void Guard(char const* what, F&& fn) {
            try {
                fn();
            } catch (std::exception const& e) {
                logger.error("standard level: {} threw: {}", what, e.what());
            } catch (...) {
                logger.error("standard level: {} threw", what);
            }
        }

        template <class T>
        T* FindLive() {
            for (auto object : Resources::FindObjectsOfTypeAll<T*>())
                if (object && object->get_isActiveAndEnabled())
                    return object;
            return nullptr;
        }

        // Same rules as the PC mod, plus walls that only have full height ones, which a leaderboard can't tell apart
        // from a normal play
        std::string SubmissionBlocker(Modifiers const& modifiers) {
            if (modifiers.songSpeed != 0 || std::abs(modifiers.speedMul - 1.0f) > 0.001f)
                return "non-default song speed";
            if (modifiers.fastNotes)
                return "fast notes";
            if (modifiers.enabledObstacleType == 1)
                return "full height walls only";
            return "";
        }

        Mission* MissionFor(MissionNode* node) {
            if (!node || !Map::IsActive())
                return nullptr;
            int index = Map::MissionIndex(node);
            auto campaign = Map::ActiveCampaign();
            if (index < 0 || !campaign || index >= (int) campaign->missions.size())
                return nullptr;
            return &campaign->missions[index];
        }

        CampaignFlowCoordinator* Flow() {
            auto flows = Resources::FindObjectsOfTypeAll<CampaignFlowCoordinator*>();
            return flows.size() ? flows[0] : nullptr;
        }

        PlatformLeaderboardViewController* Leaderboard() {
            for (auto solo : Resources::FindObjectsOfTypeAll<SoloFreePlayFlowCoordinator*>())
                if (solo && solo->_platformLeaderboardViewController)
                    return solo->_platformLeaderboardViewController.unsafe_ptr();
            auto all = Resources::FindObjectsOfTypeAll<PlatformLeaderboardViewController*>();
            return all.size() ? all[0] : nullptr;
        }

        void HideLeaderboard(CampaignFlowCoordinator* flow, bool animate) {
            if (!s_LeaderboardShown)
                return;
            s_LeaderboardShown = false;
            if (flow && flow->get_isActivated())
                flow->SetRightScreenViewController(nullptr, animate ? HMUI::ViewController::AnimationType::Out : HMUI::ViewController::AnimationType::None);
        }

        // ---- In the level -----------------------------------------------------------------------------------------

        template <class T>
        T* AddChecker(Transform* parent, std::string const& name) {
            auto object = GameObject::New_ctor(StringW("CustomCampaignsObjective " + name));
            object->get_transform()->SetParent(parent, false);
            return object->AddComponent<T*>();
        }

        void CreatePanel(Transform* parent) {
            auto canvasObject = BSML::Lite::CreateCanvas();
            if (!canvasObject)
                return;
            canvasObject->set_name("CustomCampaignsObjectivePanel");
            if (auto canvas = canvasObject->GetComponent<Canvas*>())
                canvas->set_renderMode(RenderMode::WorldSpace);
            Transform* transform = canvasObject->get_transform();
            transform->SetParent(parent, false);
            transform->set_position(Vector3(0, 0.3f, 2.6f));
            transform->set_rotation(Quaternion::Euler(40, 0, 0));
            transform->set_localScale(Vector3(0.01f, 0.01f, 0.01f));

            auto text = BSML::Lite::CreateText(transform, "", TMPro::FontStyles::Normal, 6.0f, {0, 0}, {170, 60});
            text->set_alignment(TMPro::TextAlignmentOptions::Top);
            text->set_richText(true);

            auto panel = canvasObject->AddComponent<CustomCampaigns::ObjectivePanel*>();
            panel->text = text;
            panel->timer = 0;

            std::function<void(Transform*)> setLayer = [&setLayer](Transform* t) {
                t->get_gameObject()->set_layer(5);
                for (int i = 0; i < t->get_childCount(); i++)
                    setLayer(t->GetChild(i));
            };
            setLayer(transform);
        }

        void SetUpObjectives(ScoreController* scoreController) {
            s_Checkers.clear();
            s_Results.clear();
            s_ResultsTaken = false;
            auto data = s_Running->data;
            if (!data || !data->_missionObjectives)
                return;

            Transform* root = GameObject::New_ctor(StringW("CustomCampaignsObjectives"))->get_transform();
            root->SetParent(scoreController->get_transform(), false);
            auto objects = scoreController->_beatmapObjectManager;
            UnityW<ComboController> combo = FindLive<ComboController>();
            UnityW<SaberActivityCounter> sabers = FindLive<SaberActivityCounter>();

            for (auto objective : data->_missionObjectives) {
                if (!objective || !objective->_type)
                    continue;
                auto type = objective->_type;
                std::string name = type->_objectiveName ? static_cast<std::string>(type->_objectiveName) : "";
                MissionObjectiveChecker* checker = nullptr;

                if (int kind = Objectives::KindForObjectiveName(name); kind >= 0) {
                    auto custom = AddChecker<CustomCampaigns::ObjectiveChecker>(root, name);
                    custom->kind = kind;
                    checker = custom;
                } else if (name == "OBJECTIVE_MISS") {
                    auto miss = AddChecker<MissMissionObjectiveChecker>(root, name);
                    miss->_beatmapObjectManager = objects;
                    checker = miss;
                } else if (name == "OBJECTIVE_BAD_CUTS") {
                    auto bad = AddChecker<BadCutsMissionObjectiveChecker>(root, name);
                    bad->_beatmapObjectManager = objects;
                    checker = bad;
                } else if (name == "OBJECTIVE_SCORE") {
                    auto score = AddChecker<ScoreMissionObjectiveChecker>(root, name);
                    score->_scoreController = scoreController->i___GlobalNamespace__IScoreController();
                    checker = score;
                } else if (name == "OBJECTIVE_COMBO" && combo) {
                    auto comboChecker = AddChecker<ComboMissionObjectiveChecker>(root, name);
                    comboChecker->_comboController = combo;
                    checker = comboChecker;
                } else if (name == "OBJECTIVE_FULL_COMBO" && combo) {
                    auto fullCombo = AddChecker<FullComboMissionObjectiveChecker>(root, name);
                    fullCombo->_comboController = combo;
                    checker = fullCombo;
                } else if (name == "OBJECTIVE_HANDS_MOVEMENT" && sabers) {
                    auto hands = AddChecker<HandsMovementMissionObjectiveChecker>(root, name);
                    hands->_saberActivityCounter = sabers;
                    checker = hands;
                }

                if (!checker) {
                    logger.warn("standard level: no checker for objective {}", name);
                    continue;
                }
                checker->_missionObjectiveType = type;
                checker->SetCheckedMissionObjective(objective);
                s_Checkers.push_back(checker);
            }
            logger.info("standard level: checking {} objectives", s_Checkers.size());
            if (!s_Checkers.empty())
                Guard("objective panel", [scoreController]() { CreatePanel(scoreController->get_transform()); });
        }

        void TakeResults() {
            if (s_ResultsTaken)
                return;
            s_ResultsTaken = true;
            s_Results.clear();
            for (auto checker : s_Checkers) {
                if (!checker || !checker->_missionObjective)
                    continue;
                checker->_disableChecking = true;
                auto status = checker->get_status();
                bool cleared = status == Status::Cleared || status == Status::NotFailedYet;
                s_Results.push_back({checker->_missionObjective, cleared, checker->get_checkedValue()});
            }
        }

        // ---- Back in the menu -------------------------------------------------------------------------------------

        void Finished(LevelCompletionResults* results) {
            if (!s_Running)
                return;
            if (results && results->levelEndAction == LevelEndAction::Restart)
                return;  // the game restarts the level itself
            auto running = *s_Running;
            s_Running.reset();
            s_Checkers.clear();
            if (running.submissionDisabled)
                MetaCore::Game::SetScoreSubmission(MOD_ID, true);
            if (!running.flow || !results)
                return;

            std::vector<MissionObjectiveResult*> objectiveResults;
            if (s_ResultsTaken) {
                for (auto& result : s_Results)
                    objectiveResults.push_back(MissionObjectiveResult::New_ctor(result.objective, result.cleared, result.value));
            } else if (running.data && running.data->_missionObjectives) {
                for (auto objective : running.data->_missionObjectives)
                    if (objective)
                        objectiveResults.push_back(MissionObjectiveResult::New_ctor(objective, false, 0));
            }
            ArrayW<MissionObjectiveResult*> array(il2cpp_array_size_t(objectiveResults.size()));
            for (size_t i = 0; i < objectiveResults.size(); i++)
                array[i] = objectiveResults[i];
            s_Results.clear();

            auto completion = MissionCompletionResults::New_ctor(results, array);
            running.flow->HandleMissionLevelSceneDidFinish(nullptr, completion);

            if (auto nav = running.flow->_missionSelectionNavigationController)
                MissionSelected(nav->get_selectedMissionNode().unsafe_ptr());
        }
    }

    bool TryStart(CampaignFlowCoordinator* flow, System::Action* beforeSceneSwitch) {
        if (!flow || !Map::IsActive() || !flow->_missionSelectionNavigationController)
            return false;
        auto node = flow->_missionSelectionNavigationController->get_selectedMissionNode().unsafe_ptr();
        auto mission = MissionFor(node);
        if (!mission || !mission->allowStandardLevel)
            return false;
        auto data = node->get_missionData().unsafe_ptr();
        if (!data || !flow->_menuTransitionsHelper || !flow->_beatmapLevelsModel)
            return false;

        auto key = data->get_beatmapKey();
        auto level = flow->_beatmapLevelsModel->GetBeatmapLevel(key.levelId, true);
        if (!level) {
            logger.warn("standard level: {} isn't loaded, playing it as a mission", static_cast<std::string>(key.levelId));
            return false;
        }

        UnityW<GameplaySetupViewController> setup = flow->_gameplaySetupViewController;
        PlayerSpecificSettings* player = setup ? setup->get_playerSettings() : nullptr;
        if (!player)
            player = PlayerSpecificSettings::New_ctor();
        ColorScheme* colors = nullptr;
        bool lightshowColors = false;
        OverrideEnvironmentSettings* environment = nullptr;
        if (setup) {
            if (auto schemes = setup->get_colorSchemesSettings()) {
                colors = schemes->GetOverrideColorScheme();
                lightshowColors = schemes->ShouldOverrideLightshowColors();
            }
            environment = setup->get_environmentOverrideSettings();
        }

        auto blocker = SubmissionBlocker(mission->modifiers);
        if (!blocker.empty()) {
            MetaCore::Game::SetScoreSubmission(MOD_ID, false);
            logger.info("standard level: score submission off for this mission ({})", blocker);
        }
        s_Running = Running{flow, data, !blocker.empty()};
        s_Results.clear();
        s_ResultsTaken = false;

        auto finished = custom_types::MakeDelegate<LevelDelegate>(
            std::function<void(StandardLevelScenesTransitionSetupData*, LevelCompletionResults*)>([](auto, LevelCompletionResults* results) {
                Guard("finishing", [results]() { Finished(results); });
            })
        );
        auto restarted = custom_types::MakeDelegate<LevelDelegate>(
            std::function<void(StandardLevelScenesTransitionSetupData*, LevelCompletionResults*)>([](auto, auto) {
                s_Results.clear();
                s_ResultsTaken = false;
            })
        );
        auto information = GameplayAdditionalInformation::New_ctor(
            StringW("Menu"), false, false, PlaymodeOptions::Default, StringW(""), false, StringW(""), false
        );

        try {
            logger.info("standard level: starting {} as a normal level", mission->name);
            flow->_menuTransitionsHelper->StartStandardLevel(
                GameMode::Solo, by_ref<BeatmapKey const>(key), level, environment, colors, lightshowColors, data->_gameplayModifiers, player,
                nullptr, flow->_environmentsListModel, information, beforeSceneSwitch, nullptr, finished, restarted, nullptr
            );
        } catch (std::exception const& e) {
            logger.error("standard level: starting failed: {}", e.what());
            if (s_Running && s_Running->submissionDisabled)
                MetaCore::Game::SetScoreSubmission(MOD_ID, true);
            s_Running.reset();
            return false;
        }
        return true;
    }

    void MissionSelected(MissionNode* node) {
        auto flow = Flow();
        if (!flow)
            return;
        auto mission = MissionFor(node);
        auto data = node ? node->get_missionData().unsafe_ptr() : nullptr;
        auto leaderboard = Leaderboard();
        if (!mission || !mission->allowStandardLevel || !data || !leaderboard || !Downloader::FindLevel(*mission)) {
            HideLeaderboard(flow, true);
            return;
        }
        auto key = data->get_beatmapKey();
        leaderboard->SetData(by_ref<BeatmapKey const>(key));
        if (!s_LeaderboardShown || flow->_rightScreenViewController.unsafe_ptr() != leaderboard) {
            flow->SetRightScreenViewController(leaderboard, HMUI::ViewController::AnimationType::In);
            s_LeaderboardShown = true;
        }
    }

    void Closing() {
        HideLeaderboard(Flow(), false);
    }
}

using namespace CustomCampaigns::StandardLevel;

// ---- Objective panel ----------------------------------------------------------------------------------------------

void CustomCampaigns::ObjectivePanel::Update() {
    timer -= Time::get_deltaTime();
    if (timer > 0 || !text)
        return;
    timer = 0.1f;
    std::string lines;
    for (auto checker : s_Checkers) {
        if (!checker || !checker->_missionObjective)
            continue;
        auto objective = checker->_missionObjective;
        auto type = objective->_type;
        if (!type)
            continue;
        std::string name = static_cast<std::string>(type->get_objectiveNameLocalized());
        auto status = checker->get_status();
        char const* color = status == Status::Cleared ? "#7CFF8A" : status == Status::Failed ? "#FF6B6B" : "#FFFFFF";
        std::string line = fmt::format("<color={}>{}", color, name);
        if (!type->_noConditionValue) {
            auto formatter = type->_objectiveValueFormater;
            auto format = [&formatter](int value) {
                return formatter ? static_cast<std::string>(formatter->FormatValue(value)) : std::to_string(value);
            };
            bool isMin = objective->_referenceValueComparisonType == Comparison::Min;
            line += fmt::format(": {} <color=#9AA4C0>({} {})</color>", format(checker->get_checkedValue()), isMin ? "min" : "max",
                                format(objective->_referenceValue));
        }
        lines += line + "</color>\n";
    }
    text->set_text(StringW(lines));
}

// ---- Hooks --------------------------------------------------------------------------------------------------------

MAKE_HOOK_MATCH(CampaignFlowCoordinator_StartLevel, &CampaignFlowCoordinator::StartLevel, void, CampaignFlowCoordinator* self, System::Action* beforeSceneSwitch) {
    bool started = false;
    Guard("starting", [&]() { started = TryStart(self, beforeSceneSwitch); });
    if (!started)
        CampaignFlowCoordinator_StartLevel(self, beforeSceneSwitch);
}

MAKE_HOOK_MATCH(ScoreController_Start, &ScoreController::Start, void, ScoreController* self) {
    ScoreController_Start(self);
    if (s_Running)
        Guard("setting up objectives", [self]() { SetUpObjectives(self); });
}

MAKE_HOOK_MATCH(
    StandardLevelScenesTransitionSetupData_Finish, &StandardLevelScenesTransitionSetupData::Finish, void, StandardLevelScenesTransitionSetupData* self,
    LevelCompletionResults* results
) {
    if (s_Running)
        Guard("taking results", []() { TakeResults(); });
    StandardLevelScenesTransitionSetupData_Finish(self, results);
}

namespace CustomCampaigns::StandardLevel {
    void InstallHooks() {
        INSTALL_HOOK(logger, CampaignFlowCoordinator_StartLevel);
        INSTALL_HOOK(logger, ScoreController_Start);
        INSTALL_HOOK(logger, StandardLevelScenesTransitionSetupData_Finish);
    }
}
