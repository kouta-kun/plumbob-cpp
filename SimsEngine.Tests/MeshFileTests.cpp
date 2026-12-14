#include <doctest.h>

#include <string_view>
#include <vector>

#include "CharacterWriter.hpp"
#include "SimsEngine/Formats/MeshFile.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;
using Base::Vector2;
using Base::Vector3;

namespace {
Base::Bytes Sample(bool text) {
    CharacterWriter writer(text);
    writer.Str("xskin-test-PELVIS-BODY").Str("test-texture");
    writer.Int(2).Str("PELVIS").Str("SPINE");
    writer.Int(2).Ints({0, 1, 2}).Ints({1, 2, 3});
    writer.Int(2).Ints({0, 0, 2, 0, 1}).Ints({1, 2, 1, -1, 0});
    writer.Int(3).Floats({0, 0}).Floats({1, 0}).Floats({0, 1});
    writer.Int(1);
    if (text)
        writer.Ints({2, 16384});
    else
        writer.Ints({16384, 2});
    writer.Int(4);
    writer.Floats({0, 0, 0, 0, 0, 1}).Floats({1, 0, 0, 0, 0, 1}).Floats({0, 1, 0, 0, 0, 1}).Floats({0.5f, 0.5f, 0, 0, 0, 1});
    return writer.ToArray();
}

void Rejects(const CharacterWriter& writer, const std::string& name, std::string_view expected) {
    try {
        Mesh::ReadBinary(writer.ToArray(), name);
        FAIL("no error");
    } catch (const ResourceFormatException& error) {
        CHECK(std::string_view(error.what()).find(expected) != std::string_view::npos);
    }
}
}  // namespace

TEST_SUITE("MeshFileTests") {
    TEST_CASE("TextAndBinaryMeshesHoldTheSameValues") {
        const auto text = Mesh::ReadText(Sample(true), "test.skn");
        const auto binary = Mesh::ReadBinary(Sample(false), "test.bmf");
        for (const auto* mesh : {&text, &binary}) {
            CHECK(mesh->Name == "xskin-test-PELVIS-BODY");
            CHECK(mesh->Texture == "test-texture");
            CHECK(mesh->Bones == std::vector<std::string>{"PELVIS", "SPINE"});
            CHECK(mesh->Faces == std::vector<MeshFace>{{0, 1, 2}, {1, 2, 3}});
            CHECK(mesh->Bindings == std::vector<MeshBinding>{{0, 0, 2, 0, 1}, {1, 2, 1, -1, 0}});
            CHECK(mesh->TextureCoordinates == std::vector<Vector2>{{0, 0}, {1, 0}, {0, 1}});
            CHECK(mesh->Blends == std::vector<MeshBlend>{{2, 16384}});
            REQUIRE(mesh->Vertices.size() == 4);
            CHECK(mesh->Vertices[3] == MeshVertex{Vector3{0.5f, 0.5f, 0}, Vector3{0, 0, 1}});
        }
    }

    TEST_CASE("FaceIndexOutsideTheVerticesIsRejected") {
        CharacterWriter writer(false);
        writer.Str("n").Str("t").Int(1).Str("b").Int(1).Ints({0, 1, 9}).Int(0).Int(0).Int(0).Int(1).Floats({0, 0, 0, 0, 0, 1});
        Rejects(writer, "face.bmf", "outside");
    }

    TEST_CASE("BindingNamingAMissingBoneIsRejected") {
        CharacterWriter writer(false);
        writer.Str("n").Str("t").Int(1).Str("only").Int(0).Int(1).Ints({5, 0, 0, -1, 0}).Int(0).Int(0).Int(0);
        Rejects(writer, "bone.bmf", "bone 5");
    }

    TEST_CASE("BinaryBlendIsWeightThenVertexAndBindingsWithNoVerticesMayBeMinusOne") {
        CharacterWriter writer(false);
        writer.Str("n").Str("t").Int(1).Str("only").Int(0).Int(1).Ints({0, -1, 0, 0, 1})
            .Int(1).Floats({0, 0}).Int(1).Ints({16384, 0}).Int(1).Floats({0, 0, 0, 0, 0, 1});
        const auto mesh = Mesh::ReadBinary(writer.ToArray(), "blend.bmf");
        CHECK(mesh.Blends == std::vector<MeshBlend>{{0, 16384}});
        REQUIRE(mesh.Bindings.size() == 1);
        CHECK(mesh.Bindings[0] == MeshBinding{0, -1, 0, 0, 1});
    }

    TEST_CASE("BlendCopyingAVertexThatIsNotRealIsRejected") {
        CharacterWriter writer(false);
        writer.Str("n").Str("t").Int(1).Str("only").Int(0).Int(1).Ints({0, 0, 1, 0, 1})
            .Int(1).Floats({0, 0}).Int(1).Ints({16384, 7}).Int(1).Floats({0, 0, 0, 0, 0, 1});
        Rejects(writer, "blend.bmf", "real vertices");
    }

    TEST_CASE("BindingNamingAMissingBlendRangeIsRejected") {
        CharacterWriter writer(false);
        writer.Str("n").Str("t").Int(1).Str("only").Int(0).Int(1).Ints({0, 0, 0, 0, 2}).Int(0).Int(0).Int(0);
        Rejects(writer, "blendrange.bmf", "blends");
    }

    TEST_CASE("TextMeshTruncatedInTheVerticesReportsALine") {
        auto data = Sample(true);
        data.resize(data.size() - 20);
        try {
            Mesh::ReadText(data, "short.skn");
            FAIL("no error");
        } catch (const ResourceFormatException& error) {
            CHECK(error.File() == "short.skn");
        }
    }
}
