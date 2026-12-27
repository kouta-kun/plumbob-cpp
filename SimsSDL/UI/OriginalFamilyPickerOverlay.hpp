#pragma once

// OriginalFamilyPickerOverlay.cs: the list of families without a home, drawn from the game's own bitmaps over the
// whole canvas (800 x 600, centred). The vector variant (sharp text) is not ported. The controller takes the chosen
// action with TakeAction. Works on the logical canvas of 800 x 600 scaled to fit, as the C# does.
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "SimsSDL/Core/Packs.hpp"
#include "SimsSDL/UI/BackgroundStrips.hpp"
#include "SimsSDL/UI/OriginalNeighborhoodOverlay.hpp"
#include "SimsSDL/UI/OriginalUIStrings.hpp"
#include "SimsSDL/UI/UIOverlay.hpp"

namespace SimsSDL {

class OriginalFamilyPickerOverlay : public UIOverlay {
public:
    using Family = OriginalNeighborhoodOverlay::Family;

    enum class ActionKind { CreateFamily, MoveIn, Delete, Cancel };
    struct Action {
        ActionKind Kind = ActionKind::Cancel;
        std::optional<Family> Chosen;  // for MoveIn and Delete
    };

    enum class Control { Add = 0, Delete = 1, MoveIn = 2, Cancel = 3 };

    // `house` is 0 when a family is picked before a lot, else the lot that is being offered. Throws ContentError.
    OriginalFamilyPickerOverlay(int house, std::vector<Family> families, const GameContent& content,
                                const OriginalUIStrings& strings, bool isMagicTown, bool quickTips);

    int House() const { return house_; }
    const std::vector<Family>& Families() const { return families_; }
    std::optional<int> Selected() const { return selected_; }
    const Family* SelectedFamily() const;
    bool IsEnabled(Control control) const;
    bool SuppressTooltips = false;  // while a dialog is open

    void Scroll(int delta);
    void MoveSelection(int delta);
    std::optional<Action> TakeAction() { return std::exchange(action_, std::nullopt); }
    std::vector<std::pair<std::string, CGRect>> Controls(CGSize canvas) const;

    void Draw(const UIFrame& frame, std::vector<UIDraw>& draws) override;
    bool Covers(const UIFrame&, CGPoint) const override { return true; }
    bool Modal() const override { return true; }
    bool Press(const UIFrame&, CGPoint) override { return true; }
    void Release(const UIFrame& frame, CGPoint point) override;
    void Hover(const UIFrame& frame, CGPoint point) override;
    void Drag(const UIFrame& frame, CGPoint point) override { Hover(frame, point); }
    void Leave() override;
    bool Wheel(const UIFrame&, CGPoint, int steps) override;
    bool KeyDown(std::uint32_t key, bool shift) override;

private:
    enum class TextState { Normal = 0, Hover = 1, Selected = 2 };
    struct StateImages {
        UIImage Image[3];
        const UIImage& ForState(TextState state) const { return Image[static_cast<int>(state)]; }
    };
    struct RowAssets {
        StateImages Name, NetWorth, Friends, MagiCoins;
        double FriendsBoxWidth = 0, MagiCoinsBoxWidth = 0;
    };
    struct Transformed {
        double Left, Top, Factor;
    };
    struct Rgb {
        std::uint8_t R, G, B;
    };

    static Transformed Transform(CGSize canvas);
    static CGPoint Logical(CGPoint point, CGSize canvas);
    CGRect RectFor(Control control) const;
    bool HasScrollbar() const;
    CGRect ThumbRect() const;
    int VisibleEnd() const;
    int MemberSlotCount(int index) const;
    bool HasMemberSlot(int row, int member) const;
    StateImages RenderStates(const std::string& value, const SimsBitmapFont& font) const;
    void SetActiveTooltip(std::optional<std::pair<std::string, CGPoint>> next);
    void Click(CGPoint local);

    int house_;
    std::vector<Family> families_;
    bool isMagicTown_, quickTips_;
    SimsBitmapFont font16_, font12_, font10_, tooltipFont_;
    BackgroundStrips background_;
    UIImage outerFill_, row_, peopleTemplate_, tileButton_, title_, cancelNormal_, cancelHover_;
    std::optional<UIImage> scrollBar_;
    std::map<Control, std::pair<UIImage, int>> buttons_;
    CGRect cancelRect_{};
    double netWorthBoxWidth_ = 0;
    std::vector<RowAssets> rowAssets_;
    std::vector<std::vector<std::optional<UIImage>>> memberPortraits_;
    std::map<Control, std::string> labels_, controlTips_;
    std::vector<std::pair<CGRect, std::string>> headerTips_;
    std::string emptyListTip_;
    std::map<std::string, UIImage> tooltipCache_;
    std::optional<std::pair<std::string, CGPoint>> activeTooltip_;
    std::optional<double> tooltipStartedAt_;

    std::optional<std::pair<int, int>> hoveredMember_;
    std::optional<int> hoveredScrollArrow_;
    int scroll_ = 0;
    std::optional<int> selected_, hoveredRow_;
    std::optional<Control> hoveredControl_;
    std::optional<Action> action_;
};

}  // namespace SimsSDL
