#include "UI/Helpers.hpp"

#include <cstdio>

#include "main.hpp"

#include "bsml/shared/BSML-Lite/Creation/Buttons.hpp"
#include "bsml/shared/BSML-Lite/Creation/Image.hpp"
#include "bsml/shared/BSML-Lite/Creation/Misc.hpp"
#include "bsml/shared/BSML-Lite/Creation/Text.hpp"
#include "bsml/shared/BSML/Components/Backgroundable.hpp"
#include "bsml/shared/Helpers/utilities.hpp"

#include "TMPro/FontStyles.hpp"
#include "TMPro/TextOverflowModes.hpp"
#include "TMPro/TextWrappingModes.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Object.hpp"
#include "UnityEngine/UI/ContentSizeFitter.hpp"
#include "UnityEngine/UI/LayoutElement.hpp"

using namespace UnityEngine;

namespace CustomCampaigns::UI {
    RectTransform* Rect(Transform* parent, char const* name, Vector2 anchorMin, Vector2 anchorMax) {
        auto object = GameObject::New_ctor(name);
        auto rect = object->AddComponent<RectTransform*>();
        rect->SetParent(parent, false);
        rect->anchorMin = anchorMin;
        rect->anchorMax = anchorMax;
        rect->offsetMin = Vector2(0, 0);
        rect->offsetMax = Vector2(0, 0);
        rect->localScale = Vector3(1, 1, 1);
        return rect;
    }

    void Fill(RectTransform* rect) {
        if (!rect)
            return;
        rect->anchorMin = Vector2(0, 0);
        rect->anchorMax = Vector2(1, 1);
        rect->anchoredPosition = Vector2(0, 0);
        rect->sizeDelta = Vector2(0, 0);
        rect->offsetMin = Vector2(0, 0);
        rect->offsetMax = Vector2(0, 0);
    }

    namespace {
        // Sizes come from the anchors, not from BSML's fitters or layout elements.
        void Unfit(GameObject* object) {
            if (auto fitter = object->GetComponent<UnityEngine::UI::ContentSizeFitter*>())
                Object::Destroy(fitter);
            if (auto layout = object->GetComponent<UnityEngine::UI::LayoutElement*>())
                layout->ignoreLayout = true;
        }

        void Style(TMPro::TextMeshProUGUI* text, float size, TMPro::TextAlignmentOptions alignment, bool wrap) {
            text->richText = true;
            text->alignment = alignment;
            text->fontSize = size;
            text->enableAutoSizing = !wrap;
            text->fontSizeMax = size;
            text->fontSizeMin = size * 0.55f;
            text->textWrappingMode = wrap ? TMPro::TextWrappingModes::Normal : TMPro::TextWrappingModes::NoWrap;
            text->overflowMode = wrap ? TMPro::TextOverflowModes::Overflow : TMPro::TextOverflowModes::Ellipsis;
        }
    }

    HMUI::CurvedTextMeshPro* Text(Transform* parent, std::string const& text, float size, TMPro::TextAlignmentOptions alignment, bool wrap) {
        auto created = BSML::Lite::CreateText(parent, text, TMPro::FontStyles::Normal, size);
        Fill(created->rectTransform);
        Style(created, size, alignment, wrap);
        // Plain text must not catch the pointer, or it hides the clickable rows and buttons beneath it.
        created->raycastTarget = false;
        return created;
    }

    BSML::ClickableText* ClickText(Transform* parent, std::string const& text, float size, std::function<void()> onClick, TMPro::TextAlignmentOptions alignment) {
        auto created = BSML::Lite::CreateClickableText(parent, text, TMPro::FontStyles::Normal, size, {0, 0}, {0, 0}, onClick);
        Fill(created->rectTransform);
        Style(created, size, alignment, false);
        return created;
    }

    UnityEngine::UI::Button* Button(Transform* parent, std::string const& text, std::function<void()> onClick, bool primary, float textSize) {
        Vector2 zero(0, 0);
        auto button = primary ? BSML::Lite::CreateUIButton(parent, text, std::string_view("PlayButton"), zero, zero, onClick)
                              : BSML::Lite::CreateUIButton(parent, text, zero, zero, onClick);
        Unfit(button->gameObject);
        Fill(button->GetComponent<RectTransform*>());
        BSML::Lite::SetButtonTextSize(button, textSize);
        return button;
    }

    BSML::ClickableImage* IconButton(Transform* parent, Sprite* sprite, std::function<void()> onClick, std::string const& hint) {
        auto image = BSML::Lite::CreateClickableImage(parent, sprite, onClick, {0, 0}, {0, 0});
        Unfit(image->gameObject);
        Fill(image->rectTransform);
        image->preserveAspect = true;
        if (!hint.empty())
            BSML::Lite::AddHoverHint(image->gameObject, hint);
        return image;
    }

    HMUI::ImageView* Image(Transform* parent, Sprite* sprite) {
        auto image = BSML::Lite::CreateImage(parent, sprite, {0, 0}, {0, 0});
        Unfit(image->gameObject);
        Fill(image->rectTransform);
        image->preserveAspect = true;
        image->raycastTarget = false;
        return image;
    }

    void Background(Transform* object, Color color, std::string const& style) {
        auto background = object->gameObject->AddComponent<BSML::Backgroundable*>();
        background->ApplyBackground(style);
        background->ApplyColor(color);
    }

    void Hint(Component* object, std::string const& hint) {
        if (object && !hint.empty())
            BSML::Lite::AddHoverHint(object->gameObject, hint);
    }

    void SetUrlImage(HMUI::ImageView* image, std::string const& url, Sprite* fallback) {
        if (!image)
            return;
        if (url.empty()) {
            if (fallback)
                image->sprite = fallback;
            return;
        }
        if (fallback)
            image->sprite = fallback;
        try {
            BSML::Utilities::SetImage(image, url);
        } catch (std::exception const& e) {
            logger.warn("Could not load {}: {}", url, e.what());
        }
    }

    std::string ColorTag(std::string const& color) {
        if (color.size() == 7 && color[0] == '#')
            return "<color=" + color + ">";
        return "<color=#ffffff>";
    }

    std::string Truncate(std::string const& text, size_t max) {
        // Counts UTF-8 characters, not bytes, so names in other scripts are not cut mid-character.
        size_t characters = 0;
        for (size_t i = 0; i < text.size(); i++) {
            if ((text[i] & 0xC0) != 0x80) {
                if (characters == max)
                    return text.substr(0, i) + "...";
                characters++;
            }
        }
        return text;
    }

    std::string FixedDecimals(float value, int decimals) {
        char buffer[64];
        snprintf(buffer, sizeof(buffer), "%.*f", decimals, value);
        return buffer;
    }
}
