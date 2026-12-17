#include "SimsSDL/UI/OriginalCatalogPopup.hpp"

#include <algorithm>
#include <cmath>

#include "SimsSDL/Core/OriginalUiLayouts.hpp"
#include "SimsSDL/Core/PlacementTooltip.hpp"

namespace SimsSDL {

namespace {

bool SameThumbnail(const std::optional<UIPart>& lhs, const std::optional<UIPart>& rhs) {
    if (!lhs || !rhs) return !lhs && !rhs;
    return lhs->Image.Texture == rhs->Image.Texture && lhs->Image.Size.Width == rhs->Image.Size.Width &&
           lhs->Image.Size.Height == rhs->Image.Size.Height && lhs->Rect.X == rhs->Rect.X &&
           lhs->Rect.Y == rhs->Rect.Y && lhs->Rect.Width == rhs->Rect.Width && lhs->Rect.Height == rhs->Rect.Height &&
           lhs->UV.X == rhs->UV.X && lhs->UV.Y == rhs->UV.Y && lhs->UV.Z == rhs->UV.Z && lhs->UV.W == rhs->UV.W &&
           lhs->Opacity == rhs->Opacity;
}

UIImage TextImage(const std::string& value, const SimsBitmapFont& font, std::uint8_t r, std::uint8_t g,
                  std::uint8_t b) {
    return CreateImage(font.RasterizeHiDpi(value, r, g, b, 0));
}

}  // namespace

OriginalCatalogPopup::OriginalCatalogPopup(const GameContent& content)
    : placementFont_(content.Read("UIGraphics/Fonts/variablesans_07.ffn")),
      titleFont_(content.Read("UIGraphics/Fonts/variablesans_10.ffn")),
      bodyFont_(content.Read("UIGraphics/Fonts/variablesans_08.ffn")) {
    const SimsBitmap bitmap(content.Read("UIGraphics/CPanel/Backgrounds/PopupInfoTiles.bmp"));
    popupTiles_ = CreateImage(bitmap.Width(), bitmap.Height(), bitmap.Rgba(), true);
    redPixel_ = CreateImage(1, 1, Base::Bytes{255, 0, 0, 255});
}

bool OriginalCatalogPopup::IsFullyOpen(double now) const {
    if (!IsVisible(now)) return false;
    if (!InterfaceEffects || !popupOpenedAt_) return true;
    return now - *popupOpenedAt_ >= 0.25;
}

void OriginalCatalogPopup::Hover(const std::optional<Item>& next, double now, const std::optional<UIPart>& thumbnail,
                                 std::optional<double> anchorMidX) {
    if (item_ == next && SameThumbnail(thumbnail_, thumbnail)) {
        anchorMidX_ = next ? anchorMidX : std::nullopt;
        return;
    }

    const bool wasVisible = IsVisible(now);
    thumbnail_ = thumbnail;
    item_ = next;
    anchorMidX_ = next ? anchorMidX : std::nullopt;
    if (!next) {
        hoverStartedAt_.reset();
        popupOpenedAt_.reset();
    } else if (!wasVisible) {
        hoverStartedAt_ = now;
        popupOpenedAt_ = now + (QuickTips ? 0.0 : 0.750);
    }

    cachedItem_.reset();
    titleImage_ = {};
    descriptionImages_.clear();
    ratingImages_.clear();
}

void OriginalCatalogPopup::ShowPlacementError(const std::optional<std::string>& text, CGPoint point) {
    placementErrorPoint_ = point;
    if (placementErrorText_ == text) return;

    placementErrorText_ = text;
    placementErrorImage_ = {};
    if (text) placementErrorImage_ = CreateImage(PlacementTooltip::RasterizeHiDpi(*text, placementFont_));
}

std::vector<UIPart> OriginalCatalogPopup::Parts(CGSize canvas, double now, std::optional<int> budget) {
    if (placementErrorImage_.Texture) {
        return {{placementErrorImage_,
                 PlacementTooltip::Rect(placementErrorImage_.Size, placementErrorPoint_, canvas)}};
    }
    if (!IsVisible(now)) return {};
    const Item& item = *item_;

    constexpr double width = 559.0, textLeft = 178.0;
    constexpr int wrapWidth = static_cast<int>(width - 12.0 - textLeft);
    if (cachedItem_ != item_) {
        const std::string header = item.Price < 1 ? item.Name : item.Name + " -- $" + std::to_string(item.Price);
        titleImage_ = TextImage(header, titleFont_, 195, 205, 205);

        std::string description;
        for (std::size_t i = 0; i < item.Description.size(); i++) {
            const char c = item.Description[i];
            if (c != '\r') {
                description += c;
            } else {
                description += '\n';
                if (i + 1 < item.Description.size() && item.Description[i + 1] == '\n') i++;
            }
        }

        descriptionImages_.clear();
        if (!description.empty()) {
            std::size_t start = 0;
            while (true) {
                const auto end = description.find('\n', start);
                const auto paragraph = description.substr(start, end == std::string::npos ? end : end - start);
                for (const auto& line : bodyFont_.WrappedLines(paragraph, wrapWidth))
                    descriptionImages_.push_back(TextImage(line, bodyFont_, 195, 205, 205));
                if (end == std::string::npos) break;
                start = end + 1;
            }
        }

        ratingImages_.clear();
        for (const auto& rating : item.Ratings)
            for (const auto& line : bodyFont_.WrappedLines(rating, wrapWidth))
                ratingImages_.push_back(TextImage(line, bodyFont_, 255, 255, 255));
        cachedItem_ = item_;
    }

    const int bodyLineCount = static_cast<int>(descriptionImages_.size() + ratingImages_.size());
    const int contentHeight = 12 + titleFont_.LineHeight() + bodyLineCount * bodyFont_.LineHeight() + 12;
    const double height = std::max(127, contentHeight);
    const double panelBottom = canvas.Height - 100.0;
    const double elapsed =
        InterfaceEffects ? (popupOpenedAt_ ? std::max(0.0, now - *popupOpenedAt_) : 0.25) : 0.25;
    const double progress = std::min(1.0, std::max(0.0, elapsed / 0.25));
    const double visibleHeight = std::round(height * progress);
    if (visibleHeight <= 0.0) return {};

    const double x = OriginalUIScalingLayout::CatalogPopupOriginX(canvas.Width, width, 220.0, anchorMidX_, 8.0);
    const double y = panelBottom - visibleHeight;
    std::vector<UIPart> result;

    const double tileW = popupTiles_.Size.Width / 3.0, tileH = popupTiles_.Size.Height / 3.0;
    const double xs[] = {x, x + tileW, x + width - tileW, x + width};
    const double ys[] = {y, y + tileH, y + height - tileH, y + height};
    for (int row = 0; row < 3; row++) {
        for (int col = 0; col < 3; col++) {
            const CGRect cell{xs[col], ys[row], xs[col + 1] - xs[col], ys[row + 1] - ys[row]};
            if (cell.Y >= panelBottom) continue;
            const double clippedH = std::min(cell.Y + cell.Height, panelBottom) - cell.Y;
            const float vScale = static_cast<float>(clippedH / std::max(1.0, cell.Height)) / 3.0f;
            result.push_back({popupTiles_, {cell.X, cell.Y, cell.Width, clippedH},
                              {col / 3.0f, row / 3.0f, 1.0f / 3.0f, vScale}});
        }
    }

    const double boxY = y + std::floor((height - 127.0) / 2.0);
    if (thumbnail_ && thumbnail_->Rect.Width > 0.0 && thumbnail_->Rect.Height > 0.0) {
        const auto& thumbnail = *thumbnail_;
        const double scale =
            std::min(1.0, std::min(160.0 / thumbnail.Rect.Width, 119.0 / thumbnail.Rect.Height));
        const CGSize size{std::round(thumbnail.Rect.Width * scale), std::round(thumbnail.Rect.Height * scale)};
        const double thumbX = x + std::floor((168.0 - size.Width) / 2.0);
        const double thumbY = item.IsFloorPreview ? boxY + 38.0 : boxY + std::floor((127.0 - size.Height) / 2.0);
        if (thumbY < panelBottom && size.Height > 0.0) {
            const double clippedH = std::min(size.Height, panelBottom - thumbY);
            const float uvH = thumbnail.UV.W * static_cast<float>(clippedH / size.Height);
            result.push_back({thumbnail.Image, {thumbX, thumbY, size.Width, clippedH},
                              {thumbnail.UV.X, thumbnail.UV.Y, thumbnail.UV.Z, uvH}});
        }
    }

    if (budget && item.Price > *budget) {
        const CGRect redRects[] = {{x + 4.0, boxY + 4.0, 160.0, 1.0},
                                   {x + 4.0, boxY + 122.0, 160.0, 1.0},
                                   {x + 4.0, boxY + 4.0, 1.0, 119.0},
                                   {x + 163.0, boxY + 4.0, 1.0, 119.0}};
        for (const auto& r : redRects) {
            if (r.Y >= panelBottom) continue;
            result.push_back({redPixel_, {r.X, r.Y, r.Width, std::min(r.Y + r.Height, panelBottom) - r.Y}});
        }
    }

    const double titleY = y + 12.0;
    if (titleImage_.Texture && titleY + titleImage_.Size.Height <= panelBottom)
        result.push_back(
            {titleImage_, {x + textLeft, titleY, titleImage_.Size.Width, titleImage_.Size.Height}});

    double lineY = titleY + titleFont_.LineHeight();
    for (const auto* lines : {&descriptionImages_, &ratingImages_}) {
        for (const auto& line : *lines) {
            if (line.Size.Width > 0.0 && lineY + line.Size.Height <= panelBottom)
                result.push_back({line, {x + textLeft, lineY, line.Size.Width, line.Size.Height}});
            lineY += bodyFont_.LineHeight();
        }
    }
    return result;
}

}  // namespace SimsSDL
