#include "Campaign.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <sstream>

#include "main.hpp"
#include "zip.h"

#include "beatsaber-hook/shared/rapidjson.hpp"

namespace CustomCampaigns {

    namespace fs = std::filesystem;

    static std::vector<std::shared_ptr<Campaign>> s_Campaigns;

    fs::path CampaignsFolder() {
        fs::path path = "/sdcard/ModData/com.beatgames.beatsaber/Mods/CustomCampaigns";
        std::error_code error;
        fs::create_directories(path, error);
        return path;
    }

    fs::path DataFolder() {
        fs::path path = "/sdcard/ModData/com.beatgames.beatsaber/Mods/CustomCampaigns/.data";
        std::error_code error;
        fs::create_directories(path, error);
        return path;
    }


    using Value = rapidjson::Value;

    static std::string Str(Value const& value, char const* key, std::string fallback = "") {
        if (!value.IsObject() || !value.HasMember(key) || !value[key].IsString())
            return fallback;
        return std::string(value[key].GetString(), value[key].GetStringLength());
    }
    static bool Bool(Value const& value, char const* key, bool fallback = false) {
        if (!value.IsObject() || !value.HasMember(key))
            return fallback;
        auto& v = value[key];
        if (v.IsBool())
            return v.GetBool();
        if (v.IsNumber())
            return v.GetDouble() != 0;
        return fallback;
    }
    static double Num(Value const& value, char const* key, double fallback = 0) {
        if (!value.IsObject() || !value.HasMember(key) || !value[key].IsNumber())
            return fallback;
        return value[key].GetDouble();
    }
    // Enums are written as numbers by the editor, accept names too
    static int Enum(Value const& value, char const* key, std::vector<std::string> const& names, int fallback = 0) {
        if (!value.IsObject() || !value.HasMember(key))
            return fallback;
        auto& v = value[key];
        if (v.IsNumber())
            return (int) v.GetDouble();
        if (v.IsString()) {
            std::string text = v.GetString();
            for (size_t i = 0; i < names.size(); i++)
                if (names[i] == text)
                    return (int) i;
        }
        return fallback;
    }

    static bool ReadFile(fs::path const& path, std::string& out) {
        std::ifstream file(path, std::ios::binary);
        if (!file)
            return false;
        std::stringstream buffer;
        buffer << file.rdbuf();
        out = buffer.str();
        // Strip a UTF-8 byte order mark, the Windows editor sometimes writes one
        if (out.size() >= 3 && (unsigned char) out[0] == 0xEF && (unsigned char) out[1] == 0xBB && (unsigned char) out[2] == 0xBF)
            out.erase(0, 3);
        return true;
    }

    static std::string Lower(std::string text) {
        for (auto& c : text)
            c = (char) tolower((unsigned char) c);
        return text;
    }


    static std::map<std::string, std::string> const s_ObjectiveLabels = {
        {"blocksMissed", "Misses"},     {"score", "Score"},
        {"saberDistance", "Hands movement"},
        {"combo", "Combo"},             {"fullCombo", "Full combo"},
        {"badCuts", "Bad cuts"},        {"accuracy", "Accuracy"},
        {"maintainAccuracy", "Maintain accuracy"},
        {"perfectCuts", "Perfect cuts"}, {"spins", "Spins"},
        {"bombsHit", "Bombs hit"},      {"headInWall", "Head in wall"},
        {"saberInWall", "Saber in wall"}, {"wallHeadbutts", "Wall headbutts"},
    };

    bool IsBaseObjective(std::string const& type) {
        return type == "blocksMissed" || type == "score" || type == "saberDistance" || type == "combo" || type == "fullCombo" ||
               type == "badCuts";
    }

    std::string ObjectiveLabel(std::string const& type) {
        auto it = s_ObjectiveLabels.find(type);
        return it == s_ObjectiveLabels.end() ? type : it->second;
    }

    std::string MissionId(Mission const& mission, MapPosition const& position) {
        static char const* difficulties[] = {"Easy", "Normal", "Hard", "Expert", "ExpertPlus"};
        std::string difficulty = mission.difficulty >= 0 && mission.difficulty < 5 ? difficulties[mission.difficulty] : std::to_string(mission.difficulty);
        return mission.name + mission.songid + difficulty + std::to_string(position.numberPortion) + position.letterPortion;
    }


    static bool ParseMission(std::string const& text, Mission& mission, std::string& error) {
        rapidjson::Document doc;
        doc.Parse(text.c_str());
        if (doc.HasParseError() || !doc.IsObject()) {
            error = "invalid JSON";
            return false;
        }

        mission.rawJson = text;
        mission.rawJson.erase(std::remove(mission.rawJson.begin(), mission.rawJson.end(), '\n'), mission.rawJson.end());
        mission.name = Str(doc, "name");
        mission.songid = Str(doc, "songid");
        mission.hash = Lower(Str(doc, "hash"));
        mission.customDownloadURL = Str(doc, "customDownloadURL");
        mission.characteristic = Str(doc, "characteristic", "Standard");
        mission.difficulty = Enum(doc, "difficulty", {"Easy", "Normal", "Hard", "Expert", "ExpertPlus"}, 0);
        mission.unlockMap = Bool(doc, "unlockMap");
        mission.allowStandardLevel = Bool(doc, "allowStandardLevel");

        if (doc.HasMember("modifiers") && doc["modifiers"].IsObject()) {
            auto& m = doc["modifiers"];
            auto& out = mission.modifiers;
            out.fastNotes = Bool(m, "fastNotes");
            out.songSpeed = Enum(m, "songSpeed", {"Normal", "Faster", "Slower", "SuperFast"});
            out.noBombs = Bool(m, "noBombs");
            out.disappearingArrows = Bool(m, "disappearingArrows");
            out.strictAngles = Bool(m, "strictAngles");
            out.noObstacles = Bool(m, "noObstacles");
            out.batteryEnergy = Bool(m, "batteryEnergy");
            out.failOnSaberClash = Bool(m, "failOnSaberClash");
            out.instaFail = Bool(m, "instaFail");
            out.noFail = Bool(m, "noFail");
            out.noArrows = Bool(m, "noArrows");
            out.ghostNotes = Bool(m, "ghostNotes");
            out.proMode = Bool(m, "proMode");
            out.zenMode = Bool(m, "zenMode");
            out.smallCubes = Bool(m, "smallCubes");
            out.energyType = Enum(m, "energyType", {"Bar", "Battery"});
            out.enabledObstacleType = Enum(m, "enabledObstacleType", {"All", "FullHeightOnly", "NoObstacles"});
            out.speedMul = (float) Num(m, "speedMul", 1);
            if (out.speedMul <= 0)
                out.speedMul = 1;
            // Older campaigns only set the booleans
            if (out.batteryEnergy)
                out.energyType = 1;
            if (out.noObstacles)
                out.enabledObstacleType = 2;
        }

        if (doc.HasMember("requirements") && doc["requirements"].IsArray()) {
            for (auto& r : doc["requirements"].GetArray()) {
                Requirement requirement;
                requirement.type = Str(r, "type");
                requirement.count = (int) Num(r, "count");
                requirement.isMax = Bool(r, "isMax");
                if (!requirement.type.empty())
                    mission.requirements.push_back(requirement);
            }
        }

        mission.hasUnlockableItems = doc.HasMember("unlockableItems") && doc["unlockableItems"].IsArray() && doc["unlockableItems"].Size() > 0;
        return true;
    }

    static std::shared_ptr<Campaign> LoadCampaign(fs::path const& path) {
        auto campaign = std::make_shared<Campaign>();
        campaign->path = path;
        campaign->folderName = path.filename().string();
        campaign->name = campaign->folderName;

        std::string text;
        if (!ReadFile(path / "info.json", text)) {
            campaign->loadError = "info.json missing";
            return campaign;
        }

        rapidjson::Document info;
        info.Parse(text.c_str());
        if (info.HasParseError() || !info.IsObject()) {
            campaign->loadError = "info.json is not valid JSON";
            return campaign;
        }

        campaign->name = Str(info, "name", campaign->folderName);
        campaign->desc = Str(info, "desc");
        campaign->bigDesc = Str(info, "bigDesc");
        campaign->allUnlocked = Bool(info, "allUnlocked");
        campaign->mapHeight = (int) Num(info, "mapHeight", 500);
        campaign->backgroundAlpha = (float) Num(info, "backgroundAlpha", 1);

        if (info.HasMember("lightColor") && info["lightColor"].IsObject()) {
            auto& c = info["lightColor"];
            campaign->lightColor = UnityEngine::Color((float) Num(c, "r", 0.188), (float) Num(c, "g", 0.620), (float) Num(c, "b", 1), 1);
        }

        if (info.HasMember("mapPositions") && info["mapPositions"].IsArray()) {
            for (auto& p : info["mapPositions"].GetArray()) {
                if (!p.IsObject()) {
                    campaign->loadError = "mapPositions contains a non-object entry";
                    return campaign;
                }
                MapPosition position;
                if (p.HasMember("childNodes") && p["childNodes"].IsArray()) {
                    for (auto& child : p["childNodes"].GetArray()) {
                        if (child.IsInt())
                            position.childNodes.push_back(child.GetInt());
                    }
                }
                position.x = (float) Num(p, "x");
                position.y = (float) Num(p, "y");
                position.scale = (float) Num(p, "scale", 1);
                position.letterPortion = Str(p, "letterPortion");
                position.numberPortion = (int) Num(p, "numberPortion");
                position.nodeDefaultColor = Str(p, "nodeDefaultColor");
                position.nodeHighlightColor = Str(p, "nodeHighlightColor");
                position.nodeOutlineLocation = Str(p, "nodeOutlineLocation");
                position.nodeBackgroundLocation = Str(p, "nodeBackgroundLocation");
                campaign->mapPositions.push_back(position);
            }
        }

        if (info.HasMember("unlockGate") && info["unlockGate"].IsArray()) {
            for (auto& g : info["unlockGate"].GetArray()) {
                if (!g.IsObject()) {
                    campaign->loadError = "unlockGate contains a non-object entry";
                    return campaign;
                }
                UnlockGate gate;
                gate.clearsToPass = (int) Num(g, "clearsToPass");
                gate.x = (float) Num(g, "x");
                gate.y = (float) Num(g, "y");
                campaign->unlockGates.push_back(gate);
            }
        }

        for (int i = 0;; i++) {
            auto missionPath = path / (std::to_string(i) + ".json");
            if (!fs::exists(missionPath))
                break;

            Mission mission;
            std::string error;
            if (!ReadFile(missionPath, text) || !ParseMission(text, mission, error)) {
                campaign->loadError = "mission " + std::to_string(i) + ": " + (error.empty() ? "can't read" : error);
                break;
            }

            // "3.Hard.json" style alternatives of this mission
            std::error_code fsError;
            std::string prefix = std::to_string(i) + ".";
            for (auto& entry : fs::directory_iterator(path, fsError)) {
                auto name = entry.path().filename().string();
                if (name.rfind(prefix, 0) == 0 && name.size() > prefix.size() + 5 && name.ends_with(".json"))
                    mission.alternatives++;
            }

            campaign->missions.push_back(std::move(mission));
        }

        if (campaign->loadError.empty()) {
            if (campaign->missions.empty())
                campaign->loadError = "no missions (0.json missing)";
            else if (campaign->mapPositions.size() < campaign->missions.size())
                campaign->loadError = "info.json has fewer map positions than missions";
        }
        // Nodes without a mission can't be shown
        if (campaign->mapPositions.size() > campaign->missions.size())
            campaign->mapPositions.resize(campaign->missions.size());

        return campaign;
    }

    static void ExtractZips(fs::path const& folder) {
        std::error_code error;
        for (auto& entry : fs::directory_iterator(folder, error)) {
            if (!entry.is_regular_file() || Lower(entry.path().extension().string()) != ".zip")
                continue;

            auto target = folder / entry.path().stem();
            if (fs::exists(target))
                continue;

            logger.info("Extracting campaign zip {}", entry.path().filename().string());
            fs::create_directories(target, error);
            int result = zip_extract(entry.path().c_str(), target.c_str(), nullptr, nullptr);
            if (result != 0) {
                logger.error("Could not extract {}: {}", entry.path().filename().string(), zip_strerror(result));
                fs::remove_all(target, error);
            }
        }
    }

    std::vector<std::shared_ptr<Campaign>> const& LoadCampaigns() {
        s_Campaigns.clear();
        auto folder = CampaignsFolder();
        ExtractZips(folder);

        std::error_code error;
        std::vector<fs::path> paths;
        for (auto& entry : fs::directory_iterator(folder, error)) {
            if (!entry.is_directory() || entry.path().filename().string().starts_with("."))
                continue;
            if (fs::exists(entry.path() / "info.json")) {
                paths.push_back(entry.path());
                continue;
            }
            // Zips often hold the campaign folder itself
            for (auto& inner : fs::directory_iterator(entry.path(), error))
                if (inner.is_directory() && fs::exists(inner.path() / "info.json"))
                    paths.push_back(inner.path());
        }

        std::sort(paths.begin(), paths.end());
        for (auto& path : paths) {
            try {
                s_Campaigns.push_back(LoadCampaign(path));
            } catch (std::exception const& e) {
                logger.error("Campaign {} failed to load: {}", path.string(), e.what());
            }
        }

        logger.info("Loaded {} campaigns", s_Campaigns.size());
        return s_Campaigns;
    }

    std::vector<std::shared_ptr<Campaign>> const& Campaigns() {
        return s_Campaigns;
    }
}
