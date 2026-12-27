#include "Base/FloatClass.hpp"
#include "SimsSimulation/HouseholdAppearancePreview.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "Base/Sha256.hpp"
#include "Base/Text.hpp"
#include "SimsSimulation/HouseholdAppearance.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/LotCamera.hpp"
#include "SimsSimulation/SimPortrait.hpp"

using Base::Json;
using SimsEngine::Content::ObjectRegistry;
using SimsEngine::Simulation::ObjectData;
using SimsEngine::Simulation::PersonData;
using SimsEngine::Simulation::XObject;
using SimsEngine::Simulation::XPerson;

namespace SimsSimulation {

namespace {

using PreviewVertex = HouseholdAppearancePreview::PreviewVertex;
using Direct = HouseholdAppearancePreview::DirectAppearancePreview;

bool EndsWithApr(const std::string& value) {
    return value.size() >= 4 && Base::EqualsOrdinalIgnoreCase(std::string_view(value).substr(value.size() - 4), ".apr");
}

Json Document(const Direct& preview) {
    Json textures = Json::Array();
    for (const auto& texture : preview.Textures)
        textures.Add(Json::Object(
            {{"file", texture.File}, {"width", texture.Width}, {"height", texture.Height}, {"encoding", texture.Encoding}}));
    Json meshes = Json::Array();
    for (const auto& mesh : preview.Meshes) {
        Json vertices = Json::Array();
        for (const auto& v : mesh.Vertices)
            vertices.Add(Json::Object({{"x", v.X}, {"y", v.Y}, {"z", v.Z}, {"u", v.U}, {"v", v.V}, {"nx", v.Nx}, {"ny", v.Ny}, {"nz", v.Nz}}));
        meshes.Add(Json::Object({{"texture", mesh.Texture},
                                 {"objectID", mesh.ObjectID},
                                 {"depth", mesh.Depth},
                                 {"vertices", std::move(vertices)},
                                 {"layer", mesh.Layer}}));
    }
    return Json::Object({{"schemaVersion", 1},
                         {"width", 1.f},
                         {"height", 1.f},
                         {"textures", std::move(textures)},
                         {"meshes", std::move(meshes)},
                         {"previewScale", preview.PreviewScale},
                         {"maxProjectedY", preview.MaxProjectedY},
                         {"centerV", preview.CenterV}});
}

Base::Bytes Utf8(const std::string& text) { return Base::Bytes(text.begin(), text.end()); }

Json EmitPreview(const std::string& session, Direct preview) {
    const auto directory = Base::Path::Combine(session, "cas-preview");
    const auto path = Base::Path::Combine(directory, "preview.json");
    const auto result = Json::Object({{"file", "cas-preview/preview.json"},
                                      {"schemaVersion", 1},
                                      {"meshes", static_cast<int>(preview.Meshes.size())},
                                      {"textures", static_cast<int>(preview.Textures.size())}});
    if (InMemorySessionAssets::IsInMemoryPath(path)) {
        const auto direct = std::make_shared<const Direct>(std::move(preview));
        InMemorySessionAssets::StoreScene<Direct>(path, direct, [direct, directory] {
            for (const auto& texture : direct->Textures)
                InMemorySessionAssets::StoreFile(Base::Path::Combine(directory, texture.File), *texture.Bytes);
            return Utf8(Document(*direct).ToString());
        });
        return result;
    }

    Base::CreateDirectory(Base::Path::Combine(directory, "textures"));
    for (const auto& texture : preview.Textures) Base::WriteAllBytes(Base::Path::Combine(directory, texture.File), *texture.Bytes);

    const auto temporary = path + ".tmp";
    try {
        Base::WriteAllBytes(temporary, Utf8(Document(preview).ToString()));
        Base::MoveFile(temporary, path, true);
    } catch (...) {
        Base::DeleteFile(temporary);
        throw;
    }
    return result;
}

Json WritePortrait(const std::string& session, Base::Bytes bitmap) {
    const auto hash = Base::Sha256::ToHex(Base::Sha256::Hash(bitmap));
    Direct preview;
    preview.Textures.push_back({"textures/" + hash + ".bmp", 35, 41, "bmp", std::make_shared<const Base::Bytes>(std::move(bitmap))});
    preview.Meshes.push_back({0,
                              0,
                              0.5f,
                              {{0.075f, 0.05f, 0.5f, 0, 0, 0, 0, 1},
                               {0.925f, 0.05f, 0.5f, 1, 0, 0, 0, 1},
                               {0.925f, 0.95f, 0.5f, 1, 1, 0, 0, 1},
                               {0.075f, 0.05f, 0.5f, 0, 0, 0, 0, 1},
                               {0.925f, 0.95f, 0.5f, 1, 1, 0, 0, 1},
                               {0.075f, 0.95f, 0.5f, 0, 1, 0, 0, 1}},
                              1});
    return EmitPreview(session, std::move(preview));
}

}  // namespace

std::unique_ptr<XPerson> HouseholdAppearancePreview::CreatePreviewPerson(const std::string& game, const ObjectRegistry* registry,
                                                                         const std::string& gender, const std::string& age,
                                                                         const std::string& skin, const std::string& headChoice,
                                                                         const std::string& bodyChoice) {
    const auto catalog = HouseholdAppearance::Catalog(game, registry, gender, age, skin);
    const auto single = [](const std::vector<AppearanceChoice>& choices, const std::string& id) -> const AppearanceChoice* {
        const AppearanceChoice* found = nullptr;
        for (const auto& choice : choices) {
            if (!Base::EqualsOrdinalIgnoreCase(choice.Id, id)) continue;
            if (found != nullptr) throw Base::InvalidOperationException("Sequence contains more than one matching element");
            found = &choice;
        }
        return found;
    };
    const auto* body = single(catalog.Bodies, bodyChoice);
    if (body == nullptr) throw Base::ArgumentException("Selected clothing is not available for this Sim's gender, age and skin");
    const auto* head = single(catalog.Heads, headChoice);
    if (head == nullptr) throw Base::ArgumentException("Selected head is not available for this Sim's gender, age and skin");

    const auto headItem = head->Id.substr(0, head->Id.find('|'));
    const auto bodyItem = body->Id.substr(0, body->Id.find('|'));

    const bool child = age == "child";
    const std::string code = child ? "u" : !gender.empty() && (gender[0] == 'm' || gender[0] == 'M') ? "m" : "f";
    const auto handTexture = "huao" + skin;

    SimsEngine::Formats::PersonCharacter character;
    character.Parts = {
        {EndsWithApr(bodyItem) ? bodyItem : bodyItem + ".apr", "BODY=" + body->Texture},
        {"", ""},
        {"h" + code + "lo.apr", handTexture},
        {"h" + code + "ro.apr", handTexture},
        {EndsWithApr(headItem) ? headItem : headItem + ".apr", "HEAD-HEAD=" + head->Texture},
    };
    character.Names = {"", "", ""};
    character.Value0x190 = 3;
    character.Values = std::vector<float>(9);
    auto person = std::make_unique<XPerson>(std::int16_t{1}, std::vector<std::int16_t>(XObject::DefinitionCount));
    person->SavedCharacter = std::move(character);
    person->Position = {64 * 16, 64 * 16, 1};
    (*person)[PersonData::PersonAge] = static_cast<std::int16_t>(child ? 9 : 27);
    (*person)[ObjectData::Direction] = 3;
    return person;
}

Json HouseholdAppearancePreview::Export(const std::string& session, const std::string& game, const ObjectRegistry* registry,
                                        const std::string& gender, const std::string& age, const std::string& skin,
                                        const std::string& headChoice, const std::string& bodyChoice, bool portrait) {
    const auto person = CreatePreviewPerson(game, registry, gender, age, skin, headChoice, bodyChoice);
    const bool child = age == "child";
    const auto geometry = AvatarSceneGeometry::For(game, registry);
    const auto flat = [](float, float) { return 0.f; };
    struct Forgetter {
        AvatarSceneGeometry& Geometry;
        XPerson* Person;
        ~Forgetter() { Geometry.Forget(Person); }
    } forget{*geometry, person.get()};
    if (portrait) {
        const auto headMeshes = geometry->BuildHeadMeshes(person.get(), 1, 0, flat, LotCamera(0, 128, 128));
        return WritePortrait(session, SimPortrait::FaceBitmap(headMeshes));
    }
    const auto nativeParts = geometry->Build(person.get(), 1, 0, flat, LotCamera(0, 128, 128));
    std::size_t vertices = 0;
    for (const auto& part : nativeParts) vertices += part.Vertices->size();
    if (nativeParts.empty() || vertices > 250'000)
        throw Base::InvalidDataException("The selected Sim appearance produced invalid preview geometry");

    return Write(session, nativeParts, child);
}

Json HouseholdAppearancePreview::Write(const std::string& session, const std::vector<AvatarSceneGeometry::Part>& parts, bool child) {
    // Enumerable.Min and Max over floats: a NaN wins the minimum and never the maximum.
    float minX = 0, maxX = 0, minY = 0, maxY = 0;
    bool any = false;
    const auto min = [](float& current, float value) {
        if (value < current || Base::IsNaN(value)) current = value;
    };
    const auto max = [](float& current, float value) {
        if (value > current || Base::IsNaN(current)) current = value;
    };
    for (const auto& part : parts) {
        for (const auto& vertex : *part.Vertices) {
            if (!any) {
                minX = maxX = vertex.X;
                minY = maxY = vertex.Y;
                any = true;
                continue;
            }
            min(minX, vertex.X);
            max(maxX, vertex.X);
            min(minY, vertex.Y);
            max(maxY, vertex.Y);
        }
    }
    if (!any) throw Base::InvalidOperationException("Sequence contains no elements");
    const float rangeX = maxX - minX;
    const float rangeY = maxY - minY;
    if (!Base::IsFinite(rangeX) || !Base::IsFinite(rangeY) || rangeX <= 0 || rangeY <= 0)
        throw Base::InvalidDataException("The selected Sim appearance has invalid preview bounds");
    const float maxHeight = child ? 0.72f : 0.94f;
    const float scale = std::min(0.88f / rangeX, maxHeight / rangeY);
    const float centerX = (minX + maxX) / 2;
    float minV = std::numeric_limits<float>::infinity();
    float maxV = -std::numeric_limits<float>::infinity();
    for (const auto& part : parts) {
        for (const auto& pv : *part.Vertices) {
            const float vCoord = (((0.62f - pv.Z) / 0.003f) + 0.0204124145f * (pv.Y - 158.f)) / 1.32659863f;
            if (vCoord < minV) minV = vCoord;
            if (vCoord > maxV) maxV = vCoord;
        }
    }
    const float centerV = Base::IsFinite(minV) && Base::IsFinite(maxV) ? 0.5f * (minV + maxV) : 0.f;

    Direct preview;
    preview.PreviewScale = scale;
    preview.MaxProjectedY = maxY;
    preview.CenterV = centerV;
    std::unordered_map<std::string, int> textureIndices;
    for (const auto& part : parts) {
        const auto key = Base::Sha256::ToHex(Base::Sha256::Hash(*part.Texture));
        const auto [found, added] = textureIndices.try_emplace(key, static_cast<int>(preview.Textures.size()));
        if (added)
            preview.Textures.push_back({"textures/" + key + "." + part.Encoding, part.Width, part.Height, part.Encoding, part.Texture});
        std::vector<PreviewVertex> vertices;
        vertices.reserve(part.Vertices->size());
        for (const auto& vertex : *part.Vertices)
            vertices.push_back({0.5f + (vertex.X - centerX) * scale, 0.97f - (maxY - vertex.Y) * scale, vertex.Z, vertex.U, vertex.V,
                                vertex.Nx, vertex.Ny, vertex.Nz});
        preview.Meshes.push_back({found->second, 0, 0.5f, std::move(vertices), 1});
    }

    return EmitPreview(session, std::move(preview));
}

}  // namespace SimsSimulation
