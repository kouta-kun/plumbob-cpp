#include "SimsSimulation/SimOutfits.hpp"

#include <algorithm>
#include <array>

#include "Base/Exceptions.hpp"
#include "Base/Number.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/FanRainwear.hpp"
#include "SimsEngine/Simulation/FanSeasons.hpp"
#include "SimsEngine/Simulation/WardrobeSuitService.hpp"
#include "SimsEngine/World/MaterialFiles.hpp"
#include "SimsSimulation/HouseholdAppearancePreview.hpp"

using namespace SimsEngine::Simulation;
using Base::Json;
using SimsEngine::Formats::ResourceType;
using SimsEngine::World::MaterialFiles::ToLowerInvariant;

namespace SimsSimulation {

namespace {

constexpr std::array<const char*, 6> CollectionCodes = {"b", "f", "s", "l", "w", "h"};

float Flat(float, float) { return 0.f; }

// Restores what a preview changes on the person.
struct PersonRestore {
    XPerson* Person;
    std::optional<SimsEngine::Formats::PersonCharacter> Presentation;
    std::int16_t Outfit;
    std::int16_t TryOn;
    explicit PersonRestore(XPerson* person)
        : Person(person),
          Presentation(person->PresentationCharacter),
          Outfit((*person)[PersonData::CurrentOutfit]),
          TryOn((*person)[PersonData::CostumeTrunkOffsetHouseParty]) {}
    ~PersonRestore() {
        (*Person)[PersonData::CurrentOutfit] = Outfit;
        (*Person)[PersonData::CostumeTrunkOffsetHouseParty] = TryOn;
        Person->PresentationCharacter = std::move(Presentation);
    }
};

const SimsEngine::Formats::PersonCharacter& SavedCharacterOf(const XPerson& person) {
    if (!person.SavedCharacter)
        throw Base::InvalidDataException("Sim " + std::to_string(person.Id) + " has no saved character state");
    return *person.SavedCharacter;
}

}  // namespace

SimOutfits::SimOutfits(const std::string& game, std::shared_ptr<SimsEngine::Content::ObjectRegistry> registry, std::uint8_t language)
    : game_(game), registry_(std::move(registry)), language_(language), geometry_(AvatarSceneGeometry::For(game, registry_.get())) {}

SimOutfits::Context SimOutfits::Find(SimulationWorld& world, const SimulationDialogRecord* dialog) const {
    if (dialog == nullptr) {
        for (auto record = world.DialogRecords.rbegin(); record != world.DialogRecords.rend(); ++record) {
            if (!(*record)->Visible || ((*record)->Kind != 6 && (*record)->Kind != 9)) continue;
            dialog = record->get();
            break;
        }
        if (dialog == nullptr) throw Base::InvalidOperationException("No wardrobe or pet-choice dialog is waiting");
    }
    if (dialog->Kind == 9) {
        auto* pet = dynamic_cast<XPerson*>(dialog->Icon != nullptr ? dialog->Icon : dialog->Owner);
        if (pet == nullptr) throw Base::InvalidOperationException("Pet-choice dialog has no pet stack object");
        const int genderMode = WardrobeSuitService::ResolvePersonGenderMode(registry_, language_, pet);
        std::int16_t type;
        if (genderMode == 2 || genderMode == 3) {
            type = -1;
        } else if (genderMode == 4 || genderMode == 5) {
            type = -2;
        } else {
            const auto gender = (*pet)[PersonData::Gender];
            if ((gender & 2) != 0) type = -1;
            else if ((gender & 4) != 0) type = -2;
            else throw Base::InvalidOperationException("Pet-choice dialog stack object is not a cat or dog");
        }
        return {pet, true, type, type == -1 ? "dog" : "cat", ""};
    }

    auto* person = dynamic_cast<XPerson*>(dialog->Owner);
    if (person == nullptr) throw Base::InvalidOperationException("Wardrobe dialog owner is not a Sim");
    const std::int16_t outfitType = person->Temporaries.at(0);
    if ((outfitType == FanRainwear::ClothingTypeRaincoat || outfitType == FanRainwear::ClothingTypeUmbrella) &&
        FanSeasons::IsInstalled(registry_.get()))
        return {person, false, outfitType, "", ""};
    if (outfitType < 0 || outfitType >= static_cast<int>(CollectionCodes.size()))
        throw Base::InvalidOperationException("Wardrobe collection " + std::to_string(outfitType) +
                                              " is outside the Sims.exe clothes table");
    const auto strings = BodyStrings(person);
    if (strings.size() <= 14 || Base::Utf16Length(strings[1]) <= 4)
        throw Base::InvalidDataException("Sim object has incomplete wardrobe body strings");
    const auto encodedType = strings[1].substr(4);
    const auto simType = encodedType.substr(0, encodedType.find('_'));
    const std::string skin(Base::Trim(strings[14]));
    if (simType.empty() || skin.empty()) throw Base::InvalidDataException("Sim object has incomplete wardrobe type or skin data");
    return {person, false, outfitType, ToLowerInvariant(simType), ToLowerInvariant(skin)};
}

std::vector<SimOutfits::Choice> SimOutfits::Choices(const Context& context) const {
    if (IsFanType(context)) return FanChoices(context);
    std::vector<Choice> choices;
    for (const auto& choice :
         WardrobeSuitService::GetChoices(registry_, language_, context.Subject, context.Pet, context.OutfitType, game_))
        choices.push_back({choice.Appearance, choice.BodyTexture, choice.HandTexture, static_cast<int>(choices.size())});
    return choices;
}

int SimOutfits::StartIndex(const Context& context, const std::vector<Choice>& choices) const {
    if (!IsFanType(context) || choices.empty()) return 0;
    auto* person = context.Subject;
    int current = 0;
    if (context.OutfitType == FanRainwear::ClothingTypeUmbrella) {
        current = person->PersonData.at(FanRainwear::UmbrellaField);
    } else if (const auto catalog = WardrobeSuitService::FanCatalog(registry_)) {
        if (const auto coat = FanRainwear::Resolve(FanRainwear::WearerOf(person), *catalog)) current = coat->Code();
    }
    for (std::size_t i = 0; i < choices.size(); i++)
        if (choices[i].Value == current) return static_cast<int>(i);
    return 0;
}

bool SimOutfits::IsFanType(const Context& context) {
    return !context.Pet &&
           (context.OutfitType == FanRainwear::ClothingTypeRaincoat || context.OutfitType == FanRainwear::ClothingTypeUmbrella) &&
           context.SimType.empty();
}

std::vector<SimOutfits::Choice> SimOutfits::FanChoices(const Context& context) const {
    std::vector<Choice> choices;
    const auto catalog = WardrobeSuitService::FanCatalog(registry_);
    if (!catalog) return choices;
    if (context.OutfitType == FanRainwear::ClothingTypeUmbrella) {
        for (int design = 1; design < static_cast<int>(FanRainwear::UmbrellaSuits.size()); design++)
            if (catalog->HasSuit(FanRainwear::UmbrellaSuits[design]))
                choices.push_back({FanRainwear::UmbrellaSuits[design], "", "", design});
        return choices;
    }
    const auto wearer = FanRainwear::WearerOf(context.Subject);
    for (const int code : FanRainwear::InstalledCodes(wearer, *catalog))
        choices.push_back({"seasons-rain" + std::to_string(code / 10), "", "", code});
    return choices;
}

Json SimOutfits::FanPreview(const std::string& session, const Context& context, const Choice& choice) {
    auto* person = context.Subject;
    const PersonRestore restore(person);
    const auto character = SavedCharacterOf(*person);
    if (context.OutfitType == FanRainwear::ClothingTypeUmbrella) {
        (*person)[PersonData::CurrentOutfit] = 0;
        auto presentation = character;
        constexpr std::string_view umbrella = "suit-seasons-umbrella";
        std::erase_if(presentation.ExtraParts, [&](const auto& part) {
            return Base::EqualsOrdinalIgnoreCase(std::string_view(part.first).substr(0, umbrella.size()), umbrella);
        });
        presentation.ExtraParts.emplace_back(choice.Appearance + ".apr", "");
        person->PresentationCharacter = std::move(presentation);
    } else {
        (*person)[PersonData::CurrentOutfit] = FanRainwear::Outfit;
        (*person)[PersonData::CostumeTrunkOffsetHouseParty] = static_cast<std::int16_t>(FanRainwear::TryOnBase + choice.Value);
        person->PresentationCharacter = character;
    }
    const auto nativeParts = geometry_->Build(person, 1, 0, Flat, LotCamera(0, 128, 128));
    return HouseholdAppearancePreview::Write(session, nativeParts);
}

Json SimOutfits::Preview(const std::string& session, const Context& context, int index) {
    const auto choices = Choices(context);
    if (index < 0 || index >= static_cast<int>(choices.size())) throw Base::ArgumentException("Outfit index is out of range");
    const auto& choice = choices[index];
    if (IsFanType(context)) return FanPreview(session, context, choice);
    auto* person = context.Subject;
    const PersonRestore restore(person);
    const auto character = SavedCharacterOf(*person);
    auto parts = character.Parts.size() >= 5 ? character.Parts : std::vector<SimsEngine::Formats::PersonCharacter::Pair>(5);
    parts[0] = {choice.Appearance + ".apr", "BODY=" + choice.BodyTexture};
    if (!context.Pet) {
        const int genderMode = WardrobeSuitService::ResolvePersonGenderMode(registry_, language_, person);
        const auto age = (*person)[PersonData::PersonAge];
        const bool isChild = age > 0 && age < 18;
        const std::string code = isChild ? "u"
                                 : genderMode == 0 ? "m"
                                 : genderMode == 1 ? "f"
                                 : (context.SimType.size() > 1 && context.SimType[1] == 'a' ? context.SimType.substr(0, 1) : "u");
        const auto handTex = !choice.HandTexture.empty() ? "huao" + choice.HandTexture : "huao" + context.Skin;
        parts[2] = {"h" + code + "lo.apr", "HAND=" + handTex};
        parts[3] = {"h" + code + "ro.apr", "HAND=" + handTex};
    }
    (*person)[PersonData::CurrentOutfit] = 0;
    auto presentation = character;
    presentation.Parts = std::move(parts);
    person->PresentationCharacter = std::move(presentation);
    const auto nativeParts = geometry_->Build(person, 1, 0, Flat, LotCamera(0, 128, 128));
    return HouseholdAppearancePreview::Write(session, nativeParts);
}

std::vector<std::string> SimOutfits::BodyStrings(XPerson* person) const {
    const auto entry = person->TypeRecord ? registry_->Find(static_cast<std::uint32_t>(person->TypeRecord->Key)) : nullptr;
    if (!entry) throw Base::InvalidDataException("Wardrobe Sim object definition is unavailable");
    const auto id = entry->Definition[SimsEngine::Formats::ObjdField::BodyStringsId];
    const auto* chunk = entry->File->Find(ResourceType::Str, id);
    if (chunk == nullptr) throw Base::InvalidDataException("Wardrobe Sim body strings are missing");
    return SimsEngine::Formats::StringTable::Read(*entry->File, *chunk).ForLanguage(language_);
}

}  // namespace SimsSimulation
