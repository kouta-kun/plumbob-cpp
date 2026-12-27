#pragma once

// OriginalHouseholdCreationOverlay.cs: the "create a family" and "create a Sim" screens, drawn from the game's own
// bitmaps over the whole canvas (800 x 600, centred). Like the C#, it is not a UIOverlay: the controller asks for
// DrawItems and passes clicks and keys. The first BackgroundStripCount items of DrawItems are the base background, so
// the Sim previews can be put straight after them. Keys are the C#'s strings: "\x1b", "\t", "\r", "\n", U+F702 (left), U+F703 (right), U+F729
// (home), U+F72B (end), U+F728 (forward delete), "\x7f" or "\b" (backspace), else the text typed.
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "SimsSDL/Core/HouseholdCreation.hpp"
#include "SimsSDL/Core/Packs.hpp"
#include "SimsSDL/UI/BackgroundStrips.hpp"
#include "SimsSDL/UI/OriginalUIStrings.hpp"
#include "SimsSDL/UI/UIDraw.hpp"

namespace SimsSDL {

class OriginalHouseholdCreationOverlay {
public:
    using DrawItem = UIPart;

    struct AppearanceSelection {
        std::string Gender, Age, Skin, HeadChoice, BodyChoice;
        bool operator==(const AppearanceSelection&) const = default;
    };

    using SubmitCallback = std::function<void(const HouseholdCreationRequest&)>;
    using CancelCallback = std::function<void()>;
    using DeleteCallback = std::function<void(int)>;
    using AppearanceCatalogCallback = std::function<void(const std::string& gender, const std::string& age, const std::string& skin)>;
    using PreviewAppearanceCallback = std::function<void(const std::string& gender, const std::string& age,
                                                         const std::string& skin, const std::string& headChoice,
                                                         const std::string& bodyChoice)>;

    // Throws ContentError.
    explicit OriginalHouseholdCreationOverlay(const GameContent& content);

    bool Submitting = false;
    void BeginSubmission() { Submitting = true; }

    std::function<void(const std::string&)> PlaySound;
    std::function<void(std::function<void()>)> ConfirmUnspent;
    std::function<void()> ClearPreview;

    std::vector<DrawItem> DrawItems(CGSize canvas, float uiScale = 1);
    void Hover(CGPoint point, CGSize canvas, bool quickTips, float uiScale = 1);
    void ClearHover();
    std::vector<std::pair<std::string, CGRect>> Controls(CGSize canvas, float uiScale = 1) const;
    std::string ControlLabel(const std::string& key) const;
    static CGRect MemberSlot(int index);

    // Preview 0 is the Sim being made; Sim `index` of the family is preview index + 1.
    std::map<int, CGRect> PreviewRects(CGSize canvas, float uiScale = 1) const;
    std::map<int, AppearanceSelection> MemberPreviewSelections() const;
    bool ShowsFamilyPage() const { return page_ == Page::Family; }
    std::optional<CGRect> AppearancePreviewRect(CGSize canvas, float uiScale = 1) const;
    std::optional<AppearanceSelection> AppearancePreviewSelection() const;

    void Click(CGPoint point, CGSize canvas, const SubmitCallback& submit, const CancelCallback& cancel = {},
               const DeleteCallback& delete_ = {}, const AppearanceCatalogCallback& appearanceCatalog = {},
               const PreviewAppearanceCallback& previewAppearance = {}) {
        Click(point, canvas, 1.0f, submit, cancel, delete_, appearanceCatalog, previewAppearance);
    }
    void Click(CGPoint point, CGSize canvas, float uiScale, const SubmitCallback& submit,
               const CancelCallback& cancel = {}, const DeleteCallback& delete_ = {},
               const AppearanceCatalogCallback& appearanceCatalog = {},
               const PreviewAppearanceCallback& previewAppearance = {});
    void DeleteMember(int index);
    bool SubmitFamilyIfReady(const SubmitCallback& submit);
    bool Key(const std::string& key, const CancelCallback& cancel = {});
    void Failed(const std::string& message);
    void PreviewFailed(const std::string& message);
    void SetAppearanceCatalog(const HouseholdAppearanceCatalog& catalog);
    void ShowSimPreview();

private:
    struct Draft {
        std::string Name, Bio;
        bool Female = false, Child = false;
        std::string Skin = "med", BodyType = "fit";
        int HeadIndex = 0, BodyIndex = 0;
        std::optional<std::string> HeadChoice, BodyChoice;
        HouseholdAppearanceSelectionCache AppearanceSelections;
        std::vector<int> Personality{0, 0, 0, 0, 0};
        std::optional<int> Zodiac;

        std::string Code() const { return std::string(Female ? "f" : "m") + (Child ? "c" : "a") + BodyType; }
        HouseholdCreationRequest::Member ToMember() const {
            return {Name, Bio, Code(), Skin, Personality, HeadChoice, BodyChoice, Zodiac};
        }
        Draft Clone() const { return *this; }
    };

    enum class Page { Family, Sim };
    enum class Field { Family, Sim, Bio };
    enum class FontSlot { F8, F9, F10, F12, F14, F16 };
    struct ButtonSheet {
        UIImage Image;
        int Columns = 0;
    };
    struct Rgb {
        std::uint8_t R, G, B;
    };
    struct SimButtonSpec {
        const char* Key;
        const char* Sheet;
        double X, Y;
    };
    static const SimButtonSpec SimButtons[11];
    struct Transformed {
        double Left, Top, Factor;
    };

    static Transformed Transform(CGSize canvas, float uiScale = 1);
    const SimsBitmapFont& BitmapFont(FontSlot slot) const;
    std::optional<DrawItem> Button(const std::string& name, int frame, double x, double y, double left, double top,
                                   double factor) const;
    void AppendTileItems(std::vector<DrawItem>& items, const std::string& caption, CGRect rect, double left,
                         double top, double factor, bool enabled = true, bool pressed = false, bool hovered = false);
    CGRect DoneRect() const { return {100, 529, 200, tileButton_.Size.Height}; }
    CGRect CancelRect() const { return {500, 529, 200, tileButton_.Size.Height}; }
    const UIImage* Label(const std::string& value, FontSlot slot = FontSlot::F10, std::optional<Rgb> color = std::nullopt);

    bool HasFamilyName() const;
    bool HasSimName() const;
    bool CanFinishSim() const { return HasSimName() && draft_.HeadChoice && draft_.BodyChoice; }
    bool CanAddMember() const { return members_.size() < 8 && HasFamilyName(); }
    bool CanModifyMember() const { return selectedMember_ >= 0 && selectedMember_ < static_cast<int>(members_.size()); }
    bool CanFinishFamily() const;

    std::map<std::string, int, std::less<>> BuildTraitDictionary() const;
    static CGRect PersonalityRow(int index);
    int RemainingPoints() const;
    std::optional<CGRect> SimButtonRect(const SimButtonSpec& control) const;
    int SimButtonFrame(const std::string& key) const;
    std::optional<DrawItem> RolloverTooltip(double left, double top, double factor);

    const std::string& CurrentFieldText() const;
    void SetCurrentFieldText(std::string value);
    void EditCurrentField(const std::string& key);
    std::string WithCaret(const std::string& value) const;
    void ResetAppearance(const AppearanceCatalogCallback& requestAppearance);
    void RequestCurrentAppearance(const AppearanceCatalogCallback& requestAppearance);
    void RequestPreviewForCurrentSelection(const PreviewAppearanceCallback& requestPreview);
    void CycleHead(int offset);
    void CycleBody(int offset);
    void RememberCurrentAppearance();
    void RestoreCachedAppearanceIndices();

    OriginalUIStrings strings_;
    SimsBitmapFont font_, font8_, font9_, font12_, font14_, font16_, tooltipFont_;
    FontSlot traitSlot_;
    UIImage outerFill_, tileButton_;
    BackgroundStrips familyBackground_, simBackground_;
    std::map<std::string, ButtonSheet> buttonSheets_;
    std::map<std::string, UIImage> textImages_;
    std::vector<Draft> members_;
    std::map<std::string, UIImage> rolloverTipCache_;

    Page page_ = Page::Family;
    Field field_ = Field::Family;
    std::string familyName_;
    Draft draft_;
    std::optional<HouseholdAppearanceCatalog> appearanceCatalog_;
    std::optional<int> editingMember_;
    int selectedMember_ = -1;
    int caretOffset_ = 0;
    std::string error_;
    std::optional<std::string> rolloverTipText_;
    CGPoint rolloverTipAnchor_{0, 0};
    std::optional<double> rolloverTipStartedAt_;
    bool rolloverTipQuickTips_ = true;
    std::optional<std::string> hoveredControl_, pressedControl_;
    bool quickTips_ = true;
};

}  // namespace SimsSDL
