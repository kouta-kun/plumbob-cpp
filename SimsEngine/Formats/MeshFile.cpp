#include "SimsEngine/Formats/MeshFile.hpp"

#include <algorithm>

namespace SimsEngine::Formats {

Mesh Mesh::ReadText(const Base::ReadOnlyMemory& data, const std::string& source) {
    return Read(CharacterCursor::Text(data, source));
}

Mesh Mesh::ReadBinary(const Base::ReadOnlyMemory& data, const std::string& source) {
    return Read(CharacterCursor::Binary(data, source));
}

Mesh Mesh::Read(CharacterCursor cursor) {
    Mesh mesh;
    mesh.Name = cursor.Text();
    mesh.Texture = cursor.Text();
    mesh.Bones.resize(cursor.Count(1));
    for (auto& bone : mesh.Bones) bone = cursor.Text();
    mesh.Faces.resize(cursor.Count(12));
    for (auto& face : mesh.Faces) face = MeshFace{cursor.Int32(), cursor.Int32(), cursor.Int32()};
    mesh.Bindings.resize(cursor.Count(20));
    for (auto& binding : mesh.Bindings)
        binding = MeshBinding{cursor.Int32(), cursor.Int32(), cursor.Int32(), cursor.Int32(), cursor.Int32()};
    mesh.TextureCoordinates.resize(cursor.Count(8));
    for (auto& coordinate : mesh.TextureCoordinates) coordinate = Base::Vector2{cursor.Float32(), cursor.Float32()};
    mesh.Blends.resize(cursor.Count(8));
    for (auto& blend : mesh.Blends) {
        // Text stores vertex then weight; binary stores weight then vertex.
        const auto first = cursor.Int32();
        const auto second = cursor.Int32();
        blend = cursor.IsText() ? MeshBlend{first, second} : MeshBlend{second, first};
    }
    mesh.Vertices.resize(cursor.Count(24));
    for (auto& vertex : mesh.Vertices) {
        const Base::Vector3 position{cursor.Float32(), cursor.Float32(), cursor.Float32()};
        const Base::Vector3 normal{cursor.Float32(), cursor.Float32(), cursor.Float32()};
        vertex = MeshVertex{position, normal};
    }
    cursor.ExpectEnd();
    Validate(cursor, static_cast<int>(mesh.Bones.size()), mesh.Faces, mesh.Bindings,
             static_cast<int>(mesh.TextureCoordinates.size()), mesh.Blends, static_cast<int>(mesh.Vertices.size()));
    return mesh;
}

void Mesh::Validate(const CharacterCursor& cursor, int bones, const std::vector<MeshFace>& faces,
                    const std::vector<MeshBinding>& bindings, int realVertices, const std::vector<MeshBlend>& blends,
                    int vertices) {
    const auto text = [](int value) { return std::to_string(value); };
    for (const auto& face : faces)
        if (face.A < 0 || face.B < 0 || face.C < 0 || std::max({face.A, face.B, face.C}) >= vertices)
            throw cursor.Error("face (" + text(face.A) + ", " + text(face.B) + ", " + text(face.C) +
                               ") names a vertex outside the " + text(vertices) + " vertices");
    const auto blendCount = static_cast<int>(blends.size());
    for (const auto& binding : bindings) {
        if (binding.Bone < 0 || binding.Bone >= bones)
            throw cursor.Error("binding names bone " + text(binding.Bone) + " of " + text(bones));
        if (binding.VertexCount < 0 || (binding.VertexCount > 0 && binding.FirstVertex < 0) ||
            binding.FirstVertex + binding.VertexCount > realVertices)
            throw cursor.Error("binding of bone " + text(binding.Bone) + " names real vertices " +
                               text(binding.FirstVertex) + "+" + text(binding.VertexCount) + " of " + text(realVertices));
        if (binding.BlendCount < 0 || (binding.BlendCount > 0 && binding.FirstBlend < 0) ||
            binding.FirstBlend + binding.BlendCount > blendCount)
            throw cursor.Error("binding of bone " + text(binding.Bone) + " names blends " + text(binding.FirstBlend) +
                               "+" + text(binding.BlendCount) + " of " + text(blendCount));
    }
    for (const auto& blend : blends)
        if (blend.Vertex < 0 || blend.Vertex >= realVertices)
            throw cursor.Error("blend copies vertex " + text(blend.Vertex) + " of " + text(realVertices) + " real vertices");
}

}  // namespace SimsEngine::Formats
