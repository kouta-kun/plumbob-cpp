#pragma once

#include <string>
#include <vector>

#include "Base/Memory.hpp"
#include "Base/Numerics.hpp"
#include "SimsEngine/Formats/CharacterCursor.hpp"

namespace SimsEngine::Formats {

struct MeshFace {
    int A = 0;
    int B = 0;
    int C = 0;
    friend bool operator==(const MeshFace&, const MeshFace&) = default;
};

struct MeshBinding {
    int Bone = 0;
    int FirstVertex = 0;
    int VertexCount = 0;
    int FirstBlend = 0;
    int BlendCount = 0;
    friend bool operator==(const MeshBinding&, const MeshBinding&) = default;
};

// SKN/BMF blend weights are fixed-point normalized to 32768 (1.0 = 32768).
struct MeshBlend {
    int Vertex = 0;
    int Weight = 0;
    friend bool operator==(const MeshBlend&, const MeshBlend&) = default;
};

// Vertex positions and normals are in bone-local space.
struct MeshVertex {
    Base::Vector3 Position;
    Base::Vector3 Normal;
    friend bool operator==(const MeshVertex&, const MeshVertex&) = default;
};

struct Mesh {
    std::string Name;
    std::string Texture;
    std::vector<std::string> Bones;
    std::vector<MeshFace> Faces;
    std::vector<MeshBinding> Bindings;
    std::vector<Base::Vector2> TextureCoordinates;
    std::vector<MeshBlend> Blends;
    std::vector<MeshVertex> Vertices;

    static Mesh ReadText(const Base::ReadOnlyMemory& data, const std::string& source);
    static Mesh ReadBinary(const Base::ReadOnlyMemory& data, const std::string& source);

private:
    static Mesh Read(CharacterCursor cursor);
    static void Validate(const CharacterCursor& cursor, int bones, const std::vector<MeshFace>& faces,
                         const std::vector<MeshBinding>& bindings, int realVertices, const std::vector<MeshBlend>& blends,
                         int vertices);
};

}  // namespace SimsEngine::Formats
