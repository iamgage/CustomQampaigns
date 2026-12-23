#pragma once

// Anchor-based building blocks: every element is placed by fractions of its parent, so nothing
// depends on how a layout group sizes it (1.45.3's UI rows are narrower than older versions').

#include <functional>
#include <string>

#include "HMUI/CurvedTextMeshPro.hpp"
#include "HMUI/ImageView.hpp"
#include "TMPro/TextAlignmentOptions.hpp"
#include "UnityEngine/Color.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/Sprite.hpp"
#include "UnityEngine/Transform.hpp"
#include "UnityEngine/UI/Button.hpp"
#include "UnityEngine/Vector2.hpp"
#include "bsml/shared/BSML/Components/ClickableImage.hpp"
#include "bsml/shared/BSML/Components/ClickableText.hpp"

namespace CustomCampaigns::UI {
    inline constexpr UnityEngine::Color AccentBlue = UnityEngine::Color(0.0f, 0.47f, 0.725f, 1.0f);
    inline constexpr UnityEngine::Color Muted = UnityEngine::Color(0.64f, 0.64f, 0.64f, 1.0f);

    UnityEngine::RectTransform* Rect(
        UnityEngine::Transform* parent, char const* name, UnityEngine::Vector2 anchorMin, UnityEngine::Vector2 anchorMax
    );
    void Fill(UnityEngine::RectTransform* rect);

    HMUI::CurvedTextMeshPro* Text(
        UnityEngine::Transform* parent,
        std::string const& text,
        float size,
        TMPro::TextAlignmentOptions alignment = TMPro::TextAlignmentOptions::Left,
        bool wrap = false
    );
    BSML::ClickableText* ClickText(
        UnityEngine::Transform* parent, std::string const& text, float size, std::function<void()> onClick,
        TMPro::TextAlignmentOptions alignment = TMPro::TextAlignmentOptions::Left
    );
    UnityEngine::UI::Button* Button(
        UnityEngine::Transform* parent, std::string const& text, std::function<void()> onClick, bool primary = false, float textSize = 3.2f
    );
    BSML::ClickableImage* IconButton(
        UnityEngine::Transform* parent, UnityEngine::Sprite* sprite, std::function<void()> onClick, std::string const& hint = ""
    );
    HMUI::ImageView* Image(UnityEngine::Transform* parent, UnityEngine::Sprite* sprite);
    void Background(UnityEngine::Transform* object, UnityEngine::Color color, std::string const& style = "round-rect-panel");
    void Hint(UnityEngine::Component* object, std::string const& hint);

    // Loads a remote picture into an image (BSML caches it).
    void SetUrlImage(HMUI::ImageView* image, std::string const& url, UnityEngine::Sprite* fallback = nullptr);

    // "<color=#ffffff>" from Hitbloq's custom_color, or white.
    std::string ColorTag(std::string const& color);
    std::string Truncate(std::string const& text, size_t max);
    std::string FixedDecimals(float value, int decimals);
}
