#pragma once

// HouseholdAppearance.cs: the head and clothing choices installed for a new Sim, and the Sim's body strings.
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/Memory.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/CharacterSearchPath.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/StringTable.hpp"

namespace SimsSimulation {

struct AppearanceChoice {
    std::string Id;
    std::string Texture;
    std::string BodyType;
    std::string Replacement;
};

struct AppearanceCatalog {
    std::string Gender;
    std::string Age;
    std::string Skin;
    std::vector<AppearanceChoice> Heads;
    std::vector<AppearanceChoice> Bodies;
};

class HouseholdAppearance {
public:
    // Texture names, looked up without case; the value is the name as installed.
    using TextureSet = Base::Dictionary<std::string, std::string, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual>;

    static AppearanceCatalog Catalog(const std::string& game, const SimsEngine::Content::ObjectRegistry* registry,
                                     const std::string& gender, const std::string& age, const std::string& skin);
    static Base::Bytes BuildCharacterBodyStrings(const SimsEngine::Formats::StringTable* templateTable, const std::string& game,
                                                 const SimsEngine::Content::ObjectRegistry* registry, bool isChild, bool isFemale,
                                                 const std::optional<std::string>& bodyChoice,
                                                 const std::optional<std::string>& headChoice, const std::string& skin);
    static std::optional<std::string> ResolveSuit(const std::optional<std::string>& choice,
                                                  const std::vector<AppearanceChoice>* catalogChoices, const std::string& bindingKey);
    static std::vector<AppearanceChoice> MakeChoices(const std::string& item, const std::string& skin,
                                                     const std::vector<std::string>& textures, bool body);
    static std::optional<std::string> TryReadEmbeddedMeshTexture(const SimsEngine::Content::CharacterSearchPath& skinsPath,
                                                                 const SimsEngine::Content::CharacterSearchPath* animationPath,
                                                                 const std::string& meshName, const TextureSet& textureSet);
    static std::string StripSkinToneSuffix(const std::string& value);
    static bool ContainsRequiredStringsInOrder(const std::string& value, const std::string& first, const std::string& second);
    static bool IsHeadSuitEligible(const std::string& item) { return item.size() < 2 || (item[1] != 't' && item[1] != 'T'); }
};

}  // namespace SimsSimulation
