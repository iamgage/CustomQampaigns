#pragma once

// Finds campaign songs in the installed custom levels and downloads the missing ones from BeatSaver
// (or the mission's own download link).

#include <functional>
#include <memory>
#include <string>

#include "Campaign.hpp"

namespace SongCore::SongLoader {
    class CustomBeatmapLevel;
}

namespace CustomCampaigns::Downloader {
    // The installed level for this mission, or null
    SongCore::SongLoader::CustomBeatmapLevel* FindLevel(Mission& mission);
    int CountMissing(Campaign& campaign);

    bool IsBusy();
    void Cancel();

    // Downloads every missing song of the campaign on a background thread, then refreshes the song list.
    // progress and done are called on the main thread; done gets the number of songs that failed and the last error.
    void DownloadMissing(
        std::shared_ptr<Campaign> campaign, std::function<void(std::string const&)> progress, std::function<void(int failed, std::string const& error)> done
    );
}
