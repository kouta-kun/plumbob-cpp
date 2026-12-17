#pragma once

// OriginalOutfitPickerOverlay.cs: the panel that asks which outfit (or pet) to take. It is drawn over the game, with
// the Sim picture of the renderer in its middle. The controller takes the chosen action from OnAction.
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "SimsSDL/Core/Packs.hpp"
#include "SimsSDL/UI/OriginalUIStrings.hpp"
#include "SimsSDL/UI/UIOverlay.hpp"

namespace SimsSDL {

class OriginalOutfitPickerOverlay : public UIOverlay {
public:
    enum class ActionKind { Previous, Next, Buy, Cancel };
    struct Action {
        ActionKind Kind = ActionKind::Cancel;
        int Index = 0;  // for Buy
    };

    // Throws ContentError, or ArgumentException for no names.
    OriginalOutfitPickerOverlay(std::string token, bool pet, std::vector<std::string> names, const GameContent& content,
                                const SimsBitmapFont& font, const OriginalUIStrings& strings);

    const std::string& Token() const { return token_; }
    bool Pet() const { return pet_; }
    const std::vector<std::string>& Names() const { return names_; }
    int Index() const { return index_; }

    void Move(int delta);
    CGRect PreviewRect(CGSize canvas) const;
    std::optional<Action> Key(const std::string& key) const;
    // The name of the arrow under the pointer and where it is, in logical units.
    std::optional<std::pair<std::string, CGRect>> Tooltip(CGSize canvas) const;
    std::vector<std::pair<std::string, CGRect>> Controls(CGSize canvas) const;

    // Called with each action that a click or a key makes.
    std::function<void(const Action&)> OnAction;
    // Called at the end of Draw: the index of the last quad of the panel and the preview's rectangle in canvas pixels.
    std::function<void(int, const Base::Vector4&)> OnDrawn;

    void Draw(const UIFrame& frame, std::vector<UIDraw>& draws) override;
    bool Covers(const UIFrame&, CGPoint) const override { return true; }
    bool Modal() const override { return true; }
    bool Press(const UIFrame& frame, CGPoint point) override;
    void Release(const UIFrame& frame, CGPoint point) override;
    void Drag(const UIFrame& frame, CGPoint point) override { Hover(frame, point); }
    void Hover(const UIFrame& frame, CGPoint point) override;
    void Leave() override;
    bool KeyDown(std::uint32_t key, bool shift) override;

private:
    enum class Control { Previous = 0, Next = 1, Buy = 2, Cancel = 3 };

    CGRect Panel(CGSize canvas) const;
    CGRect ControlRect(Control control, CGSize canvas) const;
    std::optional<Control> HitControl(CGPoint point, CGSize canvas) const;

    std::string token_;
    bool pet_;
    std::vector<std::string> names_;
    int index_ = 0;
    std::optional<Control> hovered_, pressed_;

    UIImage frame_, button_, previousArrow_, nextArrow_, title_;
    CGSize frameEdge_, buyButtonSize_, cancelButtonSize_, arrowSize_;
    double buttonCapWidth_ = 0;
    std::map<Control, UIImage> normalLabels_, hoverLabels_, pressedLabels_;
    std::map<Control, std::string> labelStrings_;
};

}  // namespace SimsSDL
