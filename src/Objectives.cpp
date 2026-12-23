#include "Objectives.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "main.hpp"

#include "beatsaber-hook/shared/hooking.hpp"
#include "custom-types/shared/delegate.hpp"

#include "GlobalNamespace/BeatmapObjectManager.hpp"
#include "GlobalNamespace/CutScoreBuffer.hpp"
#include "GlobalNamespace/GamePause.hpp"
#include "GlobalNamespace/GoodCutScoringElement.hpp"
#include "GlobalNamespace/MissionObjective.hpp"
#include "GlobalNamespace/MissionObjectiveCheckersManager.hpp"
#include "GlobalNamespace/NoteCutInfo.hpp"
#include "GlobalNamespace/NoteData.hpp"
#include "GlobalNamespace/PlayerHeadAndObstacleInteraction.hpp"
#include "GlobalNamespace/PlayerTransforms.hpp"
#include "GlobalNamespace/RelativeScoreAndImmediateRankCounter.hpp"
#include "GlobalNamespace/Saber.hpp"
#include "GlobalNamespace/SaberManager.hpp"
#include "GlobalNamespace/ScoreController.hpp"
#include "GlobalNamespace/ScoreModel.hpp"
#include "System/Action.hpp"
#include "System/Action_1.hpp"
#include "System/Collections/Generic/List_1.hpp"
#include "UnityEngine/Bounds.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/HideFlags.hpp"
#include "UnityEngine/Resources.hpp"
#include "UnityEngine/ScriptableObject.hpp"
#include "UnityEngine/Time.hpp"
#include "UnityEngine/Transform.hpp"
#include "UnityEngine/Vector3.hpp"

DEFINE_TYPE(CustomCampaigns, ObjectiveChecker);

using namespace GlobalNamespace;
using namespace UnityEngine;
using Status = MissionObjectiveChecker::Status;
using Comparison = MissionObjective::ReferenceValueComparisonType;

namespace CustomCampaigns::Objectives {
    namespace {
        struct Info {
            char const* type;  // campaign requirement type
            char const* name;  // objective name, the same as the PC mod's so results line up
            int format;        // 0 plain number, 1 percentage (value / 100), 2 milliseconds
        };

        Info const s_Infos[] = {
            {"accuracy", "Accuracy", 1},           {"maintainAccuracy", "Maintain Acc", 1}, {"perfectCuts", "Perfect Cuts", 0},
            {"spins", "Spins", 0},                 {"bombsHit", "Bombs", 0},                {"headInWall", "Head In Wall", 2},
            {"saberInWall", "Saber In Wall", 2},   {"wallHeadbutts", "Wall Headbutts", 0},
        };
        constexpr int s_InfoCount = sizeof(s_Infos) / sizeof(s_Infos[0]);

        int KindForName(std::string const& name) {
            for (int i = 0; i < s_InfoCount; i++)
                if (name == s_Infos[i].name)
                    return i;
            return -1;
        }

        // Formatters made here, by format; FormatValue is hooked for these
        std::unordered_map<ObjectiveValueFormatterSO*, int> s_Formats;
        ObjectiveValueFormatterSO* s_Formatters[3] = {};

        ObjectiveValueFormatterSO* Formatter(int format) {
            auto& formatter = s_Formatters[format];
            if (!formatter) {
                formatter = ScriptableObject::CreateInstance<ObjectiveValueFormatterSO*>();
                formatter->set_hideFlags(HideFlags::DontUnloadUnusedAsset);
                s_Formats[formatter] = format;
            }
            return formatter;
        }

        // ---- Level state ------------------------------------------------------------------------------------------

        bool s_Paused = false;
        std::vector<CustomCampaigns::ObjectiveChecker*> s_Live;

        struct State {
            UnityW<ScoreController> scoreController;
            UnityW<RelativeScoreAndImmediateRankCounter> relativeScore;
            UnityW<PlayerHeadAndObstacleInteraction> headInteraction;
            UnityW<Transform> head;
            UnityW<SaberManager> sabers;
            BeatmapObjectManager* objects = nullptr;
            bool resolved = false;
            int resolveTries = 0;

            System::Action* relativeScoreDelegate = nullptr;
            System::Action_1<ScoringElement*>* scoringDelegate = nullptr;
            System::Action_1<UnityW<ObstacleController>>* headDelegate = nullptr;

            float time = 0;  // seconds in walls
            int turns = 0;   // spins: segments turned in one direction
            bool clockwise = false;
            int lastSegment = 3;
            std::unordered_set<void*> walls;  // headbutted walls
        };
        std::unordered_map<CustomCampaigns::ObjectiveChecker*, State> s_States;

        template <class T>
        T* FindLive() {
            for (auto object : Resources::FindObjectsOfTypeAll<T*>())
                if (object && object->get_isActiveAndEnabled())
                    return object;
            return nullptr;
        }

        template <class F>
        void Guard(char const* what, F&& fn) {
            try {
                fn();
            } catch (std::exception const& e) {
                logger.error("objectives: {} threw: {}", what, e.what());
            } catch (...) {
                logger.error("objectives: {} threw", what);
            }
        }

        // Ray / box test in the box's space, like Unity's Bounds.IntersectRay
        bool RayHitsBox(Vector3 origin, Vector3 direction, Vector3 center, Vector3 extents, float& distance) {
            float o[3] = {origin.x, origin.y, origin.z};
            float d[3] = {direction.x, direction.y, direction.z};
            float lo[3] = {center.x - extents.x, center.y - extents.y, center.z - extents.z};
            float hi[3] = {center.x + extents.x, center.y + extents.y, center.z + extents.z};
            float tMin = -INFINITY, tMax = INFINITY;
            for (int i = 0; i < 3; i++) {
                if (std::abs(d[i]) < 1e-6f) {
                    if (o[i] < lo[i] || o[i] > hi[i])
                        return false;
                    continue;
                }
                float t1 = (lo[i] - o[i]) / d[i];
                float t2 = (hi[i] - o[i]) / d[i];
                if (t1 > t2)
                    std::swap(t1, t2);
                tMin = std::max(tMin, t1);
                tMax = std::min(tMax, t2);
                if (tMin > tMax)
                    return false;
            }
            if (tMax < 0)
                return false;
            distance = tMin;
            return true;
        }

        bool SaberInObstacle(Saber* saber, ObstacleController* obstacle) {
            auto transform = obstacle->get_transform();
            auto bottom = transform->InverseTransformPoint(saber->get_saberBladeBottomPos());
            auto top = transform->InverseTransformPoint(saber->get_saberBladeTopPos());
            Vector3 delta(top.x - bottom.x, top.y - bottom.y, top.z - bottom.z);
            float length = std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
            if (length < 1e-6f)
                return false;
            Vector3 direction(delta.x / length, delta.y / length, delta.z / length);
            auto bounds = obstacle->get_bounds();
            float distance = 0;
            return RayHitsBox(bottom, direction, bounds.m_Center, bounds.m_Extents, distance) && distance <= length;
        }
    }

    int KindForType(std::string const& type) {
        for (int i = 0; i < s_InfoCount; i++)
            if (type == s_Infos[i].type)
                return i;
        return -1;
    }

    int KindForObjectiveName(std::string const& name) {
        return KindForName(name);
    }

    MissionObjectiveTypeSO* CreateType(std::string const& type) {
        int kind = KindForType(type);
        if (kind < 0)
            return nullptr;
        auto so = ScriptableObject::CreateInstance<MissionObjectiveTypeSO*>();
        so->set_hideFlags(HideFlags::DontUnloadUnusedAsset);
        so->_objectiveName = s_Infos[kind].name;
        so->_noConditionValue = false;
        so->_objectiveValueFormater = Formatter(s_Infos[kind].format);
        return so;
    }

    ObjectiveValueFormatterSO* PlainFormatter() {
        return Formatter(0);
    }

    // Adds a checker for every custom objective of the level, and points base objectives made by this mod at the
    // game's own checkers, before the manager pairs objectives with checkers
    static void Inject(MissionObjectiveCheckersManager* manager) {
        auto initData = manager->_initData;
        if (!initData || !initData->missionObjectives)
            return;

        std::vector<UnityW<MissionObjectiveChecker>> checkers;
        if (auto existing = manager->_missionObjectiveCheckers)
            for (auto checker : existing)
                checkers.push_back(checker);
        size_t baseCount = checkers.size();
        bool added = false;

        for (auto objective : initData->missionObjectives) {
            if (!objective)
                continue;
            auto type = objective->_type;
            if (!type)
                continue;
            std::string name = type->_objectiveName ? static_cast<std::string>(type->_objectiveName) : "";
            int kind = KindForName(name);

            if (kind < 0) {
                bool paired = false;
                for (size_t i = 0; i < baseCount && !paired; i++)
                    paired = checkers[i] && checkers[i]->_missionObjectiveType.unsafe_ptr() == type.unsafe_ptr();
                if (paired)
                    continue;
                for (size_t i = 0; i < baseCount; i++) {
                    if (!checkers[i])
                        continue;
                    UnityW<MissionObjectiveTypeSO> checkerType = checkers[i]->_missionObjectiveType;
                    if (checkerType && checkerType->_objectiveName && static_cast<std::string>(checkerType->_objectiveName) == name) {
                        objective->_type = checkerType;
                        break;
                    }
                }
                continue;
            }

            auto object = GameObject::New_ctor(StringW("CustomCampaignsObjective " + name));
            object->get_transform()->SetParent(manager->get_transform(), false);
            auto checker = object->AddComponent<CustomCampaigns::ObjectiveChecker*>();
            checker->kind = kind;
            checker->_missionObjectiveType = type;
            checkers.push_back(checker);
            added = true;
            logger.info("objectives: added a checker for {}", name);
        }

        if (!added)
            return;
        ArrayW<UnityW<MissionObjectiveChecker>> array(il2cpp_array_size_t(checkers.size()));
        for (size_t i = 0; i < checkers.size(); i++)
            array[i] = checkers[i];
        manager->_missionObjectiveCheckers = array;
    }
}

using namespace CustomCampaigns::Objectives;

// ---- Checker ------------------------------------------------------------------------------------------------------

void CustomCampaigns::ObjectiveChecker::Init() {
    auto& state = s_States[this];
    state = State();
    if (std::find(s_Live.begin(), s_Live.end(), this) == s_Live.end())
        s_Live.push_back(this);

    auto comparison = _missionObjective ? _missionObjective->_referenceValueComparisonType : Comparison::Min;
    switch (kind) {
        case Accuracy:
            set_checkedValue(comparison == Comparison::Min ? 10000 : 0);
            set_status(Status::NotClearedYet);
            break;
        case MaintainAccuracy:
            set_checkedValue(comparison == Comparison::Min ? 10000 : 0);
            set_status(Status::NotFailedYet);
            break;
        default:
            set_status(comparison == Comparison::Min || comparison == Comparison::Equal ? Status::NotClearedYet : Status::NotFailedYet);
            break;
    }
    Guard("resolving", [this]() { Resolve(); });
}

void CustomCampaigns::ObjectiveChecker::Resolve() {
    auto it = s_States.find(this);
    if (it == s_States.end() || it->second.resolved || it->second.resolveTries > 600)
        return;
    auto& state = it->second;
    state.resolveTries++;

    if (!state.scoreController)
        state.scoreController = FindLive<ScoreController>();
    if (!state.scoreController)
        return;
    auto scoreController = state.scoreController.ptr();

    switch (kind) {
        case Accuracy:
        case MaintainAccuracy: {
            if (!state.relativeScore)
                state.relativeScore = FindLive<RelativeScoreAndImmediateRankCounter>();
            if (!state.relativeScore)
                return;
            state.relativeScoreDelegate = custom_types::MakeDelegate<System::Action*>(std::function<void()>([this]() {
                Guard("accuracy", [this]() { OnRelativeScore(); });
            }));
            state.relativeScore->add_relativeScoreOrImmediateRankDidChangeEvent(state.relativeScoreDelegate);
            break;
        }
        case PerfectCuts:
            state.scoringDelegate = custom_types::MakeDelegate<System::Action_1<ScoringElement*>*>(
                std::function<void(ScoringElement*)>([this](ScoringElement* element) {
                    Guard("perfect cuts", [this, element]() { OnScoringFinished(element); });
                })
            );
            scoreController->add_scoringForNoteFinishedEvent(state.scoringDelegate);
            break;
        case HeadInWall:
        case WallHeadbutts:
            state.headInteraction = scoreController->_playerHeadAndObstacleInteraction;
            if (!state.headInteraction)
                return;
            if (kind == WallHeadbutts) {
                state.headDelegate = custom_types::MakeDelegate<System::Action_1<UnityW<ObstacleController>>*>(
                    std::function<void(UnityW<ObstacleController>)>([this](UnityW<ObstacleController> obstacle) {
                        ObstacleController* entered = obstacle.unsafe_ptr();
                        Guard("wall headbutts", [this, entered]() { OnHeadEnteredObstacle(entered); });
                    })
                );
                state.headInteraction->add_headDidEnterObstacleEvent(state.headDelegate);
            }
            break;
        case Spins: {
            UnityW<PlayerHeadAndObstacleInteraction> interaction = scoreController->_playerHeadAndObstacleInteraction;
            UnityW<PlayerTransforms> transforms;
            if (interaction)
                transforms = interaction->_playerTransforms;
            if (!transforms)
                transforms = FindLive<PlayerTransforms>();
            if (!transforms || !transforms->_headTransform)
                return;
            state.head = transforms->_headTransform;
            break;
        }
        case SaberInWall:
            state.objects = scoreController->_beatmapObjectManager;
            if (!state.sabers)
                state.sabers = FindLive<SaberManager>();
            if (!state.objects || !state.sabers)
                return;
            break;
        default:
            break;
    }
    state.resolved = true;
    logger.info("objectives: checker {} ready", kind);
}

void CustomCampaigns::ObjectiveChecker::SetValue(int value) {
    if (get_checkedValue() != value)
        set_checkedValue(value);
}

void CustomCampaigns::ObjectiveChecker::OnRelativeScore() {
    auto it = s_States.find(this);
    if (it == s_States.end() || !it->second.relativeScore || _disableChecking || !_missionObjective)
        return;
    SetValue((int) std::round(it->second.relativeScore->get_relativeScore() * 10000.0f));
    UpdateAccuracyStatus();
}

void CustomCampaigns::ObjectiveChecker::UpdateAccuracyStatus() {
    auto comparison = _missionObjective->_referenceValueComparisonType;
    int reference = _missionObjective->_referenceValue;
    int value = get_checkedValue();
    if (kind == Accuracy) {
        if (comparison == Comparison::Min)
            set_status(value >= reference ? Status::Cleared : Status::NotClearedYet);
        else if (comparison == Comparison::Max)
            set_status(value <= reference ? Status::Cleared : Status::None);
    } else {
        if ((comparison == Comparison::Min && value < reference) || (comparison == Comparison::Max && value > reference))
            set_status(Status::Failed);
    }
}

void CustomCampaigns::ObjectiveChecker::OnScoringFinished(ScoringElement* element) {
    if (_disableChecking || !_missionObjective || !element)
        return;
    auto good = i2c::try_cast<GoodCutScoringElement*>(element);
    if (!good || !good->_cutScoreBuffer)
        return;
    auto buffer = good->_cutScoreBuffer;
    auto definition = buffer->get_noteScoreDefinition();
    if (!definition || definition->maxCenterDistanceCutScore <= 0)
        return;
    if (buffer->get_cutScore() != buffer->get_maxPossibleCutScore())
        return;
    SetValue(get_checkedValue() + 1);
    CheckAndUpdateStatus();
}

void CustomCampaigns::ObjectiveChecker::OnHeadEnteredObstacle(ObstacleController* obstacle) {
    auto it = s_States.find(this);
    if (it == s_States.end() || _disableChecking || !_missionObjective || !obstacle)
        return;
    void* key = obstacle->get_obstacleData();
    if (!key)
        key = obstacle;
    if (!it->second.walls.insert(key).second)
        return;
    SetValue(get_checkedValue() + 1);
    CheckAndUpdateStatus();
}

void CustomCampaigns::ObjectiveChecker::OnNoteCut(NoteController* note) {
    if (kind != BombsHit || _disableChecking || !_missionObjective || !note)
        return;
    auto data = note->get_noteData();
    if (!data || data->get_colorType() != ColorType::None)
        return;
    SetValue(get_checkedValue() + 1);
    CheckAndUpdateStatus();
}

void CustomCampaigns::ObjectiveChecker::Update() {
    auto it = s_States.find(this);
    if (it == s_States.end())
        return;
    if (!it->second.resolved) {
        Guard("resolving", [this]() { Resolve(); });
        return;
    }
    if (_disableChecking || !_missionObjective)
        return;
    if (kind == Spins)
        Guard("spins", [this]() { UpdateSpins(); });
    else if (kind == SaberInWall)
        Guard("saber in wall", [this]() { UpdateSaberInWall(); });
}

void CustomCampaigns::ObjectiveChecker::LateUpdate() {
    if (kind != HeadInWall || _disableChecking || !_missionObjective || s_Paused)
        return;
    auto it = s_States.find(this);
    if (it == s_States.end() || !it->second.resolved || !it->second.headInteraction)
        return;
    auto& state = it->second;
    if (!state.headInteraction->get_playerHeadIsInObstacle())
        return;
    state.time += Time::get_deltaTime();
    SetValue((int) std::round(state.time * 1000.0f));
    CheckAndUpdateStatus();
}

void CustomCampaigns::ObjectiveChecker::UpdateSpins() {
    constexpr int segments = 6, segmentSize = 360 / segments, needed = 5;
    auto& state = s_States[this];
    if (!state.head)
        return;
    if (s_Paused) {
        state.turns = 0;
        return;
    }
    float rotation = state.head->get_localEulerAngles().y - segmentSize / 2;
    if (rotation < 0)
        rotation += 360;
    int segment = std::clamp((int) (rotation / segmentSize), 0, segments - 1);
    auto wrap = [](int s) { return s < 0 ? s + segments : s < segments ? s : s - segments; };
    auto turn = [&](bool clockwise) {
        if (state.clockwise == clockwise)
            state.turns++;
        else
            state.turns = 0;
        state.clockwise = clockwise;
    };
    if (segment == wrap(state.lastSegment + 1))
        turn(false);
    if (segment == wrap(state.lastSegment - 1))
        turn(true);
    state.lastSegment = segment;
    if (state.turns == needed) {
        state.turns -= needed;
        SetValue(get_checkedValue() + 1);
        CheckAndUpdateStatus();
    }
}

void CustomCampaigns::ObjectiveChecker::UpdateSaberInWall() {
    auto& state = s_States[this];
    if (s_Paused || !state.sabers || !state.objects)
        return;
    auto obstacles = state.objects->get_activeObstacleControllers();
    if (!obstacles)
        return;
    Saber* sabers[2] = {state.sabers->get_leftSaber().unsafe_ptr(), state.sabers->get_rightSaber().unsafe_ptr()};
    bool changed = false;
    for (auto saber : sabers) {
        if (!saber || !saber->get_isActiveAndEnabled())
            continue;
        int count = obstacles->_size;
        for (int i = 0; i < count; i++) {
            auto obstacle = obstacles->_items[i];
            if (!obstacle || !SaberInObstacle(saber, obstacle.unsafe_ptr()))
                continue;
            state.time += Time::get_deltaTime();
            changed = true;
            break;
        }
    }
    if (!changed)
        return;
    SetValue((int) std::round(state.time * 1000.0f));
    CheckAndUpdateStatus();
}

void CustomCampaigns::ObjectiveChecker::OnDestroy() {
    s_Live.erase(std::remove(s_Live.begin(), s_Live.end(), this), s_Live.end());
    auto it = s_States.find(this);
    if (it == s_States.end())
        return;
    auto& state = it->second;
    Guard("unsubscribing", [&state]() {
        if (state.relativeScoreDelegate && state.relativeScore)
            state.relativeScore->remove_relativeScoreOrImmediateRankDidChangeEvent(state.relativeScoreDelegate);
        if (state.scoringDelegate && state.scoreController)
            state.scoreController->remove_scoringForNoteFinishedEvent(state.scoringDelegate);
        if (state.headDelegate && state.headInteraction)
            state.headInteraction->remove_headDidEnterObstacleEvent(state.headDelegate);
    });
    s_States.erase(it);
}

// ---- Hooks --------------------------------------------------------------------------------------------------------

MAKE_HOOK_MATCH(MissionObjectiveCheckersManager_Start, &MissionObjectiveCheckersManager::Start, void, MissionObjectiveCheckersManager* self) {
    s_Paused = false;
    Guard("adding checkers", [self]() { Inject(self); });
    MissionObjectiveCheckersManager_Start(self);
}

MAKE_HOOK_MATCH(ObjectiveValueFormatterSO_FormatValue, &ObjectiveValueFormatterSO::FormatValue, StringW, ObjectiveValueFormatterSO* self, int value) {
    if (auto it = s_Formats.find(self); it != s_Formats.end()) {
        if (it->second == 1)
            return StringW(fmt::format("{:.4g}%", value / 100.0));
        if (it->second == 2)
            return StringW(fmt::format("{} ms", value));
    }
    return ObjectiveValueFormatterSO_FormatValue(self, value);
}

MAKE_HOOK_MATCH(GamePause_Pause, &GamePause::Pause, void, GamePause* self) {
    s_Paused = true;
    GamePause_Pause(self);
}

MAKE_HOOK_MATCH(GamePause_Resume, &GamePause::Resume, void, GamePause* self) {
    s_Paused = false;
    GamePause_Resume(self);
}

MAKE_HOOK_MATCH(
    ScoreController_HandleNoteWasCut, &ScoreController::HandleNoteWasCut, void, ScoreController* self, NoteController* noteController,
    by_ref<NoteCutInfo const> noteCutInfo
) {
    if (!s_Live.empty()) {
        auto live = s_Live;
        for (auto checker : live)
            Guard("bombs", [checker, noteController]() { checker->OnNoteCut(noteController); });
    }
    ScoreController_HandleNoteWasCut(self, noteController, noteCutInfo);
}

namespace CustomCampaigns::Objectives {
    void InstallHooks() {
        INSTALL_HOOK(logger, MissionObjectiveCheckersManager_Start);
        INSTALL_HOOK(logger, ObjectiveValueFormatterSO_FormatValue);
        INSTALL_HOOK(logger, GamePause_Pause);
        INSTALL_HOOK(logger, GamePause_Resume);
        INSTALL_HOOK(logger, ScoreController_HandleNoteWasCut);
    }
}
