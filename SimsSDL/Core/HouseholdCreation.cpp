#include "Base/FloatClass.hpp"
#include "SimsSDL/Core/HouseholdCreation.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>

#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"
#include "SimsSimulation/HouseholdAppearancePreview.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"

namespace SimsSDL {

namespace {

// Rune.IsControl: the C0 and C1 controls.
bool IsControl(char32_t code) { return code < 0x20 || (code >= 0x7F && code <= 0x9F); }

bool ContainsControl(std::string_view text, bool allowNewline) {
    for (std::size_t at = 0; at < text.size();) {
        const char32_t code = Base::NextCodePoint(text, at);
        if (IsControl(code) && !(allowNewline && code == U'\n')) return true;
    }
    return false;
}

bool BlankOrWhitespace(std::string_view text) {
    for (std::size_t at = 0; at < text.size();) {
        const char32_t code = Base::NextCodePoint(text, at);
        const bool space = code == U' ' || (code >= 0x09 && code <= 0x0D) || code == 0x85 || code == 0xA0 ||
                           code == 0x1680 || (code >= 0x2000 && code <= 0x200A) || code == 0x2028 ||
                           code == 0x2029 || code == 0x202F || code == 0x205F || code == 0x3000;
        if (!space) return false;
    }
    return true;
}

bool IsValidCode(const std::string& code) {
    if (code.size() != 5 || (code[0] != 'm' && code[0] != 'f') || (code[1] != 'a' && code[1] != 'c')) return false;
    for (int i = 2; i < 5; i++)
        if (code[i] < 'a' || code[i] > 'z') return false;
    return true;
}

bool IsValidChoice(const std::optional<std::string>& choice) {
    return !choice || (!choice->empty() && choice->size() <= 128 && !ContainsControl(*choice, false));
}

bool IsValidPersonality(const std::vector<int>& personality) {
    int sum = 0;
    for (const int value : personality) {
        if (value < 0 || value > 1000 || value % 100 != 0) return false;
        sum += value;
    }
    return sum <= 2500;
}

}  // namespace

bool HouseholdCreationRequest::AllowsFamilyNameInput(std::string_view text) {
    static constexpr std::string_view filtered = "\\/|*?:<>\"'%()&;@!#,.";
    return std::none_of(text.begin(), text.end(), [](char c) { return filtered.find(c) != std::string_view::npos; });
}

bool HouseholdCreationRequest::CanInsert(std::string_view inserted, std::string_view current, TextField field) {
    if (inserted.empty()) return false;
    std::size_t limit = 0;
    switch (field) {
        case TextField::FamilyName:
            limit = 24;
            if (!AllowsFamilyNameInput(inserted)) return false;
            break;
        case TextField::FirstName: limit = 25; break;
        case TextField::Biography: limit = 2048; break;
    }
    if (ContainsControl(inserted, field == TextField::Biography)) return false;
    return current.size() + inserted.size() <= limit;
}

void HouseholdCreationRequest::Member::Validate() const {
    if (BlankOrWhitespace(Name) || Name.size() > 25 || ContainsControl(Name, false) || Bio.size() > 2048 ||
        ContainsControl(Bio, true) || !IsValidCode(Code) || (Skin != "lgt" && Skin != "med" && Skin != "drk") ||
        !IsValidChoice(HeadChoice) || !IsValidChoice(BodyChoice) || Personality.size() != 5 ||
        !IsValidPersonality(Personality) || (Zodiac && (*Zodiac < 1 || *Zodiac > 12)))
        throw ContentError("Invalid household member data");
}

void HouseholdCreationRequest::Validate() const {
    if (BlankOrWhitespace(FamilyName) || FamilyName.size() > 24 || !AllowsFamilyNameInput(FamilyName) ||
        ContainsControl(FamilyName, false) || Members.empty() || Members.size() > 8)
        throw ContentError("Invalid household name or member count");
    bool hasAdult = false;
    for (const auto& member : Members) {
        member.Validate();
        if (member.Code.size() >= 2 && member.Code[1] == 'a') hasAdult = true;
    }
    if (!hasAdult) throw ContentError("A household must contain at least one adult Sim");
}

HouseholdAppearanceCatalog HouseholdAppearanceCatalog::FromJson(const Base::Json& json) {
    const auto text = [&](const Base::Json& object, const char* name) {
        const auto* value = object.Find(name);
        return value && value->IsString() ? value->GetString() : std::string();
    };
    const auto choices = [&](const char* name) {
        std::vector<Choice> result;
        const auto* list = json.Find(name);
        if (list && list->IsArray())
            for (const auto& item : list->Items())
                result.push_back({text(item, "id"), text(item, "texture"), text(item, "bodyType")});
        return result;
    };
    HouseholdAppearanceCatalog catalog;
    catalog.Gender = text(json, "gender");
    catalog.Age = text(json, "age");
    catalog.Skin = text(json, "skin");
    catalog.Heads = choices("heads");
    catalog.Bodies = choices("bodies");
    return catalog;
}

std::optional<HouseholdAppearanceSelectionCache::Indices> HouseholdAppearanceSelectionCache::Selection(
    const std::string& gender, const std::string& age) const {
    const auto found = values_.find(gender + "/" + age);
    return found == values_.end() ? std::nullopt : std::optional<Indices>(found->second);
}

void HouseholdAppearanceSelectionCache::Remember(Indices indices, const std::string& gender, const std::string& age) {
    values_[gender + "/" + age] = indices;
}

std::optional<std::vector<int>> HouseholdPersonalityEditor::Step(const std::vector<int>& values, int trait,
                                                                 bool increasing) {
    if (values.size() != 5 || trait < 0 || trait >= static_cast<int>(values.size())) return std::nullopt;
    int total = 0;
    for (const int value : values) {
        if (value < 0 || value > 1000 || value % 100 != 0) return std::nullopt;
        total += value;
    }
    if (total > 2500) return std::nullopt;
    auto result = values;
    if (increasing) {
        if (result[trait] >= 1000 || total >= 2500) return std::nullopt;
        result[trait] += 100;
    } else {
        if (result[trait] <= 0) return std::nullopt;
        result[trait] -= 100;
    }
    return result;
}

void HouseholdAppearancePreview::Validate() const {
    if (SchemaVersion != 1 || Width != 1.0f || Height != 1.0f || Textures.empty() || Textures.size() > 32 ||
        Meshes.empty() || Meshes.size() > 32)
        throw ContentError("Invalid household appearance preview header");

    long long textureBudget = 128LL * 1024 * 1024;
    for (const auto& texture : Textures) {
        if (!IsValidTexture(texture)) throw ContentError("Invalid household preview texture");
        textureBudget -= static_cast<long long>(texture.Width) * texture.Height * 4;
        if (textureBudget < 0) throw ContentError("Household preview textures exceed the memory limit");
    }

    long long vertexCount = 0;
    for (const auto& mesh : Meshes) {
        const auto& vertices = mesh.Vertices;
        vertexCount += static_cast<long long>(vertices.size());
        if (mesh.Texture < 0 || mesh.Texture >= static_cast<int>(Textures.size()) || mesh.ObjectID != 0 ||
            !Base::IsFinite(mesh.Depth) || mesh.Layer != 1 || mesh.Roof.has_value() || mesh.Floor.has_value() ||
            mesh.Unlit == true || vertices.empty() || vertices.size() % 3 != 0 || vertexCount > 250'000)
            throw ContentError("Invalid household preview mesh");

        for (const auto& v : vertices) {
            if (!Base::IsFinite(v.X) || !Base::IsFinite(v.Y) || !Base::IsFinite(v.Z) || !Base::IsFinite(v.U) ||
                !Base::IsFinite(v.V) || !Base::IsFinite(v.NX) || !Base::IsFinite(v.NY) || !Base::IsFinite(v.NZ) ||
                !(v.X >= 0.0f && v.X <= 1.0f) || !(v.Y >= 0.0f && v.Y <= 1.0f) || !(v.Z >= 0.0f && v.Z <= 1.0f) ||
                std::fabs(v.U) > 16.0f || std::fabs(v.V) > 16.0f || std::fabs(v.NX) > 1.01f ||
                std::fabs(v.NY) > 1.01f || std::fabs(v.NZ) > 1.01f)
                throw ContentError("Invalid household preview vertex");
        }
    }
}

HouseholdAppearancePreview HouseholdAppearancePreview::FromJson(const Base::Json& json) {
    const auto number = [](const Base::Json& object, const char* name, bool required) -> float {
        const auto* member = object.Find(name);
        if (member == nullptr) {
            if (required) throw ContentError("Invalid household appearance preview header");
            return 0.0f;
        }
        const auto value = member->TrySingle();
        if (!value) throw ContentError("Invalid household appearance preview header");
        return *value;
    };
    const auto integer = [](const Base::Json& object, const char* name) -> int {
        const auto* member = object.Find(name);
        const auto value = member != nullptr ? member->TryInt32() : std::nullopt;
        if (!value) throw ContentError("Invalid household appearance preview header");
        return *value;
    };
    if (!json.IsObject()) throw ContentError("Invalid household appearance preview header");
    const auto* textureList = json.Find("textures");
    const auto* meshList = json.Find("meshes");
    if (textureList != nullptr && !textureList->IsArray()) throw ContentError("Invalid household appearance preview header");
    if (meshList != nullptr && !meshList->IsArray()) throw ContentError("Invalid household appearance preview header");

    std::vector<LotScene::Texture> textures;
    if (textureList != nullptr)
        for (const auto& item : textureList->Items()) {
            LotScene::Texture texture;
            const auto* file = item.Find("file");
            if (file == nullptr || !file->IsString()) throw ContentError("Invalid household preview texture");
            texture.File = file->GetString();
            texture.Width = integer(item, "width");
            texture.Height = integer(item, "height");
            if (const auto* encoding = item.Find("encoding"); encoding != nullptr && encoding->IsString())
                texture.Encoding = encoding->GetString();
            textures.push_back(std::move(texture));
        }
    LotScene::MeshList meshes;
    if (meshList != nullptr)
        for (const auto& item : meshList->Items()) {
            LotScene::Mesh mesh;
            mesh.Texture = integer(item, "texture");
            mesh.ObjectID = item.Find("objectID") != nullptr ? integer(item, "objectID") : 0;
            mesh.Depth = number(item, "depth", false);
            if (item.Find("layer") != nullptr) mesh.Layer = integer(item, "layer");
            const auto* vertices = item.Find("vertices");
            if (vertices == nullptr || !vertices->IsArray()) throw ContentError("Invalid household preview mesh");
            for (const auto& vertex : vertices->Items())
                mesh.Vertices.push_back({number(vertex, "x", true), number(vertex, "y", true), number(vertex, "z", true),
                                         number(vertex, "u", true), number(vertex, "v", true), number(vertex, "nx", true),
                                         number(vertex, "ny", true), number(vertex, "nz", true)});
            meshes.push_back(std::move(mesh));
        }
    return HouseholdAppearancePreview(integer(json, "schemaVersion"), number(json, "width", true),
                                      number(json, "height", true), std::move(textures), std::move(meshes),
                                      number(json, "previewScale", false), number(json, "maxProjectedY", false),
                                      number(json, "centerV", false));
}

std::pair<HouseholdAppearancePreview, std::vector<Base::Bytes>> HouseholdAppearancePreview::Load(const std::string& path) {
    using Assets = SimsSimulation::InMemorySessionAssets;
    using Direct = SimsSimulation::HouseholdAppearancePreview::DirectAppearancePreview;
    if (const auto direct = Assets::TryGetPayload<Direct>(path)) {
        std::vector<LotScene::Texture> textures;
        textures.reserve(direct->Textures.size());
        for (const auto& t : direct->Textures) textures.push_back({t.File, t.Width, t.Height, t.Encoding});

        LotScene::MeshList meshes;
        for (const auto& m : direct->Meshes) {
            LotScene::Mesh mesh;
            mesh.Texture = m.Texture;
            mesh.ObjectID = m.ObjectID;
            mesh.Depth = m.Depth;
            mesh.Vertices.reserve(m.Vertices.size());
            for (const auto& sv : m.Vertices) mesh.Vertices.push_back({sv.X, sv.Y, sv.Z, sv.U, sv.V, sv.Nx, sv.Ny, sv.Nz});
            mesh.Layer = m.Layer;
            meshes.push_back(std::move(mesh));
        }

        HouseholdAppearancePreview preview(1, 1.0f, 1.0f, std::move(textures), std::move(meshes), direct->PreviewScale,
                                           direct->MaxProjectedY, direct->CenterV);
        preview.Validate();
        std::vector<Base::Bytes> pixels;
        pixels.reserve(direct->Textures.size());
        for (std::size_t i = 0; i < direct->Textures.size(); i++)
            pixels.push_back(LotScene::DecodeTextureBytes(preview.Textures[i], *direct->Textures[i].Bytes));
        return {std::move(preview), std::move(pixels)};
    }

    Base::Bytes jsonBytes;
    std::string root;
    const auto parent = std::filesystem::path(path).parent_path().string();
    if (const auto stored = Assets::TryReadBytes(path)) {
        if (stored->size() > 16LL * 1024 * 1024) throw ContentError("Household appearance preview exceeds 16 MiB");
        jsonBytes = *stored;
        root = Assets::Canonicalize(parent.empty() ? "." : parent);
    } else {
        std::error_code error;
        const auto size = std::filesystem::file_size(path, error);
        if (error) throw Base::FileNotFoundException("Household appearance preview file not found: " + path);
        if (size > 16LL * 1024 * 1024) throw ContentError("Household appearance preview exceeds 16 MiB");
        jsonBytes = Base::ReadAllBytes(path);
        root = LotScene::ResolveRealPath(parent.empty() ? "." : parent);
    }

    auto preview = FromJson(Base::Json::Parse(std::string_view(reinterpret_cast<const char*>(jsonBytes.data()), jsonBytes.size())));
    preview.Validate();
    auto pixels = LotScene::ReadPixelsFromResolvedRoot(preview.Textures, root);
    return {std::move(preview), std::move(pixels)};
}

bool HouseholdAppearancePreview::IsValidTexture(const LotScene::Texture& texture) {
    const auto& file = texture.File;
    if (file.empty() || file.front() == '/' || file.find('\\') != std::string::npos || Base::Utf16Length(file) > 1024)
        return false;
    if (ContainsControl(file, false)) return false;

    std::size_t start = 0;
    while (true) {
        const auto slash = file.find('/', start);
        const auto component = file.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (component.empty() || component == "." || component == "..") return false;
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    return texture.Width > 0 && texture.Height > 0 && texture.Width <= 4096 && texture.Height <= 4096 &&
           (texture.Encoding == "bmp" || texture.Encoding == "tga" || texture.Encoding == "gsi");
}

}  // namespace SimsSDL
