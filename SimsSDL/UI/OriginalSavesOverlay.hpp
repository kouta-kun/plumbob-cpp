#pragma once

// OriginalSavesOverlay.cs: the save screen, a row of postcards of the profile's neighborhoods over the map. The C#
// draws the panel, cards and buttons with its vector kit; here they are plain boxes. Works in canvas pixels. The
// controller takes the chosen action with TakeAction.
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "SimsSDL/Client/SaveManager.hpp"
#include "SimsSDL/Core/Packs.hpp"
#include "SimsSDL/UI/UIOverlay.hpp"

namespace SimsSDL {

class OriginalSavesOverlay : public UIOverlay {
public:
    enum class ActionKind {
        Close,
        PlayNeighborhood,
        RequestCreateNeighborhood,
        DuplicateNeighborhood,
        RequestRenameNeighborhood,
        RequestResetNeighborhood,
        RequestDeleteNeighborhood,
    };
    struct Action {
        ActionKind Kind = ActionKind::Close;
        int Neighborhood = 0;
        std::string Name{};
    };

    OriginalSavesOverlay(const GameContent& content, std::string gameRoot, std::string dataRoot, std::string profileId,
                         int currentNeighborhood, bool quickTips);

    float UIScale = 2;              // of the lot, as the C#'s Renderer.UIScale
    bool SuppressTooltips = false;  // while a dialog is open

    void Refresh(int activeNeighborhood, std::optional<int> focusNeighborhood);
    std::optional<Action> TakeAction() { return std::exchange(action_, std::nullopt); }
    std::vector<std::pair<std::string, CGRect>> Controls(CGSize canvas) const;

    void Draw(const UIFrame& frame, std::vector<UIDraw>& draws) override;
    bool Covers(const UIFrame&, CGPoint) const override { return true; }
    bool Modal() const override { return true; }
    bool Press(const UIFrame& frame, CGPoint point) override;
    void Drag(const UIFrame& frame, CGPoint point) override { Hover(frame, point); }
    void Release(const UIFrame& frame, CGPoint point) override;
    void Hover(const UIFrame& frame, CGPoint point) override;
    void Leave() override;
    bool Wheel(const UIFrame& frame, CGPoint point, int steps) override;
    bool KeyDown(std::uint32_t key, bool shift) override;

private:
    enum class DeckButton { Cancel, Copy, Reset, Delete, Play };
    struct ButtonSpec {
        DeckButton Id;
        const char* Label;
        const char* Tooltip;
        CGRect Rect;
        bool Highlighted, Enabled;
    };
    struct Transformed {
        double Left, Top, Factor;
    };
    struct Rgb {
        std::uint8_t R, G, B;
    };

    Transformed Transform(CGSize canvas) const;
    CGPoint Logical(CGPoint point, CGSize canvas) const;
    std::vector<ButtonSpec> ActiveDeckButtons() const;
    const SaveManager::NeighborhoodSummary* SelectedItem() const;
    int TotalItems() const { return static_cast<int>(neighborhoods_.size()) + 1; }
    int VisibleCardCount() const;
    bool CanScrollLeft() const { return carouselOffset_ > 0; }
    bool CanScrollRight() const;
    void Scroll(int delta);
    void EnsureSelectedVisible();
    void Click(CGPoint local);

    const UIImage& Text(const std::string& value, const SimsBitmapFont& font, Rgb color);
    void AppendText(std::vector<UIPart>& items, const std::string& value, const SimsBitmapFont& font, Rgb color,
                    double centerX, double top);
    void AppendCard(std::vector<UIPart>& items, int index, const CGRect& card);
    void AppendNewCard(std::vector<UIPart>& items, int index, const CGRect& card);
    const std::optional<UIImage>& MapPreview(const SaveManager::NeighborhoodSummary& neighborhood);
    const std::vector<UIImage>& Portraits(const SaveManager::NeighborhoodSummary& neighborhood);

    const GameContent& content_;
    std::string gameRoot_, dataRoot_, profileId_;
    bool quickTips_;
    SimsBitmapFont font16_, font12_, font10_, font09_, tooltipFont_;

    UIImage dim_, panel_, well_, scrapLeft_, scrapRight_, peopleTemplate_, badge_, newTownPreview_;
    UIImage cards_[3], mapFrames_[3];
    std::map<std::pair<DeckButton, int>, UIImage> buttons_;
    std::map<std::pair<std::string, std::uint32_t>, UIImage> textCache_;
    std::map<std::string, std::optional<UIImage>> mapPreviews_;
    std::map<std::string, std::vector<UIImage>> portraits_;
    std::map<std::string, UIImage> tooltips_;

    std::vector<SaveManager::NeighborhoodSummary> neighborhoods_;
    int activeNeighborhood_ = 1, selectedNeighborhood_ = 1, carouselOffset_ = 0;
    std::optional<int> hoveredSlot_, hoveredArrow_, pressedArrow_, lastClicked_;
    bool hoveredTitle_ = false;
    std::optional<DeckButton> hoveredButton_, pressedButton_;
    double lastClickSeconds_ = 0;
    std::optional<std::pair<std::string, CGPoint>> tooltip_;
    std::optional<double> tooltipStartedAt_;
    std::optional<Action> action_;
};

}  // namespace SimsSDL
