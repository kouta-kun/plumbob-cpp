#pragma once

// HouseholdAppearancePreview.cs: the create-a-Sim preview of a chosen head and outfit.
#include <memory>
#include <string>
#include <vector>

#include "Base/Json.hpp"
#include "Base/Memory.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsSimulation/AvatarSceneGeometry.hpp"

namespace SimsSimulation {

class HouseholdAppearancePreview {
public:
    struct PreviewVertex {
        float X = 0, Y = 0, Z = 0, U = 0, V = 0, Nx = 0, Ny = 0, Nz = 0;
    };

    // The payload kept for a session whose files live in memory.
    struct DirectAppearancePreview {
        struct TextureEntry {
            std::string File;
            int Width = 0, Height = 0;
            std::string Encoding;
            std::shared_ptr<const Base::Bytes> Bytes;
        };
        struct MeshEntry {
            int Texture = 0;
            int ObjectID = 0;
            float Depth = 0;
            std::vector<PreviewVertex> Vertices;
            int Layer = 0;
        };
        std::vector<TextureEntry> Textures;
        std::vector<MeshEntry> Meshes;
        float PreviewScale = 0, MaxProjectedY = 0, CenterV = 0;
    };

    // The person is not part of a world. Callers that pose it must call AvatarSceneGeometry::Forget afterwards.
    static std::unique_ptr<SimsEngine::Simulation::XPerson> CreatePreviewPerson(
        const std::string& game, const SimsEngine::Content::ObjectRegistry* registry, const std::string& gender, const std::string& age,
        const std::string& skin, const std::string& headChoice, const std::string& bodyChoice);
    // Both return { file, schemaVersion, meshes, textures }.
    static Base::Json Export(const std::string& session, const std::string& game, const SimsEngine::Content::ObjectRegistry* registry,
                             const std::string& gender, const std::string& age, const std::string& skin, const std::string& headChoice,
                             const std::string& bodyChoice, bool portrait = false);
    static Base::Json Write(const std::string& session, const std::vector<AvatarSceneGeometry::Part>& parts, bool child = false);
};

}  // namespace SimsSimulation
