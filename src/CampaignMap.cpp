#include "CampaignMap.hpp"

#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "Downloader.hpp"
#include "Objectives.hpp"
#include "StandardLevel.hpp"
#include "main.hpp"

#include "beatsaber-hook/shared/rapidjson.hpp"
#include "beatsaber-hook/shared/rapidjson/include/rapidjson/stringbuffer.h"
#include "beatsaber-hook/shared/rapidjson/include/rapidjson/writer.h"
#include "bsml/shared/BSML-Lite/Creation/Image.hpp"
#include "bsml/shared/Helpers/getters.hpp"
#include "songcore/shared/SongCore.hpp"
#include "songcore/shared/SongLoader/CustomBeatmapLevel.hpp"

#include "GlobalNamespace/BeatmapCharacteristic.hpp"
#include "GlobalNamespace/BeatmapCharacteristicExtensions.hpp"
#include "GlobalNamespace/BeatmapDifficulty.hpp"
#include "GlobalNamespace/CampaignFlowCoordinator.hpp"
#include "GlobalNamespace/CampaignProgressModel.hpp"
#include "GlobalNamespace/ColorSO.hpp"
#include "GlobalNamespace/LightIdColorPair.hpp"
#include "GlobalNamespace/MainFlowCoordinator.hpp"
#include "GlobalNamespace/MenuLightsPresetSO.hpp"
#include "GlobalNamespace/MissionConnectionsGenerator.hpp"
#include "GlobalNamespace/MissionLevelDetailViewController.hpp"
#include "GlobalNamespace/MissionMapAnimationController.hpp"
#include "GlobalNamespace/MissionNodeSelectionManager.hpp"
#include "GlobalNamespace/MissionNodeVisualController.hpp"
#include "GlobalNamespace/MissionNodesManager.hpp"
#include "GlobalNamespace/MissionObjective.hpp"
#include "GlobalNamespace/MissionObjectiveTypeSO.hpp"
#include "GlobalNamespace/MissionSelectionMapViewController.hpp"
#include "GlobalNamespace/MissionSelectionNavigationController.hpp"
#include "GlobalNamespace/MissionStage.hpp"
#include "GlobalNamespace/MissionStagesManager.hpp"
#include "GlobalNamespace/MissionToggle.hpp"
#include "GlobalNamespace/PlayerData.hpp"
#include "GlobalNamespace/PlayerDataModel.hpp"
#include "GlobalNamespace/PlayerMissionStatsData.hpp"
#include "GlobalNamespace/SimpleColorSO.hpp"
#include "HMUI/ScrollView.hpp"
#include "HMUI/ScrollViewItemsVisibilityController.hpp"
#include "HMUI/ViewController.hpp"
#include "System/Collections/Generic/HashSet_1.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/HideFlags.hpp"
#include "UnityEngine/Object.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/Resources.hpp"
#include "UnityEngine/ScriptableObject.hpp"
#include "UnityEngine/Sprite.hpp"
#include "UnityEngine/Transform.hpp"
#include "UnityEngine/UI/Button.hpp"
#include "UnityEngine/UI/Image.hpp"
#include "UnityEngine/Vector2.hpp"
#include "UnityEngine/Vector3.hpp"

using namespace GlobalNamespace;
using namespace UnityEngine;

namespace CustomCampaigns::Map {

    namespace fs = std::filesystem;

    // Same scale the PC mod uses to turn editor coordinates into map coordinates
    static constexpr float EditorToGame = 30.0f / 111.0f;
    static constexpr float HeightOffset = 20.0f;
    static constexpr float HideOffset = 10000.0f;

    // ---- Game objects --------------------------------------------------------------------------------------------------

    struct Screens {
        CampaignFlowCoordinator* flow = nullptr;
        MissionSelectionNavigationController* navigation = nullptr;
        MissionSelectionMapViewController* mapView = nullptr;
        MissionLevelDetailViewController* detail = nullptr;
        MissionMapAnimationController* animation = nullptr;
        MissionNodeSelectionManager* selection = nullptr;
        MissionNodesManager* nodes = nullptr;
        MissionStagesManager* stages = nullptr;
        MissionConnectionsGenerator* connections = nullptr;
        HMUI::ScrollView* scroll = nullptr;
        HMUI::ScrollViewItemsVisibilityController* visibility = nullptr;
        UI::Image* background = nullptr;
        CampaignProgressModel* progress = nullptr;
    };

    static bool FindScreens(Screens& s, std::string& error) {
        auto main = BSML::Helpers::GetMainFlowCoordinator();
        if (!main) {
            error = "main menu not found";
            return false;
        }
        s.flow = main->_campaignFlowCoordinator.unsafe_ptr();
        if (!s.flow) {
            error = "the game's campaign screens weren't found";
            return false;
        }
        s.navigation = s.flow->_missionSelectionNavigationController.unsafe_ptr();
        s.progress = s.flow->_campaignProgressModel.unsafe_ptr();
        if (!s.navigation) {
            error = "mission selection screen not found";
            return false;
        }
        s.mapView = s.navigation->_missionSelectionMapViewController.unsafe_ptr();
        s.detail = s.navigation->_missionLevelDetailViewController.unsafe_ptr();
        if (!s.mapView || !s.detail) {
            error = "mission map screen not found";
            return false;
        }
        s.animation = s.mapView->_missionMapAnimationController.unsafe_ptr();
        s.selection = s.mapView->_missionNodeSelectionManager.unsafe_ptr();
        s.scroll = s.mapView->_mapScrollView.unsafe_ptr();
        s.nodes = s.animation ? s.animation->_missionNodesManager.unsafe_ptr() : nullptr;
        s.stages = s.nodes ? s.nodes->_missionStagesManager.unsafe_ptr() : nullptr;
        if (!s.animation || !s.selection || !s.scroll || !s.nodes || !s.stages) {
            error = "mission map parts not found";
            return false;
        }

        s.visibility = s.scroll->GetComponent<HMUI::ScrollViewItemsVisibilityController*>();
        for (auto generator : s.scroll->GetComponentsInChildren<MissionConnectionsGenerator*>(true)) {
            s.connections = generator;
            break;
        }
        for (auto image : s.scroll->GetComponentsInChildren<UI::Image*>(true)) {
            if (image->get_gameObject()->get_name() == "Map") {
                s.background = image;
                break;
            }
        }
        if (!s.connections) {
            error = "mission connection lines not found";
            return false;
        }
        if (!s.progress)
            s.progress = s.nodes->_missionProgressModel.unsafe_ptr();
        return true;
    }

    // ---- Base campaign state, captured once --------------------------------------------------------------------------

    struct BaseState {
        bool captured = false;
        ArrayW<UnityW<MissionNode>> nodes;
        UnityW<MissionNode> root;
        UnityW<MissionNode> finalNode;
        ArrayW<UnityW<MissionStage>> stages;
        UnityW<Sprite> background;
        float backgroundAlpha = 1;
        float mapHeight = 0;
        UnityW<MenuLightsPresetSO> lights;
    };
    static BaseState s_Base;

    struct ActiveState {
        std::shared_ptr<Campaign> campaign;
        UnityW<HMUI::FlowCoordinator> parent;
        std::vector<UnityW<MissionNode>> nodes;
        std::vector<UnityW<MissionStage>> stages;
        std::vector<UnityW<MissionDataSO>> datas;
        std::map<GameplayModifiers*, float> speeds;
        std::vector<UnityW<Sprite>> sprites;
        UnityW<MenuLightsPresetSO> lights;
    };
    static ActiveState s_Active;

    bool IsActive() {
        return s_Active.campaign != nullptr;
    }
    std::shared_ptr<Campaign> ActiveCampaign() {
        return s_Active.campaign;
    }

    int MissionIndex(MissionDataSO* data) {
        if (!data || !IsActive())
            return -1;
        for (size_t i = 0; i < s_Active.datas.size(); i++)
            if (s_Active.datas[i].unsafe_ptr() == data)
                return (int) i;
        return -1;
    }
    int MissionIndex(MissionNode* node) {
        if (!node || !IsActive())
            return -1;
        for (size_t i = 0; i < s_Active.nodes.size(); i++)
            if (s_Active.nodes[i].unsafe_ptr() == node)
                return (int) i;
        return -1;
    }
    std::optional<std::string> MissionIdFor(MissionNode* node) {
        int index = MissionIndex(node);
        if (index < 0)
            return std::nullopt;
        auto& campaign = *s_Active.campaign;
        return MissionId(campaign.missions[index], campaign.mapPositions[index]);
    }
    std::optional<float> SpeedFor(GameplayModifiers* modifiers) {
        if (!modifiers)
            return std::nullopt;
        auto it = s_Active.speeds.find(modifiers);
        if (it == s_Active.speeds.end())
            return std::nullopt;
        return it->second;
    }

    static void CaptureBase(Screens& s) {
        // The menu was rebuilt (soft restart): the old objects are gone
        if (s_Base.captured && (!s_Base.nodes || s_Base.nodes.size() == 0 || !s_Base.nodes[0]))
            s_Base = BaseState();
        if (s_Base.captured)
            return;

        // The campaign may never have been opened this session: run the setup it would have run
        if (!s.nodes->_isInitialized)
            s.nodes->Awake();

        s_Base.nodes = s.nodes->_allMissionNodes;
        s_Base.root = s.nodes->_rootMissionNode;
        s_Base.finalNode = s.nodes->_finalMissionNode;
        s_Base.stages = s.stages->_missionStages;
        if (s.background) {
            s_Base.background = s.background->get_sprite();
            s_Base.backgroundAlpha = s.background->get_color().a;
        }
        s_Base.mapHeight = s.scroll->_contentRectTransform->get_sizeDelta().y;
        s_Base.lights = s.flow->_defaultLightsPreset;
        s_Base.captured = true;
        logger.info("Base campaign: {} nodes, {} stages, map height {}", s_Base.nodes.size(), s_Base.stages.size(), s_Base.mapHeight);
    }

    // ---- Helpers -----------------------------------------------------------------------------------------------------

    static Vector3 MapPosition(float x, float y, int mapHeight) {
        return Vector3(x * EditorToGame, -s_Base.mapHeight / 2 + mapHeight * EditorToGame + HeightOffset / 2 - y * EditorToGame, 0);
    }

    static Sprite* LoadSprite(fs::path const& path) {
        std::error_code error;
        if (path.empty() || !fs::exists(path, error))
            return nullptr;
        try {
            auto sprite = BSML::Lite::FileToSprite(path.string());
            if (sprite)
                s_Active.sprites.push_back(sprite);
            return sprite;
        } catch (std::exception const& e) {
            logger.warn("Could not load picture {}: {}", path.string(), e.what());
            return nullptr;
        }
    }

    static bool ParseColor(std::string text, Color& out) {
        if (text.empty())
            return false;
        if (text[0] == '#')
            text.erase(0, 1);
        if (text.size() != 6 && text.size() != 8)
            return false;
        for (auto c : text)
            if (!isxdigit((unsigned char) c))
                return false;
        auto channel = [&](int i) { return std::stoi(text.substr(i * 2, 2), nullptr, 16) / 255.0f; };
        out = Color(channel(0), channel(1), channel(2), text.size() == 8 ? channel(3) : 1.0f);
        return true;
    }

    static std::map<std::string, MissionObjectiveTypeSO*> ObjectiveTypes() {
        std::map<std::string, MissionObjectiveTypeSO*> types;
        for (auto type : Resources::FindObjectsOfTypeAll<MissionObjectiveTypeSO*>())
            if (type && type->_objectiveName)
                types[static_cast<std::string>(type->_objectiveName)] = type;
        return types;
    }

    static std::string ObjectiveKey(std::string const& type) {
        if (type == "blocksMissed") return "OBJECTIVE_MISS";
        if (type == "score") return "OBJECTIVE_SCORE";
        if (type == "saberDistance") return "OBJECTIVE_HANDS_MOVEMENT";
        if (type == "combo") return "OBJECTIVE_COMBO";
        if (type == "fullCombo") return "OBJECTIVE_FULL_COMBO";
        if (type == "badCuts") return "OBJECTIVE_BAD_CUTS";
        return "";
    }

    static MissionDataSO* BuildMissionData(Mission& mission, std::map<std::string, MissionObjectiveTypeSO*>& types) {
        auto level = Downloader::FindLevel(mission);

        auto data = ScriptableObject::CreateInstance<MissionDataSO*>();
        data->set_hideFlags(HideFlags::DontUnloadUnusedAsset);
        data->_levelId = level ? level->levelID : StringW("custom_level_" + mission.hash);
        data->_songName = level ? level->songName : StringW(mission.name);
        data->_beatmapDifficulty = BeatmapDifficulty(mission.difficulty);

        BeatmapCharacteristic characteristic = BeatmapCharacteristic::Standard;
        if (!BeatmapCharacteristicExtensions::BeatmapCharacteristicFromSerializedName(mission.characteristic, characteristic))
            logger.warn("Mission {} uses characteristic {}, playing Standard", mission.name, mission.characteristic);
        data->_beatmapCharacteristic = characteristic;

        auto& m = mission.modifiers;
        auto modifiers = GameplayModifiers::New_ctor(
            GameplayModifiers::EnergyType(m.energyType), m.noFail, m.instaFail, m.failOnSaberClash,
            GameplayModifiers::EnabledObstacleType(m.enabledObstacleType), m.noBombs, m.fastNotes, m.strictAngles, m.disappearingArrows,
            GameplayModifiers::SongSpeed(m.songSpeed), m.noArrows, m.ghostNotes, m.proMode, m.zenMode, m.smallCubes
        );
        data->_gameplayModifiers = modifiers;
        if (m.songSpeed == 0 && m.speedMul > 0 && std::abs(m.speedMul - 1.0f) > 0.001f)
            s_Active.speeds[modifiers] = m.speedMul;

        std::vector<MissionObjective*> objectives;
        for (auto& requirement : mission.requirements) {
            auto key = ObjectiveKey(requirement.type);
            MissionObjectiveTypeSO* type = nullptr;
            if (key.empty()) {
                // Custom Campaigns' own objectives, checked by Objectives.cpp
                type = Objectives::CreateType(requirement.type);
                if (!type) {
                    logger.warn("Mission {} has an unknown objective {}, skipped", mission.name, requirement.type);
                    continue;
                }
            } else {
                if (auto it = types.find(key); it != types.end())
                    type = it->second;
                if (!type) {
                    // Paired with the game's checker by name when the level starts
                    type = ScriptableObject::CreateInstance<MissionObjectiveTypeSO*>();
                    type->set_hideFlags(HideFlags::DontUnloadUnusedAsset);
                    type->_objectiveName = key;
                    type->_noConditionValue = requirement.type == "fullCombo";
                    type->_objectiveValueFormater = Objectives::PlainFormatter();
                    types[key] = type;
                }
            }

            auto objective = MissionObjective::New_ctor(
                type, requirement.isMax ? MissionObjective::ReferenceValueComparisonType::Max : MissionObjective::ReferenceValueComparisonType::Min,
                requirement.count
            );
            objectives.push_back(objective);
        }

        ArrayW<MissionObjective*> array(il2cpp_array_size_t(objectives.size()));
        for (size_t i = 0; i < objectives.size(); i++)
            array[i] = objectives[i];
        data->_missionObjectives = array;
        data->_missionHelp = nullptr;
        return data;
    }

    // The PC mod's re-initialisation sequence for the node map
    static void ReinitialiseMap(Screens& s) {
        if (!s.selection->_missionNodes)
            s.selection->Start();
        s.selection->OnDestroy();

        if (s.progress) {
            s.progress->_missionIds = System::Collections::Generic::HashSet_1<StringW>::New_ctor();
            s.progress->_numberOfClearedMissionsDirty = true;
        }

        s.nodes->_isInitialized = false;
        s.nodes->Awake();

        // Only the custom nodes count, even if the game also picked up the hidden base nodes
        if (IsActive() && !s_Active.nodes.empty()) {
            ArrayW<UnityW<MissionNode>> nodes(il2cpp_array_size_t(s_Active.nodes.size()));
            for (size_t i = 0; i < s_Active.nodes.size(); i++)
                nodes[i] = s_Active.nodes[i];
            s.nodes->_allMissionNodes = nodes;
            if (s.progress) {
                s.progress->_missionIds = System::Collections::Generic::HashSet_1<StringW>::New_ctor();
                s.progress->_numberOfClearedMissionsDirty = true;
            }
            s.nodes->RegisterAllNodes();
        }

        s.selection->Start();
        s.connections->CreateNodeConnections();
        s.nodes->ResetAllNodes();
        s.nodes->SetupNodeConnections();
        s.scroll->OnDestroy();
        s.scroll->Awake();
        s.animation->ScrollToTopMostNotClearedMission();
        if (s.visibility)
            s.visibility->Start();
    }

    static void SetBaseNodesHidden(bool hidden) {
        if (!s_Base.nodes)
            return;
        for (auto node : s_Base.nodes) {
            if (!node)
                continue;
            auto transform = node->get_transform();
            auto position = transform->get_localPosition();
            position.y += hidden ? -HideOffset : HideOffset;
            transform->set_localPosition(position);
            node->get_gameObject()->SetActive(!hidden);
        }
    }

    static void ApplyLights(Screens& s, Campaign& campaign) {
        if (!s_Base.lights)
            return;
        try {
            auto preset = Object::Instantiate(s_Base.lights.ptr());
            auto color = ScriptableObject::CreateInstance<SimpleColorSO*>();
            color->SetColor(campaign.lightColor);
            for (auto pair : preset->_lightIdColorPairs)
                if (pair)
                    pair->baseColor = color;
            s.flow->_defaultLightsPreset = preset;
            s_Active.lights = preset;
        } catch (std::exception const& e) {
            logger.warn("Could not recolour the lights: {}", e.what());
        }
    }

    static void DestroyCustomObjects() {
        for (auto node : s_Active.nodes)
            if (node)
                Object::Destroy(node->get_gameObject());
        for (auto stage : s_Active.stages)
            if (stage)
                Object::Destroy(stage->get_gameObject());
        s_Active.nodes.clear();
        s_Active.stages.clear();
    }

    // ---- Open / close ------------------------------------------------------------------------------------------------

    bool Open(std::shared_ptr<Campaign> campaign, HMUI::FlowCoordinator* parent, std::string& error) {
        if (IsActive()) {
            error = "a campaign is already open";
            return false;
        }

        Screens s;
        if (!FindScreens(s, error))
            return false;

        auto& c = *campaign;
        if (c.missions.empty() || c.mapPositions.size() < c.missions.size()) {
            error = c.loadError.empty() ? "campaign has no playable missions" : c.loadError;
            return false;
        }
        for (auto& mission : c.missions) {
            if (!Downloader::FindLevel(mission)) {
                error = "song for \"" + mission.name + "\" isn't installed";
                return false;
            }
        }

        try {
            CaptureBase(s);
            if (!s_Base.nodes || s_Base.nodes.size() == 0 || !s_Base.stages || s_Base.stages.size() == 0) {
                error = "the game's campaign map has no nodes to copy";
                return false;
            }

            s_Active = ActiveState();
            s_Active.campaign = campaign;
            s_Active.parent = parent;

            auto nodesParent = s.nodes->_missionNodesParentObject->get_transform();
            auto nodeTemplate = s_Base.nodes[0];
            auto stageTemplate = s_Base.stages[0];

            SetBaseNodesHidden(true);

            // Unlock gates, plus one that can never open: the game expects a locked stage to always exist
            std::vector<MissionStage*> stages;
            auto addStage = [&](int clears, float x, float y) {
                auto object = Object::Instantiate(stageTemplate->get_gameObject(), nodesParent).cast<GameObject>();
                auto stage = object->GetComponent<MissionStage*>();
                stage->_minimumMissionsToUnlock = clears;
                stage->_rectTransform->set_localPosition(MapPosition(x, y, c.mapHeight));
                s_Active.stages.push_back(stage);
                stages.push_back(stage);
            };
            for (auto& gate : c.unlockGates)
                addStage(gate.clearsToPass, gate.x, gate.y);
            addStage((int) c.mapPositions.size() + 1, 0, -1000);
            std::stable_sort(stages.begin(), stages.end(), [](MissionStage* a, MissionStage* b) {
                return a->_minimumMissionsToUnlock < b->_minimumMissionsToUnlock;
            });
            ArrayW<UnityW<MissionStage>> stageArray(il2cpp_array_size_t(stages.size()));
            for (size_t i = 0; i < stages.size(); i++)
                stageArray[i] = stages[i];
            s.stages->_missionStages = stageArray;

            // Nodes
            auto types = ObjectiveTypes();
            for (size_t i = 0; i < c.missions.size(); i++) {
                auto& position = c.mapPositions[i];
                auto object = Object::Instantiate(nodeTemplate->get_gameObject(), nodesParent).cast<GameObject>();
                object->SetActive(true);
                object->set_name("CustomMissionNode" + std::to_string(i));
                auto node = object->GetComponent<MissionNode*>();

                auto data = BuildMissionData(c.missions[i], types);
                s_Active.datas.push_back(data);

                node->_missionDataSO = data;
                node->_rectTransform->set_localPosition(MapPosition(position.x, position.y, c.mapHeight));
                node->_rectTransform->set_sizeDelta(Vector2(12 * position.scale, 12 * position.scale));
                node->_letterPartName = position.letterPortion;
                node->_numberPartName = position.numberPortion;
                s_Active.nodes.push_back(node);
            }
            for (size_t i = 0; i < c.missions.size(); i++) {
                auto& children = c.mapPositions[i].childNodes;
                std::vector<MissionNode*> valid;
                for (int child : children)
                    if (child >= 0 && child < (int) s_Active.nodes.size() && child != (int) i)
                        valid.push_back(s_Active.nodes[child].unsafe_ptr());
                ArrayW<UnityW<MissionNode>> childArray(il2cpp_array_size_t(valid.size()));
                for (size_t j = 0; j < valid.size(); j++)
                    childArray[j] = valid[j];
                s_Active.nodes[i]->_childNodes = childArray;
            }
            s.nodes->_rootMissionNode = s_Active.nodes[0];

            // Node looks
            for (size_t i = 0; i < s_Active.nodes.size(); i++) {
                auto& position = c.mapPositions[i];
                auto visual = s_Active.nodes[i]->get_missionNodeVisualController();
                auto toggle = visual ? visual->_missionToggle.unsafe_ptr() : nullptr;
                if (!toggle)
                    continue;
                if (auto sprite = LoadSprite(position.nodeOutlineLocation.empty() ? fs::path() : c.path / position.nodeOutlineLocation))
                    toggle->_strokeImage->set_sprite(sprite);
                if (auto sprite = LoadSprite(position.nodeBackgroundLocation.empty() ? fs::path() : c.path / position.nodeBackgroundLocation))
                    toggle->_bgImage->set_sprite(sprite);
                Color color;
                if (ParseColor(position.nodeDefaultColor, color)) {
                    toggle->_normalColor = color;
                    toggle->_disabledColor = Color(color.r, color.g, color.b, 0.1f);
                }
                if (ParseColor(position.nodeHighlightColor, color))
                    toggle->_highlightColor = color;
                toggle->RefreshUI();
            }

            // Map size, background and lights
            s.scroll->_contentRectTransform->SetSizeWithCurrentAnchors(RectTransform::Axis::Vertical, c.mapHeight * EditorToGame + HeightOffset);
            if (s.background) {
                if (auto sprite = LoadSprite(c.BackgroundPath())) {
                    s.background->set_sprite(sprite);
                    s.background->set_color(Color(1, 1, 1, c.backgroundAlpha));
                } else {
                    s.background->set_color(Color(1, 1, 1, 0));
                }
            }
            ApplyLights(s, c);

            ReinitialiseMap(s);

            parent->PresentFlowCoordinator(s.flow, nullptr, HMUI::ViewController::AnimationDirection::Horizontal, false, false);
            s.flow->SetTitle(c.name, HMUI::ViewController::AnimationType::In);
            s.animation->ScrollToTopMostNotClearedMission();
            if (s.detail->_playButton)
                s.detail->_playButton->set_interactable(true);

            logger.info("Opened campaign {} ({} missions)", c.name, c.missions.size());
            return true;
        } catch (std::exception const& e) {
            error = std::string("couldn't build the map: ") + e.what();
            logger.error("Opening {} failed: {}", c.name, e.what());
            Close();
            return false;
        }
    }

    void Close() {
        if (!IsActive())
            return;

        try {
            StandardLevel::Closing();
        } catch (...) {
            logger.error("Taking the leaderboard off the campaign screens failed");
        }

        Screens s;
        std::string error;
        bool found = FindScreens(s, error);

        if (found && s_Active.parent && s.flow->get_isActivated())
            s_Active.parent->DismissFlowCoordinator(s.flow, HMUI::ViewController::AnimationDirection::Horizontal, nullptr, false);

        if (found && s_Base.captured) {
            try {
                s.nodes->_rootMissionNode = s_Base.root;
                s.nodes->_finalMissionNode = s_Base.finalNode;
                s.nodes->_allMissionNodes = s_Base.nodes;
                s.stages->_missionStages = s_Base.stages;
                if (s.background) {
                    s.background->set_sprite(s_Base.background.unsafe_ptr());
                    s.background->set_color(Color(1, 1, 1, s_Base.backgroundAlpha));
                }
                s.flow->_defaultLightsPreset = s_Base.lights;
                s.scroll->_contentRectTransform->SetSizeWithCurrentAnchors(RectTransform::Axis::Vertical, s_Base.mapHeight);

                DestroyCustomObjects();
                SetBaseNodesHidden(false);
                ReinitialiseMap(s);
            } catch (std::exception const& e) {
                logger.error("Restoring the base campaign failed: {}", e.what());
            }
        } else {
            DestroyCustomObjects();
        }

        for (auto data : s_Active.datas)
            if (data)
                Object::Destroy(data.ptr());
        if (s_Active.lights)
            Object::Destroy(s_Active.lights.ptr());

        logger.info("Closed campaign {}", s_Active.campaign ? s_Active.campaign->name : "");
        s_Active = ActiveState();
    }

    // ---- Songs unlocked by missions ----------------------------------------------------------------------------------

    static std::set<std::string> s_UnlockedSongs;
    static bool s_UnlockedLoaded = false;

    static fs::path UnlockFile() {
        return DataFolder() / "CampaignMapUnlocks.json";
    }

    static void LoadUnlocked() {
        if (s_UnlockedLoaded)
            return;
        s_UnlockedLoaded = true;
        std::ifstream file(UnlockFile());
        if (!file)
            return;
        std::stringstream buffer;
        buffer << file.rdbuf();
        rapidjson::Document doc;
        doc.Parse(buffer.str().c_str());
        if (doc.HasParseError() || !doc.IsArray())
            return;
        for (auto& value : doc.GetArray())
            if (value.IsString())
                s_UnlockedSongs.insert(value.GetString());
    }

    static void SaveUnlocked() {
        rapidjson::Document doc;
        doc.SetArray();
        for (auto& name : s_UnlockedSongs)
            doc.PushBack(rapidjson::Value(name.c_str(), doc.GetAllocator()), doc.GetAllocator());
        rapidjson::StringBuffer buffer;
        rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
        doc.Accept(writer);
        std::ofstream file(UnlockFile(), std::ios::trunc);
        file << buffer.GetString();
    }

    static void Unlock(std::string const& missionName) {
        // Maps lock themselves behind this SongCore requirement
        SongCore::API::Capabilities::RegisterCapability("Complete Campaign Mission - " + missionName);
        SongCore::API::Capabilities::RegisterCapability("Complete Campaign Challenge - " + missionName);
    }

    void RegisterUnlockedSongs() {
        LoadUnlocked();
        for (auto& name : s_UnlockedSongs)
            Unlock(name);
    }

    void MissionFinished(int missionIndex, bool cleared) {
        if (!cleared || !IsActive() || missionIndex < 0 || missionIndex >= (int) s_Active.campaign->missions.size())
            return;
        auto& mission = s_Active.campaign->missions[missionIndex];
        if (!mission.unlockMap)
            return;

        LoadUnlocked();
        if (s_UnlockedSongs.insert(mission.name).second) {
            Unlock(mission.name);
            SaveUnlocked();
            logger.info("Unlocked the song of mission {}", mission.name);
        }
    }
}
