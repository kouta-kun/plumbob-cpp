#pragma once

// OriginalCatalogPopup.cs: the card about the catalog item under the pointer, and the placement error box.
#include <optional>
#include <string>
#include <vector>

#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSDL/Core/Packs.hpp"
#include "SimsSDL/UI/UIDraw.hpp"

namespace SimsSDL {

class OriginalCatalogPopup {
public:
    struct Item {
        std::string Name;
        int Price = 0;
        std::string Description;
        std::vector<std::string> Ratings;
        bool IsFloorPreview = false;

        friend bool operator==(const Item&, const Item&) = default;
    };

    explicit OriginalCatalogPopup(const GameContent& content);

    bool QuickTips = true;
    bool InterfaceEffects = true;

    // `now` is in seconds, here and below.
    bool IsVisible(double now) const { return item_ && DelayElapsed(now); }
    bool IsFullyOpen(double now) const;
    void Hover(const std::optional<Item>& next, double now, const std::optional<UIPart>& thumbnail = std::nullopt,
               std::optional<double> anchorMidX = std::nullopt);
    // At a point of the logical canvas.
    void ShowPlacementError(const std::optional<std::string>& text, CGPoint point = {});
    bool HasPlacementError() const { return placementErrorText_.has_value(); }
    std::vector<UIPart> Parts(CGSize canvas, double now, std::optional<int> budget = std::nullopt);

private:
    bool DelayElapsed(double now) const {
        return hoverStartedAt_ && now - *hoverStartedAt_ >= (QuickTips ? 0.0 : 0.750);
    }

    UIImage popupTiles_, redPixel_;
    const SimsBitmapFont placementFont_, titleFont_, bodyFont_;

    std::optional<std::string> placementErrorText_;
    UIImage placementErrorImage_;
    CGPoint placementErrorPoint_;
    std::optional<UIPart> thumbnail_;
    std::optional<Item> item_, cachedItem_;
    std::optional<double> anchorMidX_, hoverStartedAt_, popupOpenedAt_;
    UIImage titleImage_;
    std::vector<UIImage> descriptionImages_, ratingImages_;
};

}  // namespace SimsSDL
