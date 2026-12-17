#pragma once

// MERGE: TEMPORARY, written by the controller-glue branch (port/hh-glue) so that it builds before the real
// UI/OriginalHouseholdCreationOverlay.{hpp,cpp} and the renderer's appearance preview have been merged. The
// coordinator deletes this file at merge, includes "SimsSDL/UI/OriginalHouseholdCreationOverlay.hpp" in its place
// (LiveController.hpp) and fixes the few calls listed in the branch report. Nothing here draws or does anything.
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>

#include "SimsSDL/Core/HouseholdCreation.hpp"
#include "SimsSDL/Core/Packs.hpp"
#include "SimsSDL/LotRenderer.hpp"
#include "SimsSDL/UI/UIOverlay.hpp"

namespace SimsSDL {



class OriginalHouseholdCreationOverlay : public UIOverlay {
public:
    struct PreviewSelection {
        std::string Gender, Age, Skin, HeadChoice, BodyChoice;
    };
    using SubmitFn = std::function<void(const HouseholdCreationRequest&)>;

    explicit OriginalHouseholdCreationOverlay(GameContent&) {}

    std::function<void(const std::string&)> PlaySound;
    std::function<void(std::function<void()>)> ConfirmUnspent;
    std::function<void()> ClearPreview;

    bool Submitting() const { return false; }
    void BeginSubmission() {}
    bool ShowsFamilyPage() const { return false; }
    void Click(CGPoint, CGSize, float, SubmitFn, std::function<void()>, std::function<void(int)>,
               std::function<void(const std::string&, const std::string&, const std::string&)>,
               std::function<void(const std::string&, const std::string&, const std::string&, const std::string&,
                                  const std::string&)>) {}
    using UIOverlay::Hover;  // the C# Hover below overloads the virtual one (-Woverloaded-virtual)
    void Hover(CGPoint, CGSize, bool, float) {}
    bool Key(const std::string&, std::function<void()> = nullptr) { return false; }
    bool SubmitFamilyIfReady(SubmitFn) { return false; }
    void DeleteMember(int) {}
    void Failed(const std::string&) {}
    void PreviewFailed(const std::string&) {}
    void SetAppearanceCatalog(const HouseholdAppearanceCatalog&) {}
    std::optional<PreviewSelection> AppearancePreviewSelection() const { return std::nullopt; }
    std::map<int, PreviewSelection> MemberPreviewSelections() const { return {}; }

    void Draw(const UIFrame&, std::vector<UIDraw>&) override {}
};

// MERGE: the renderer's preview (port/hh-preview). LiveController::LoadAppearancePreview and ClearAppearancePreview call
// these two; at merge call renderer.LoadAppearancePreview(previewJsonPath, key) and renderer.ClearAppearancePreview(key)
// (an empty key clears every preview) instead.
namespace HouseholdPreviewStubs {
inline void Load(LotRenderer&, const std::string& /*previewJsonPath*/, int /*key*/) {
    throw std::runtime_error("the appearance preview is not merged yet");
}
inline void Clear(LotRenderer&, std::optional<int> /*key*/) {}
}  // namespace HouseholdPreviewStubs

}  // namespace SimsSDL
