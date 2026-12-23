#include "Downloader.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

#include "main.hpp"
#include "zip.h"

#include "beatsaber-hook/shared/rapidjson.hpp"
#include "beatsaber-hook/shared/rapidjson/include/rapidjson/stringbuffer.h"
#include "beatsaber-hook/shared/rapidjson/include/rapidjson/writer.h"
#include "bsml/shared/BSML/MainThreadScheduler.hpp"
#include "songcore/shared/SongCore.hpp"
#include "songcore/shared/SongLoader/CustomBeatmapLevel.hpp"
#include "web-utils/shared/WebUtils.hpp"

namespace CustomCampaigns::Downloader {

    namespace fs = std::filesystem;

    static constexpr char const* UserAgent = "CustomCampaigns-Quest/" VERSION;

    static std::atomic<bool> s_Busy{false};
    static std::atomic<bool> s_Cancel{false};


    static std::mutex s_CacheMutex;
    static std::map<std::string, std::string> s_HashCache;
    static bool s_CacheLoaded = false;

    static fs::path CachePath() {
        return DataFolder() / "hashes.json";
    }

    static std::string Lower(std::string text) {
        for (auto& c : text)
            c = (char) tolower((unsigned char) c);
        return text;
    }

    static void LoadCache() {
        if (s_CacheLoaded)
            return;
        s_CacheLoaded = true;

        std::ifstream file(CachePath());
        if (!file)
            return;
        std::stringstream buffer;
        buffer << file.rdbuf();
        rapidjson::Document doc;
        doc.Parse(buffer.str().c_str());
        if (doc.HasParseError() || !doc.IsObject())
            return;
        for (auto& member : doc.GetObject())
            if (member.value.IsString())
                s_HashCache[member.name.GetString()] = member.value.GetString();
    }

    static void SaveCache() {
        rapidjson::Document doc;
        doc.SetObject();
        auto& allocator = doc.GetAllocator();
        for (auto& [key, hash] : s_HashCache)
            doc.AddMember(rapidjson::Value(key.c_str(), allocator), rapidjson::Value(hash.c_str(), allocator), allocator);

        rapidjson::StringBuffer buffer;
        rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
        doc.Accept(writer);

        std::ofstream file(CachePath(), std::ios::trunc);
        file << buffer.GetString();
    }

    static std::string CachedHash(std::string const& songid) {
        std::lock_guard lock(s_CacheMutex);
        LoadCache();
        auto it = s_HashCache.find(Lower(songid));
        return it == s_HashCache.end() ? "" : it->second;
    }

    static void RememberHash(std::string const& songid, std::string const& hash) {
        if (songid.empty() || hash.empty())
            return;
        std::lock_guard lock(s_CacheMutex);
        LoadCache();
        s_HashCache[Lower(songid)] = Lower(hash);
        SaveCache();
    }


    static SongCore::SongLoader::CustomBeatmapLevel* ByHash(std::string const& hash) {
        if (hash.empty())
            return nullptr;
        if (auto level = SongCore::API::Loading::GetLevelByHash(hash))
            return level;
        std::string upper = hash;
        for (auto& c : upper)
            c = (char) toupper((unsigned char) c);
        return SongCore::API::Loading::GetLevelByHash(upper);
    }

    static SongCore::SongLoader::CustomBeatmapLevel* ByFolder(std::string const& songid) {
        if (songid.empty())
            return nullptr;
        auto key = Lower(songid);
        return SongCore::API::Loading::GetLevelByFunction([&key](SongCore::SongLoader::CustomBeatmapLevel* level) {
            auto folder = Lower(fs::path(std::string(level->customLevelPath)).filename().string());
            return folder == key || folder.rfind(key + " ", 0) == 0;
        });
    }

    SongCore::SongLoader::CustomBeatmapLevel* FindLevel(Mission& mission) {
        SongCore::SongLoader::CustomBeatmapLevel* level = nullptr;

        if (!mission.hash.empty())
            level = ByHash(mission.hash);
        if (!level && !mission.songid.empty())
            level = ByHash(CachedHash(mission.songid));
        if (!level && mission.hash.empty())
            level = ByFolder(mission.songid);

        if (level) {
            // Custom level ids are "custom_level_<HASH>"
            std::string id = level->levelID;
            mission.resolvedHash = Lower(id.rfind("custom_level_", 0) == 0 ? id.substr(13) : id);
        }
        return level;
    }

    int CountMissing(Campaign& campaign) {
        int missing = 0;
        for (auto& mission : campaign.missions)
            if (!FindLevel(mission))
                missing++;
        return missing;
    }

    bool IsBusy() {
        return s_Busy;
    }

    void Cancel() {
        s_Cancel = true;
    }


    static std::string SafeFolderName(std::string const& text) {
        std::string out;
        for (unsigned char c : text) {
            if (isalnum(c) || c == ' ' || c == '-' || c == '_' || c == '(' || c == ')' || c == '.' || c == '\'')
                out += (char) c;
        }
        while (!out.empty() && (out.back() == ' ' || out.back() == '.'))
            out.pop_back();
        if (out.size() > 80)
            out.resize(80);
        return out;
    }

    static WebUtils::URLOptions Options(std::string const& url, int timeout) {
        return WebUtils::URLOptions(url, WebUtils::URLOptions::QueryMap{}, WebUtils::URLOptions::HeaderMap{}, false, "", UserAgent, timeout);
    }

    static bool ExtractTo(std::vector<uint8_t> const& data, fs::path const& folder, std::string& error) {
        if (data.size() < 4 || data[0] != 'P' || data[1] != 'K') {
            error = "the download is not a zip";
            return false;
        }
        std::error_code fsError;
        fs::create_directories(folder, fsError);
        int result = zip_stream_extract((char const*) data.data(), data.size(), folder.c_str(), nullptr, nullptr);
        if (result != 0) {
            error = std::string("can't unpack: ") + zip_strerror(result);
            fs::remove_all(folder, fsError);
            return false;
        }
        return true;
    }

    // Runs on the download thread
    static bool DownloadOne(Mission const& mission, std::string& error) {
        auto songsFolder = SongCore::API::Loading::GetPreferredCustomLevelPath();

        if (!mission.customDownloadURL.empty() && mission.hash.empty()) {
            auto response = WebUtils::Get<WebUtils::DataResponse>(Options(mission.customDownloadURL, 120));
            if (!response.IsSuccessful() || !response.responseData) {
                error = "download failed (http " + std::to_string(response.get_HttpCode()) + ")";
                return false;
            }
            auto name = SafeFolderName(mission.songid.empty() ? mission.name : mission.songid);
            if (name.empty()) {
                error = "the song has no usable folder name";
                return false;
            }
            return ExtractTo(*response.responseData, songsFolder / name, error);
        }

        std::string url = !mission.hash.empty() ? "https://api.beatsaver.com/maps/hash/" + mission.hash
                                                : "https://api.beatsaver.com/maps/id/" + mission.songid;
        auto info = WebUtils::Get<WebUtils::StringResponse>(Options(url, 30));
        if (info.get_HttpCode() == 404) {
            error = "not on BeatSaver anymore";
            return false;
        }
        if (!info.IsSuccessful() || !info.responseData) {
            error = "BeatSaver didn't answer (http " + std::to_string(info.get_HttpCode()) + ")";
            return false;
        }

        rapidjson::Document doc;
        doc.Parse(info.responseData->c_str());
        if (doc.HasParseError() || !doc.IsObject() || !doc.HasMember("versions") || !doc["versions"].IsArray() || doc["versions"].Size() == 0) {
            error = "unexpected BeatSaver answer";
            return false;
        }

        auto text = [](rapidjson::Value const& value, char const* key) -> std::string {
            return value.IsObject() && value.HasMember(key) && value[key].IsString() ? value[key].GetString() : "";
        };

        // A campaign pinned to a hash must not silently download a different map revision.
        rapidjson::Value const* version = nullptr;
        std::string newest;
        for (auto& candidate : doc["versions"].GetArray()) {
            if (!candidate.IsObject())
                continue;
            if (!mission.hash.empty()) {
                if (Lower(text(candidate, "hash")) == mission.hash) {
                    version = &candidate;
                    break;
                }
            } else if (!version || text(candidate, "createdAt") > newest) {
                version = &candidate;
                newest = text(candidate, "createdAt");
            }
        }
        if (!version) {
            error = mission.hash.empty() ? "no usable BeatSaver version" : "requested map hash not available";
            return false;
        }

        auto hash = Lower(text(*version, "hash"));
        auto downloadUrl = text(*version, "downloadURL");
        if (downloadUrl.empty() && !hash.empty())
            downloadUrl = "https://r2cdn.beatsaver.com/" + hash + ".zip";
        if (downloadUrl.empty()) {
            error = "no download link";
            return false;
        }

        // Already installed under another folder name
        if (ByHash(hash)) {
            RememberHash(mission.songid, hash);
            return true;
        }

        auto data = WebUtils::Get<WebUtils::DataResponse>(Options(downloadUrl, 120));
        if (!data.IsSuccessful() || !data.responseData) {
            error = "download failed (http " + std::to_string(data.get_HttpCode()) + ")";
            return false;
        }

        std::string key = text(doc, "id");
        std::string songName = key;
        std::string mapper;
        if (doc.HasMember("metadata") && doc["metadata"].IsObject()) {
            songName = text(doc["metadata"], "songName");
            mapper = text(doc["metadata"], "levelAuthorName");
        }
        auto folder = SafeFolderName(key + " (" + songName + (mapper.empty() ? "" : " - " + mapper) + ")");
        if (folder.empty())
            folder = SafeFolderName(hash);
        if (folder.empty()) {
            error = "BeatSaver did not provide a safe folder name";
            return false;
        }

        if (!ExtractTo(*data.responseData, songsFolder / folder, error))
            return false;

        RememberHash(mission.songid, hash);
        return true;
    }

    void DownloadMissing(
        std::shared_ptr<Campaign> campaign, std::function<void(std::string const&)> progress, std::function<void(int, std::string const&)> done
    ) {
        if (s_Busy.exchange(true))
            return;
        s_Cancel = false;

        // Collect on the main thread, SongCore lookups aren't thread safe
        std::vector<Mission> missing;
        std::vector<std::string> seen;
        for (auto& mission : campaign->missions) {
            if (FindLevel(mission))
                continue;
            auto id = !mission.hash.empty() ? mission.hash : mission.songid;
            if (std::find(seen.begin(), seen.end(), id) != seen.end())
                continue;
            seen.push_back(id);
            missing.push_back(mission);
        }

        std::thread([missing, progress, done]() {
            int failed = 0;
            std::string lastError;
            int index = 0;

            for (auto& mission : missing) {
                if (s_Cancel)
                    break;
                index++;
                auto label = "Downloading song " + std::to_string(index) + " of " + std::to_string(missing.size()) + "...";
                BSML::MainThreadScheduler::Schedule([progress, label]() { progress(label); });

                std::string error;
                bool ok = false;
                try {
                    ok = DownloadOne(mission, error);
                } catch (std::exception const& e) {
                    error = e.what();
                }
                if (!ok) {
                    failed++;
                    lastError = (mission.songid.empty() ? mission.name : mission.songid) + ": " + error;
                    logger.error("Song for mission {} failed: {}", mission.name, error);
                }
            }

            if (s_Cancel) {
                failed = (int) missing.size();
                lastError = "cancelled";
            }

            BSML::MainThreadScheduler::Schedule([progress]() { progress("Loading the new songs..."); });
            try {
                SongCore::API::Loading::RefreshSongs(false).wait();
            } catch (std::exception const& e) {
                logger.error("Song refresh failed: {}", e.what());
            }

            BSML::MainThreadScheduler::Schedule([done, failed, lastError]() {
                s_Busy = false;
                done(failed, lastError);
            });
        }).detach();
    }
}
