#include "UI/Menu.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "Campaign.hpp"
#include "CampaignMap.hpp"
#include "Downloader.hpp"
#include "Objectives.hpp"
#include "UI/Helpers.hpp"
#include "main.hpp"

#include "bsml/shared/BSML-Lite/Creation/Buttons.hpp"
#include "bsml/shared/BSML-Lite/Creation/Image.hpp"
#include "bsml/shared/BSML/Components/Backgroundable.hpp"
#include "bsml/shared/Helpers/creation.hpp"
#include "bsml/shared/Helpers/getters.hpp"

#include "GlobalNamespace/MainFlowCoordinator.hpp"
#include "GlobalNamespace/PlayerData.hpp"
#include "GlobalNamespace/PlayerDataModel.hpp"
#include "GlobalNamespace/PlayerMissionStatsData.hpp"
#include "System/Collections/Generic/List_1.hpp"
#include "UnityEngine/Color.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Sprite.hpp"

DEFINE_TYPE(CustomCampaigns, MenuFlow);
DEFINE_TYPE(CustomCampaigns, CampaignListView);
DEFINE_TYPE(CustomCampaigns, CampaignDetailView);

using namespace CustomCampaigns;
using namespace CustomCampaigns::UI;
using UnityEngine::Color;
using UnityEngine::RectTransform;
using UnityEngine::Sprite;
using UnityEngine::Vector2;

namespace {
    constexpr int Rows = 6;
    constexpr float RowHeight = 1.0f / (Rows + 1.6f);

    struct MenuState {
        UnityW<MenuFlow> flow;
        UnityW<CampaignListView> list;
        UnityW<CampaignDetailView> detail;

        int page = 0;
        int selected = -1;
        std::map<std::string, UnityW<Sprite>> covers;

        // list view
        bool listBuilt = false;
        struct Row {
            RectTransform* root = nullptr;
            BSML::Backgroundable* panel = nullptr;
            HMUI::ImageView* cover = nullptr;
            HMUI::CurvedTextMeshPro* name = nullptr;
            HMUI::CurvedTextMeshPro* desc = nullptr;
        } rows[Rows];
        HMUI::CurvedTextMeshPro* listMessage = nullptr;
        HMUI::CurvedTextMeshPro* pageText = nullptr;
        UnityEngine::UI::Button* previous = nullptr;
        UnityEngine::UI::Button* next = nullptr;

        // detail view
        bool detailBuilt = false;
        HMUI::ImageView* cover = nullptr;
        HMUI::CurvedTextMeshPro* name = nullptr;
        HMUI::CurvedTextMeshPro* description = nullptr;
        HMUI::CurvedTextMeshPro* stats = nullptr;
        HMUI::CurvedTextMeshPro* notes = nullptr;
        HMUI::CurvedTextMeshPro* status = nullptr;
        UnityEngine::UI::Button* play = nullptr;
        UnityEngine::UI::Button* download = nullptr;
        bool openAfterDownload = false;
    } menu;

    Color const RowNormal(1, 1, 1, 0.06f);
    Color const RowSelected(0.0f, 0.47f, 0.725f, 0.45f);

    std::shared_ptr<Campaign> Selected() {
        auto& campaigns = Campaigns();
        if (menu.selected < 0 || menu.selected >= (int) campaigns.size())
            return nullptr;
        return campaigns[menu.selected];
    }

    Sprite* Cover(Campaign const& campaign) {
        auto key = campaign.path.string();
        if (auto it = menu.covers.find(key); it != menu.covers.end())
            return it->second ? it->second.unsafe_ptr() : nullptr;

        Sprite* sprite = nullptr;
        std::error_code error;
        if (std::filesystem::exists(campaign.CoverPath(), error)) {
            try {
                sprite = BSML::Lite::FileToSprite(campaign.CoverPath().string());
            } catch (std::exception const& e) {
                logger.warn("Cover of {} failed to load: {}", campaign.name, e.what());
            }
        }
        menu.covers[key] = sprite;
        return sprite;
    }

    void SetCover(HMUI::ImageView* image, Sprite* sprite) {
        if (!image)
            return;
        image->sprite = sprite;
        image->color = sprite ? Color(1, 1, 1, 1) : Color(1, 1, 1, 0);
    }

    int CountCleared(Campaign const& campaign) {
        auto main = BSML::Helpers::GetMainFlowCoordinator();
        if (!main || !main->_playerDataModel)
            return 0;
        auto stats = main->_playerDataModel->playerData->missionsStatsData;
        if (!stats)
            return 0;

        std::set<std::string> cleared;
        for (int i = 0; i < stats->get_Count(); i++) {
            auto entry = stats->get_Item(i);
            if (entry && entry->_cleared)
                cleared.insert(static_cast<std::string>(entry->_missionId));
        }
        int count = 0;
        for (size_t i = 0; i < campaign.missions.size() && i < campaign.mapPositions.size(); i++)
            if (cleared.contains(MissionId(campaign.missions[i], campaign.mapPositions[i])))
                count++;
        return count;
    }

    std::string Notes(Campaign const& campaign) {
        std::set<std::string> customObjectives;
        bool alternatives = false;
        bool unlockables = false;
        int leaderboard = 0;
        for (auto& mission : campaign.missions) {
            leaderboard += mission.allowStandardLevel;
            for (auto& requirement : mission.requirements)
                if (!IsBaseObjective(requirement.type) && Objectives::KindForType(requirement.type) < 0)
                    customObjectives.insert(requirement.type);
            alternatives |= mission.alternatives > 0;
            unlockables |= mission.hasUnlockableItems;
        }

        std::string notes;
        if (leaderboard > 0)
            notes += fmt::format("<color=#88ccff>{} of {} missions play as normal levels, so BeatLeader can take the score</color>\n", leaderboard,
                                 campaign.missions.size());
        if (!customObjectives.empty()) {
            std::string list;
            for (auto& name : customObjectives)
                list += (list.empty() ? "" : ", ") + name;
            notes += "<color=#ffcc66>Unknown objectives, skipped: " + list + "</color>\n";
        }
        if (alternatives)
            notes += "<color=#ffcc66>Mission alternatives aren't supported yet, the main version is used</color>\n";
        if (unlockables)
            notes += "<color=#aaaaaa>Unlockable sabers / avatars / platforms are PC files and aren't installed</color>\n";
        return notes;
    }

    // ---- Detail view --------------------------------------------------------------------------------------------------

    void RefreshDetail() {
        if (!menu.detailBuilt)
            return;

        auto campaign = Selected();
        bool busy = Downloader::IsBusy();
        if (!campaign) {
            SetCover(menu.cover, nullptr);
            menu.name->text = Campaigns().empty() ? "No campaigns yet" : "Select a campaign";
            menu.description->text = Campaigns().empty()
                ? "Put campaign folders or .zip files in\n<color=#88ccff>ModData/com.beatgames.beatsaber/Mods/CustomCampaigns</color>\nthen press Reload."
                : "";
            menu.stats->text = "";
            menu.notes->text = "";
            if (!busy)
                menu.status->text = "";
            menu.play->gameObject->SetActive(false);
            menu.download->gameObject->SetActive(false);
            return;
        }

        SetCover(menu.cover, Cover(*campaign));
        menu.name->text = campaign->name;
        auto description = campaign->bigDesc.empty() ? campaign->desc : campaign->bigDesc;
        menu.description->text = Truncate(description, 420);

        if (!campaign->loadError.empty()) {
            menu.stats->text = "<color=#ff6666>Can't load: " + campaign->loadError + "</color>";
            menu.notes->text = "";
            menu.play->gameObject->SetActive(false);
            menu.download->gameObject->SetActive(false);
            return;
        }

        int missing = Downloader::CountMissing(*campaign);
        int cleared = CountCleared(*campaign);
        int total = (int) campaign->missions.size();
        menu.stats->text = std::to_string(total) + " missions   <color=#7fff7f>" + std::to_string(cleared) + " cleared</color>" +
                           (missing > 0 ? "   <color=#ffcc66>" + std::to_string(missing) + " songs to download</color>" : "") +
                           (campaign->allUnlocked ? "   all missions unlocked" : "");
        menu.notes->text = Notes(*campaign);

        menu.play->gameObject->SetActive(true);
        menu.play->interactable = !busy;
        BSML::Lite::SetButtonText(menu.play, missing > 0 ? "Download & Play" : "Play");
        menu.download->gameObject->SetActive(missing > 0 || busy);
        menu.download->interactable = true;
        BSML::Lite::SetButtonText(menu.download, busy ? "Cancel" : "Download songs");
    }

    void OpenSelected() {
        auto campaign = Selected();
        if (!campaign || !menu.flow)
            return;

        std::string error;
        if (Map::Open(campaign, menu.flow.unsafe_ptr(), error)) {
            menu.status->text = "";
            return;
        }
        menu.status->text = "<color=#ff6666>" + error + "</color>";
    }

    void StartDownload(bool openWhenDone) {
        auto campaign = Selected();
        if (!campaign)
            return;
        if (Downloader::IsBusy()) {
            Downloader::Cancel();
            menu.status->text = "Cancelling...";
            return;
        }

        menu.openAfterDownload = openWhenDone;
        menu.status->text = "Looking up songs...";
        Downloader::DownloadMissing(
            campaign,
            [](std::string const& progress) {
                if (menu.detailBuilt)
                    menu.status->text = progress;
            },
            [campaign](int failed, std::string const& error) {
                if (!menu.detailBuilt)
                    return;
                if (failed > 0) {
                    menu.status->text = "<color=#ff6666>" + std::to_string(failed) + " song(s) couldn't be downloaded</color>\n<size=80%>" + error + "</size>";
                    menu.openAfterDownload = false;
                } else {
                    menu.status->text = "<color=#7fff7f>All songs installed</color>";
                }
                RefreshDetail();
                if (menu.openAfterDownload && Selected() == campaign) {
                    menu.openAfterDownload = false;
                    OpenSelected();
                }
            }
        );
        RefreshDetail();
    }

    void BuildDetail(CampaignDetailView* view) {
        auto root = view->get_transform();

        auto coverRect = Rect(root, "Cover", {0.04f, 0.70f}, {0.30f, 0.97f});
        menu.cover = Image(coverRect, nullptr);

        auto nameRect = Rect(root, "Name", {0.33f, 0.80f}, {0.98f, 0.97f});
        menu.name = Text(nameRect, "", 5.0f, TMPro::TextAlignmentOptions::Left, true);
        menu.name->fontStyle = TMPro::FontStyles::Bold;

        auto statsRect = Rect(root, "Stats", {0.33f, 0.70f}, {0.98f, 0.80f});
        menu.stats = Text(statsRect, "", 2.8f, TMPro::TextAlignmentOptions::TopLeft, true);

        auto descriptionRect = Rect(root, "Description", {0.04f, 0.36f}, {0.97f, 0.68f});
        menu.description = Text(descriptionRect, "", 3.0f, TMPro::TextAlignmentOptions::TopLeft, true);

        auto notesRect = Rect(root, "Notes", {0.04f, 0.22f}, {0.97f, 0.36f});
        menu.notes = Text(notesRect, "", 2.5f, TMPro::TextAlignmentOptions::TopLeft, true);

        auto statusRect = Rect(root, "Status", {0.04f, 0.12f}, {0.97f, 0.22f});
        menu.status = Text(statusRect, "", 2.8f, TMPro::TextAlignmentOptions::Center, true);

        auto downloadRect = Rect(root, "Download", {0.04f, 0.01f}, {0.48f, 0.11f});
        menu.download = Button(downloadRect, "Download songs", []() { StartDownload(false); });

        auto playRect = Rect(root, "Play", {0.52f, 0.01f}, {0.96f, 0.11f});
        menu.play = Button(playRect, "Play", []() {
            auto campaign = Selected();
            if (!campaign)
                return;
            if (Downloader::CountMissing(*campaign) > 0)
                StartDownload(true);
            else
                OpenSelected();
        }, true);

        menu.detailBuilt = true;
    }

    // ---- List view ----------------------------------------------------------------------------------------------------

    void RefreshList() {
        if (!menu.listBuilt)
            return;

        auto& campaigns = Campaigns();
        int pages = std::max(1, ((int) campaigns.size() + Rows - 1) / Rows);
        menu.page = std::clamp(menu.page, 0, pages - 1);

        for (int i = 0; i < Rows; i++) {
            auto& row = menu.rows[i];
            int index = menu.page * Rows + i;
            bool shown = index < (int) campaigns.size();
            row.root->gameObject->SetActive(shown);
            if (!shown)
                continue;

            auto& campaign = *campaigns[index];
            SetCover(row.cover, Cover(campaign));
            row.name->text = campaign.name;
            row.desc->text = campaign.loadError.empty() ? campaign.desc : "<color=#ff6666>" + campaign.loadError + "</color>";
            row.panel->ApplyColor(index == menu.selected ? RowSelected : RowNormal);
        }

        menu.listMessage->text = campaigns.empty() ? "No campaigns found" : "";
        menu.pageText->text = std::to_string(menu.page + 1) + " / " + std::to_string(pages);
        menu.previous->interactable = menu.page > 0;
        menu.next->interactable = menu.page < pages - 1;
    }

    void Select(int row) {
        int index = menu.page * Rows + row;
        if (index >= (int) Campaigns().size() || Downloader::IsBusy())
            return;
        menu.selected = index;
        if (menu.detailBuilt)
            menu.status->text = "";
        RefreshList();
        RefreshDetail();
    }

    void Reload() {
        if (Downloader::IsBusy())
            return;
        std::string previous = Selected() ? Selected()->path.string() : "";
        menu.covers.clear();
        LoadCampaigns();
        menu.selected = Campaigns().empty() ? -1 : 0;
        for (size_t i = 0; i < Campaigns().size(); i++)
            if (Campaigns()[i]->path.string() == previous)
                menu.selected = (int) i;
        menu.page = menu.selected > 0 ? menu.selected / Rows : 0;
        RefreshList();
        RefreshDetail();
    }

    void BuildList(CampaignListView* view) {
        auto root = view->get_transform();

        for (int i = 0; i < Rows; i++) {
            auto& row = menu.rows[i];
            float top = 1.0f - i * RowHeight - 0.01f;
            row.root = Rect(root, "Row", {0.02f, top - RowHeight + 0.01f}, {0.98f, top});
            Background(row.root, RowNormal);
            row.panel = row.root->gameObject->GetComponent<BSML::Backgroundable*>();

            auto coverRect = Rect(row.root, "Cover", {0.01f, 0.06f}, {0.11f, 0.94f});
            row.cover = Image(coverRect, nullptr);

            auto nameRect = Rect(row.root, "Name", {0.13f, 0.48f}, {0.99f, 0.98f});
            row.name = Text(nameRect, "", 4.0f);

            auto descRect = Rect(row.root, "Desc", {0.13f, 0.04f}, {0.99f, 0.50f});
            row.desc = Text(descRect, "", 2.7f);
            row.desc->color = Muted;

            // The whole row is the click target
            auto clickRect = Rect(row.root, "Click", {0, 0}, {1, 1});
            ClickText(clickRect, "", 3.0f, [i]() { Select(i); });
        }

        auto messageRect = Rect(root, "Message", {0.1f, 0.4f}, {0.9f, 0.6f});
        menu.listMessage = Text(messageRect, "", 4.0f, TMPro::TextAlignmentOptions::Center);

        auto previousRect = Rect(root, "Previous", {0.02f, 0.01f}, {0.17f, 0.11f});
        menu.previous = Button(previousRect, "<", []() {
            menu.page--;
            RefreshList();
        });
        auto pageRect = Rect(root, "Page", {0.18f, 0.01f}, {0.30f, 0.11f});
        menu.pageText = Text(pageRect, "", 3.0f, TMPro::TextAlignmentOptions::Center);
        auto nextRect = Rect(root, "Next", {0.31f, 0.01f}, {0.46f, 0.11f});
        menu.next = Button(nextRect, ">", []() {
            menu.page++;
            RefreshList();
        });
        auto reloadRect = Rect(root, "Reload", {0.70f, 0.01f}, {0.98f, 0.11f});
        Button(reloadRect, "Reload", []() { Reload(); });

        menu.listBuilt = true;
    }
}

// ---- Views ----------------------------------------------------------------------------------------------------------

void CampaignListView::DidActivate(bool firstActivation, bool addedToHierarchy, bool screenSystemEnabling) {
    if (firstActivation) {
        try {
            BuildList(this);
        } catch (std::exception const& e) {
            logger.error("Building the campaign list failed: {}", e.what());
        }
    }
    RefreshList();
}

void CampaignDetailView::DidActivate(bool firstActivation, bool addedToHierarchy, bool screenSystemEnabling) {
    if (firstActivation) {
        try {
            BuildDetail(this);
        } catch (std::exception const& e) {
            logger.error("Building the campaign details failed: {}", e.what());
        }
    }
    RefreshDetail();
}

void MenuFlow::DidActivate(bool firstActivation, bool addedToHierarchy, bool screenSystemEnabling) {
    if (firstActivation) {
        menu.flow = this;
        SetTitle("Custom Campaigns", HMUI::ViewController::AnimationType::In);
        showBackButton = true;
        menu.list = BSML::Helpers::CreateViewController<CampaignListView*>();
        menu.detail = BSML::Helpers::CreateViewController<CampaignDetailView*>();
        ProvideInitialViewControllers(menu.list.unsafe_ptr(), nullptr, menu.detail.unsafe_ptr(), nullptr, nullptr);
    }
    // Coming back from a campaign: progress changed
    if (addedToHierarchy)
        Reload();
    else
        RefreshDetail();
}

void MenuFlow::BackButtonWasPressed(HMUI::ViewController* topViewController) {
    if (Downloader::IsBusy()) {
        Downloader::Cancel();
        return;
    }
    if (_parentFlowCoordinator)
        _parentFlowCoordinator->DismissFlowCoordinator(this, HMUI::ViewController::AnimationDirection::Horizontal, nullptr, false);
}
