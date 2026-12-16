#pragma once

// The control panel (OriginalGameplayOverlay in the C#) and the universal control buttons on it.
#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "SimsSDL/Core/GameplayPanel.hpp"
#include "SimsSDL/Core/OriginalGameplayLayout.hpp"
#include "SimsSDL/UI/UIOverlay.hpp"

namespace SimsSDL {

class LiveUI;

class OriginalGameplayOverlay : public UIOverlay {
public:
    explicit OriginalGameplayOverlay(LiveUI& ui);

    // root is the directory of the images the state names.
    void Update(GameplayPanelState next, const std::string& root);

    void Draw(const UIFrame& frame, std::vector<UIDraw>& draws) override;
    bool Covers(const UIFrame& frame, CGPoint point) const override;
    bool Press(const UIFrame& frame, CGPoint point) override;
    double BottomInset() const override { return 150; }

private:
    UIImage Bitmap(const std::string& asset, bool blue = false) const;
    UIImage Text(const std::string& value, const SimsBitmapFont& font, std::uint8_t r = 255, std::uint8_t g = 255,
                 std::uint8_t b = 255) const;
    // Empty if it cannot be loaded.
    UIImage Resource(const GameplayPanelState::Image& reference, const std::string& root,
                     std::map<std::string, UIImage>& used);
    void UpdateMotiveTracking(const GameplayPanelState& next, std::uint64_t nowMs);
    void AppendNeeds(double top, std::uint64_t nowMs, std::vector<UIPart>& parts);
    int ShownActions(double width) const;
    void AppendQueue(double width, std::vector<UIPart>& parts) const;
    void AppendBack(const UIFrame& frame, std::vector<UIDraw>& draws) const;
    void AppendControls(const UIFrame& frame, std::vector<UIDraw>& draws) const;

    static constexpr int MotiveCount = static_cast<int>(OriginalGameplayLayout::Motives.size());
    using Trackers = std::array<OriginalGameplayLayout::MotiveRateTracker, MotiveCount>;
    struct Queued {
        GameplayPanelState::Action Action;
        UIImage Icon;
    };

    LiveUI& ui_;
    const SimsBitmapFont careerFont_, clockFont_;
    UIImage universal_, patch_, gadget_, people_, unknown_, iconFrame_, thumbTemplate_, catalogUnknown_, cancel_,
        greenBars_, redBars_, divider_;
    std::array<UIImage, 7> buttons_;
    std::array<UIImage, MotiveCount> labels_, petLabels_;
    UIImage needsTitle_;
    std::vector<std::shared_ptr<UITexture>> controls_;
    std::shared_ptr<UITexture> back_, backPatch_;

    std::optional<GameplayPanelState> state_;
    std::vector<UIPart> body_;  // from the top of the panel
    std::vector<Queued> queued_;
    std::map<std::string, UIImage> resources_;
    std::string root_;

    // Made again only when their look changes, so that they are not uploaded every frame.
    template <std::size_t N>
    struct Cached {
        std::array<std::uint32_t, N> Key{};
        UIImage Image;
    };
    std::array<Cached<3>, MotiveCount> barImages_;
    std::array<Cached<6>, MotiveCount> arrowImages_;
    std::array<OriginalGameplayLayout::MotiveBarState, MotiveCount> bars_;
    std::array<OriginalGameplayLayout::MotiveArrowsState, MotiveCount> arrows_;
    std::map<int, Trackers> trackers_;
    std::map<int, std::array<int, MotiveCount>> lastMotives_;
    std::optional<int> lastMinute_, trackedSelected_;
};

}  // namespace SimsSDL
