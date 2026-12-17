#pragma once

// Core/HouseholdCreation.cs: what the family creation screen collects and the server checks, and the meshes of the
// Sim picture beside it.
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Base/Json.hpp"
#include "Base/Memory.hpp"
#include "SimsSDL/Core/LotScene.hpp"

namespace SimsSDL {

class HouseholdCreationRequest {
public:
    enum class TextField { FamilyName, FirstName, Biography };

    // No character that is filtered from a family name (it becomes a folder name).
    static bool AllowsFamilyNameInput(std::string_view text);
    // Whether `inserted` fits after `current`: the byte limits of the field (24, 25, 2048) and no control characters
    // (a new line is fine in a biography).
    static bool CanInsert(std::string_view inserted, std::string_view current, TextField field);

    struct Member {
        std::string Name, Bio, Code, Skin;
        std::vector<int> Personality;
        std::optional<std::string> HeadChoice, BodyChoice;
        std::optional<int> Zodiac;

        // Throws ContentError.
        void Validate() const;
        bool operator==(const Member&) const = default;
    };

    std::string FamilyName;
    std::vector<Member> Members;

    // Throws ContentError.
    void Validate() const;
    bool operator==(const HouseholdCreationRequest&) const = default;
};

class HouseholdAppearanceCatalog {
public:
    struct Choice {
        std::string Id, Texture, BodyType;
        bool operator==(const Choice&) const = default;
    };

    std::string Gender, Age, Skin;
    std::vector<Choice> Heads, Bodies;

    // The server's "appearanceCatalog" answer (keys gender, age, skin, heads, bodies; each choice id, texture and
    // optionally bodyType). Throws on a missing field.
    static HouseholdAppearanceCatalog FromJson(const Base::Json& json);
    bool operator==(const HouseholdAppearanceCatalog&) const = default;
};

// The head and body last chosen for each gender and age.
class HouseholdAppearanceSelectionCache {
public:
    struct Indices {
        int Head = 0, Body = 0;
        bool operator==(const Indices&) const = default;
    };

    std::optional<Indices> Selection(const std::string& gender, const std::string& age) const;
    void Remember(Indices indices, const std::string& gender, const std::string& age);
    // The index kept inside `count` choices, or -1 when there are none.
    static int Sanitized(int index, int count) { return count > 0 ? std::min(std::max(0, index), count - 1) : -1; }
    bool operator==(const HouseholdAppearanceSelectionCache&) const = default;

private:
    std::map<std::string, Indices> values_;
};

class HouseholdPersonalityEditor {
public:
    // The five trait values (0 to 1000 in steps of 100, 2500 in all) with one trait raised or lowered by 100; none when
    // that is not allowed or the values are not valid.
    static std::optional<std::vector<int>> Step(const std::vector<int>& values, int trait, bool increasing);
};

// The Sim picture of the family creation screen: a few textured meshes the server posed for the chosen head and outfit.
class HouseholdAppearancePreview {
public:
    int SchemaVersion = 0;
    float Width = 0, Height = 0;
    std::vector<LotScene::Texture> Textures;
    std::vector<LotScene::Mesh> Meshes;
    float PreviewScale = 0, MaxProjectedY = 0, CenterV = 0;

    HouseholdAppearancePreview() = default;
    HouseholdAppearancePreview(int schemaVersion, float width, float height, std::vector<LotScene::Texture> textures,
                               std::vector<LotScene::Mesh> meshes, float previewScale = 0, float maxProjectedY = 0,
                               float centerV = 0)
        : SchemaVersion(schemaVersion), Width(width), Height(height), Textures(std::move(textures)),
          Meshes(std::move(meshes)), PreviewScale(previewScale), MaxProjectedY(maxProjectedY), CenterV(centerV) {}

    // Throws ContentError.
    void Validate() const;
    // The answer's "file" read from memory or disk, validated, with the decoded pixels of each texture. Throws
    // ContentError (or FileNotFoundException).
    static std::pair<HouseholdAppearancePreview, std::vector<Base::Bytes>> Load(const std::string& path);
    // The document the server writes (keys schemaVersion, width, height, textures, meshes, previewScale, maxProjectedY,
    // centerV). Throws ContentError where something is missing.
    static HouseholdAppearancePreview FromJson(const Base::Json& json);

private:
    static bool IsValidTexture(const LotScene::Texture& texture);
};

}  // namespace SimsSDL
