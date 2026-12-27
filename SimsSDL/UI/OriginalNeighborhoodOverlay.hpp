#pragma once

// OriginalNeighborhoodOverlay.cs: the map of the neighborhood or of a destination, its banner and the popups over lots
// and buttons. Left out: the HD backdrop, vector banner and lot thumbnails, the Mods button, the town name, the
// travel filter (only used when a Sim leaves a lot), Nessie, the cars, the web export and the plugin hooks.
//
// Unlike the rest of the interface, it works in canvas pixels, as the C# does.
#include <array>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSDL/Core/Packs.hpp"
#include "SimsSDL/UI/OriginalUIStrings.hpp"
#include "SimsSDL/UI/UIOverlay.hpp"

namespace SimsSDL {

enum class BannerAction {
    SelectFamily,
    Bulldoze,
    Quit,
    Internet,
    Credits,
    ImportFamily,
    Downtown,
    SimsLogo,
    Vacation,
    Rezone,
    StudioTown,
    MagicTown,
    ReturnHome,
    Neighborhoods,
};

namespace BannerActions {

inline constexpr std::array<BannerAction, 14> AllCases{
    BannerAction::SelectFamily, BannerAction::Bulldoze,   BannerAction::Quit,      BannerAction::Internet,
    BannerAction::Credits,      BannerAction::ImportFamily, BannerAction::Downtown, BannerAction::SimsLogo,
    BannerAction::Vacation,     BannerAction::Rezone,     BannerAction::StudioTown, BannerAction::MagicTown,
    BannerAction::ReturnHome,   BannerAction::Neighborhoods,
};

std::vector<BannerAction> ActionsForMapMode(int mode);
float RingCenterX1x(BannerAction action);
std::string Resource(BannerAction action, int mapMode);
CGPoint Position(BannerAction action, int mapMode);
int FrameCount(BannerAction action);
int TooltipIndex(BannerAction action);
std::string FallbackTooltip(BannerAction action);
std::optional<int> MapMode(BannerAction action);
std::optional<std::string> RequiredPackFolder(BannerAction action);
std::optional<int> MissingPackTooltipIndex(BannerAction action);

}  // namespace BannerActions

class OriginalNeighborhoodOverlay : public UIOverlay {
public:
    // What the manifest says of one lot.
    struct Entry {
        int House = 0;
        float X = 0, Y = 0;
        std::string ClosedImagePath, OpenImagePath;
        int ClosedImageWidth = 0, ClosedImageHeight = 0, OpenImageWidth = 0, OpenImageHeight = 0;
        int XOff = 0, BaseYOff = 0, AddYOff = 0;
        bool Occupied = false, Residential = false, AvailableForCreation = false, Community = false;
        std::optional<int> Price, FilterFlags;
        std::optional<std::string> StreetTemplate, FamilyName, PopupName, PopupDescription;
        std::optional<int> FamilyNetWorth, FamilyCashBalance, FamilyFriends;
        std::optional<bool> Bulldozed, LotHasHouse;
        bool TutorialHouse = false, OnVacation = false;
        std::vector<std::optional<std::string>> MemberImages;
    };

    // The family that is moving in (OriginalFamilyPickerOverlay.Family, as far as the popup needs it).
    struct Family {
        std::string Name;
        int Budget = 0;
        std::optional<int> MagiCoins;
        int Id = 0, NetWorth = 0, Friends = 0;
        // For the family picker. The profiles are not read.
        std::vector<std::string> Members;
        std::vector<std::optional<Base::Bytes>> MemberThumbnails;
    };

    // A family the import folder offers (Manifest.Import).
    struct Import {
        std::string File, FamilyName;
        int House = 0;
        std::vector<std::string> Members;
    };

    // Reads the manifest and the images it names, so the session directory can go afterwards. Throws ContentError.
    OriginalNeighborhoodOverlay(const GameContent& content, const std::string& manifestPath,
                                const std::string& sessionPath, const SimsBitmapFont& font);

    int Mode() const { return mode_; }
    // The families that are not on a lot, and the ones that can be imported (at most 256).
    const std::vector<Family>& Families() const { return families_; }
    const std::vector<Import>& Imports() const { return imports_; }
    // The family on a lot, or none. Only the name, net worth and friends are filled in.
    std::optional<Family> Occupant(int house) const;
    const std::string& Music() const { return music_; }
    std::optional<int> HoveredHouse() const { return hoveredHouse_; }
    std::optional<BannerAction> HoveredBanner() const { return hoveredBanner_; }
    bool EvictMode() const { return evictMode_; }
    bool RezoneMode() const { return rezoneMode_; }
    bool QuickTips = true;
    bool SuppressTooltips = false;  // while a dialog is open
    float UIScale = 2;              // of the lot; the frame it is drawn in has the dialogs' scale

    void UpdateHover(CGPoint point, CGSize canvas);
    std::optional<int> HouseAt(CGPoint point, CGSize canvas);
    bool CanCreateHousehold(int house) const;
    bool IsOnVacation(int house) const;
    void SetEvictMode(bool value);
    void SetMovingInFamily(std::optional<Family> value);
    void SetRezoneMode(bool value);
    bool IsBulldozed(int house) const;
    bool HasLot(int house) const { return FindEntry(house) != nullptr; }
    int ZoningIndex(int house) const;
    std::optional<int> Price(int house) const;
    bool IsVacantResidential(int house) const;
    std::optional<std::string> RolloverText(int house) const;

    bool IsEnabled(BannerAction action) const;
    std::optional<BannerAction> BannerActionAt(CGPoint point, CGSize canvas) const;
    void UpdateBannerHover(CGPoint point, CGSize canvas, float uiScale);
    std::optional<std::string> BannerTooltip(CGPoint point, CGSize canvas) const;
    std::vector<std::pair<std::string, CGRect>> BannerControls(CGSize canvas) const;
    std::vector<std::pair<std::string, CGRect>> Controls(CGSize canvas) const;
    // In canvas pixels. `time` is in seconds. A `uiScale` of zero leaves out the popups.
    std::vector<UIPart> DrawItems(CGSize canvas, float uiScale, double time);

    void Draw(const UIFrame& frame, std::vector<UIDraw>& draws) override;
    bool Covers(const UIFrame&, CGPoint) const override { return true; }

private:
    struct House {
        Entry Entry_;
        UIImage Closed, Open;
        CGRect HitRect;
        std::vector<std::optional<UIImage>> MemberPortraits;
    };
    struct RolloverCard {
        int House = 0;
        CGSize BoxSize;
        std::vector<std::optional<UIImage>> Lines;
        int LineHeight = 0;
        std::vector<std::pair<CGRect, UIImage>> Portraits;
    };
    // Only the box of a frame that is not the key colour is kept, at (X, Y) from the layer's position.
    struct AnimationFrame {
        UIImage Image;
        int X = 0, Y = 0;
    };
    struct Animation {
        CGPoint Position;
        std::vector<AnimationFrame> Frames;
    };
    // The PS2's: the layers' first frames, drawn over the background instead of put into it.
    std::vector<std::pair<AnimationFrame, CGPoint>> basePatches_;
    struct Transformed {
        double Left, Top, Factor;
    };
    struct Tip {
        BannerAction Action;
        std::string Text;
        UIImage Image;
    };

    Transformed Transform(CGSize canvas) const;
    CGPoint Logical(CGPoint point, CGSize canvas) const;
    const Entry* FindEntry(int house) const;
    const House* FindHouse(int house) const;
    bool IsCommunityLot(const Entry& entry) const;
    std::string StreetTemplate(const Entry& entry) const;
    const RolloverCard* RolloverCardForHouse(int house);
    void RebuildBannerChrome(const GameContent& content);
    CGRect BannerRect(BannerAction action, CGSize canvas) const;
    void AppendSurroundMask(CGSize canvas, const CGRect& mapRect, std::vector<UIPart>& items) const;
    void AppendBannerTipItems(CGSize canvas, float uiScale, double time, std::vector<UIPart>& items);
    void AppendRolloverItems(double left, double top, double factor, std::vector<UIPart>& items);

    const OriginalUIStrings strings_;
    const SimsBitmapFont font_, tooltipFont_;
    int mode_ = 1, canvasWidth_ = 800, canvasHeight_ = 600;
    float houseScale_ = 1;
    bool pulsate_ = false;
    double frameDuration_ = 1;
    std::string music_;
    std::vector<UIImage> background_;  // top to bottom
    UIImage outerFill_, largeBackground_, rolloverBackground_, banner_, vacationMark_;
    float rolloverBackgroundOpacity_ = 0;
    std::vector<House> houses_;  // back to front for drawing
    std::vector<int> manifestOrder_;  // indices into houses_
    std::vector<Animation> animations_;
    std::vector<UIImage> balloonFrames_;
    std::map<BannerAction, UIImage> bannerButtons_;
    std::map<BannerAction, std::string> bannerTooltips_;
    std::map<BannerAction, bool> installedBannerActions_;
    bool importEnabled_ = false;
    std::vector<Family> families_;
    std::vector<Import> imports_;
    std::optional<int> hoveredHouse_;
    std::optional<BannerAction> hoveredBanner_, hoveredTipAction_;
    std::optional<RolloverCard> rolloverCache_;
    std::optional<Tip> bannerTip_;
    std::optional<double> bannerTipStartedAt_;
    bool bannerTipQuickTips_ = true;
    bool evictMode_ = false, rezoneMode_ = false;
    std::optional<Family> movingInFamily_;
    std::optional<double> startedAt_;  // of the animations: the first frame drawn
};

}  // namespace SimsSDL
