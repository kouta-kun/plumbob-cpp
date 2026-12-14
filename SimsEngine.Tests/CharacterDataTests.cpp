#include <doctest.h>

#include <cstdint>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "CharacterWriter.hpp"
#include "SimsEngine/Formats/CharacterData.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;

namespace {
Base::Bytes Sample(bool text) {
    auto writer = CharacterWriter(text);
    writer.CmxHeader();
    writer.Int(1).Str("dog").Int(2);
    writer.Str("ROOT").Str("NULL").Int(0).Floats({0, 0, 0, 0, 0, 0, 1}).Ints({1, 2, 3}).Floats({0.5f, -1.0f});
    writer.Str("PELVIS").Str("ROOT").Int(1).Int(1).Str("Weight").Str("2")
        .Floats({1, 2, 3, 0.1f, 0.2f, 0.3f, 0.4f}).Ints({0, 0, 0}).Floats({0, 0});
    writer.Int(1).Str("suit").Ints({7, 8}).Int(1).Str("PELVIS").Str("xskin-suit-PELVIS-BODY").Ints({0, 0});
    writer.Int(1).Str("a2a-wave").Str("xskill-a2a-wave").Floats({3817.0f, 0.0f}).Int(232).Int(2).Int(3);
    writer.Int(2);
    writer.Str("ROOT").Int(116).Floats({3817.0f}).Ints({1, 1, 0, 0}).Int(1).Int(1).Str("Name").Str("v")
        .Int(1).Int(1).Int(5).Int(0);
    writer.Str("PELVIS").Int(4).Floats({0.5f}).Ints({0, 0, 0, 0}).Int(0).Int(0);
    return writer.ToArray();
}

CharacterData ReadSample(bool text) {
    return text ? CharacterData::ReadText(Sample(true), "sample.cmx")
                : CharacterData::ReadBinary(Sample(false), "sample.bcf");
}

std::vector<std::string> BoneNames(const Skeleton& skeleton) {
    std::vector<std::string> names;
    for (const auto& bone : skeleton.Bones) names.push_back(bone.Name);
    return names;
}

std::vector<std::string> MotionNames(const Animation& animation) {
    std::vector<std::string> names;
    for (const auto& motion : animation.Motions) names.push_back(motion.Name);
    return names;
}

// Assert.Throws<ResourceFormatException>, returning the error.
template <typename Action>
ResourceFormatException Thrown(const Action& action) {
    try {
        action();
    } catch (const ResourceFormatException& error) {
        return error;
    }
    FAIL("expected a ResourceFormatException");
    throw 0;
}

bool Contains(const ResourceFormatException& error, const std::string& part) {
    return std::string(error.what()).find(part) != std::string::npos;
}

using Tag = std::optional<std::pair<int, std::string>>;
}  // namespace

TEST_SUITE("CharacterDataTests") {
    TEST_CASE("ReadsSkeletonsAppearancesAndAnimationsInBothForms") {
        for (const bool text : {true, false}) {
            CAPTURE(text);
            const auto file = ReadSample(text);

            REQUIRE(file.Skeletons.size() == 1);
            const auto& skeleton = file.Skeletons[0];
            CHECK(skeleton.Name == "dog");
            REQUIRE(BoneNames(skeleton) == std::vector<std::string>{"ROOT", "PELVIS"});
            const auto& root = skeleton.Bones[0];
            CHECK(root.Parent == "NULL");
            CHECK(root.Properties.empty());
            CHECK(root.Translation == Base::Vector3{});
            CHECK(root.Rotation == Base::Quaternion{0, 0, 0, 1});
            CHECK(root.Integers == std::vector<int>{1, 2, 3});
            CHECK(root.Floats == std::vector<float>{0.5f, -1.0f});

            const auto& pelvis = skeleton.Bones[1];
            CHECK(pelvis.Parent == "ROOT");
            CHECK(pelvis.Properties == std::vector<PropertyPair>{{"Weight", "2"}});
            CHECK(pelvis.Translation == Base::Vector3{1, 2, 3});
            CHECK(pelvis.Rotation == Base::Quaternion{0.1f, 0.2f, 0.3f, 0.4f});

            REQUIRE(file.Appearances.size() == 1);
            const auto& appearance = file.Appearances[0];
            CHECK(appearance.Name == "suit");
            CHECK(appearance.Integers == std::vector<int>{7, 8});
            REQUIRE(appearance.Bindings.size() == 1);
            CHECK(appearance.Bindings[0].Bone == "PELVIS");
            CHECK(appearance.Bindings[0].Mesh == "xskin-suit-PELVIS-BODY");

            REQUIRE(file.Animations.size() == 1);
            const auto& animation = file.Animations[0];
            CHECK(animation.Name == "a2a-wave");
            CHECK(animation.CurveName == "xskill-a2a-wave");
            CHECK(animation.Floats == std::vector<float>{3817.0f, 0.0f});
            CHECK(animation.Integer == 232);
            CHECK(animation.TranslationCount == 2);
            CHECK(animation.RotationCount == 3);
            REQUIRE(MotionNames(animation) == std::vector<std::string>{"ROOT", "PELVIS"});
            const auto& first = animation.Motions[0];
            CHECK(first.FrameCount == 116);
            CHECK(first.Float == 3817.0f);
            CHECK(first.Integers == std::vector<int>{1, 1, 0, 0});
            CHECK(first.Properties == std::vector<PropertyPair>{{"Name", "v"}});
            REQUIRE(first.Events.size() == 1);
            CHECK(first.Events[0].Time == 5);
            CHECK(first.Events[0].Properties.empty());
            CHECK(animation.Motions[1].Properties.empty());
            CHECK(animation.Motions[1].Events.empty());
        }
    }

    TEST_CASE("TextAndBinaryFormsReadTheSameContent") {
        const auto text = ReadSample(true);
        const auto binary = ReadSample(false);
        const auto bones = [](const CharacterData& data) {
            REQUIRE(data.Skeletons.size() == 1);
            std::vector<std::tuple<std::string, std::string, float, float, float, float, float, float, float>> result;
            for (const auto& bone : data.Skeletons[0].Bones)
                result.emplace_back(bone.Name, bone.Parent, bone.Translation.X, bone.Translation.Y, bone.Translation.Z,
                                    bone.Rotation.X, bone.Rotation.Y, bone.Rotation.Z, bone.Rotation.W);
            return result;
        };
        const auto motions = [](const CharacterData& data) {
            REQUIRE(data.Animations.size() == 1);
            std::vector<std::pair<std::string, int>> result;
            for (const auto& motion : data.Animations[0].Motions) result.emplace_back(motion.Name, motion.FrameCount);
            return result;
        };
        CHECK((bones(text) == bones(binary)));
        CHECK((motions(text) == motions(binary)));
    }

    TEST_CASE("FindTagTimeUsesSourceMotionAndEventScanOrder") {
        const PropertyPair tag{"anchor", "1"};
        const PropertyPair other{"", "1"};
        const Motion firstMotion{"L_FOOT", 40, 0, {0, 0, 0, 0}, {}, {MotionEvent{10, {tag}}, MotionEvent{20, {other, tag}}}};
        const Motion secondMotion{"R_FOOT", 40, 0, {0, 0, 0, 0}, {}, {MotionEvent{30, {tag}}}};
        const Animation animation{"walk", "walk", {}, 0, 0, 0, {firstMotion, secondMotion}};

        CHECK((animation.FindTagTime("anchor", "1") == Tag({20, "L_FOOT"})));
        CHECK_FALSE(animation.FindTagTime("anchor", "2").has_value());
        CHECK((animation.FindTagTime("", "1") == Tag({20, "L_FOOT"})));
        CHECK_FALSE(animation.FindTagTime("Anchor", "1").has_value());
    }

    TEST_CASE("PracticeCycleLengthComesFromFirstMotionRatherThanLongestTrack") {
        const Animation animation{"walk", "walk", {}, 0, 0, 0,
                                  {Motion{"ROOT", 40, 0, {0, 0, 0, 0}, {}, {}},
                                   Motion{"HEAD", 96, 0, {0, 0, 0, 0}, {}, {}}}};
        const Animation empty{"empty", "empty", {}, 0, 0, 0, {}};

        CHECK(animation.PlaybackFrameCount() == 40);
        CHECK(empty.PlaybackFrameCount() == 0);
    }

    TEST_CASE("LongBinaryStringsUseTheExtendedLength") {
        const std::string name(300, 'n');
        const auto data = CharacterWriter(false).Int(0).Int(0).Int(1).Str(name).Str("curve").Floats({0, 0})
                              .Int(0).Int(0).Int(0).Int(0).ToArray();
        const auto file = CharacterData::ReadBinary(data, "long.bcf");
        REQUIRE(file.Animations.size() == 1);
        CHECK(file.Animations[0].Name == name);
    }

    TEST_CASE("TruncatedBinaryReportsTheFileAndOffset") {
        auto data = Sample(false);
        data.resize(40);
        const auto error = Thrown([&] { CharacterData::ReadBinary(data, "damaged.bcf"); });
        CHECK(error.File() == "damaged.bcf");
        CHECK(error.Offset() >= 0);
        CHECK(error.Offset() <= static_cast<int>(data.size()));
        CHECK(Contains(error, "damaged.bcf"));
    }

    TEST_CASE("CountThatCannotFitInTheFileIsRejected") {
        const auto data = CharacterWriter(false).Int(0).Int(0).Int(1'000'000).ToArray();
        const auto error = Thrown([&] { CharacterData::ReadBinary(data, "count.bcf"); });
        CHECK(Contains(error, "cannot fit"));
    }

    TEST_CASE("NegativeCountIsRejected") {
        const auto data = CharacterWriter(false).Int(-1).ToArray();
        CHECK_THROWS_AS(CharacterData::ReadBinary(data, "negative.bcf"), ResourceFormatException);
    }

    TEST_CASE("BytesAfterTheLastSectionAreRejected") {
        const auto data = CharacterWriter(false).Int(0).Int(0).Int(0).Raw(B({1})).ToArray();
        const auto error = Thrown([&] { CharacterData::ReadBinary(data, "tail.bcf"); });
        CHECK(error.Offset() == 12);
    }

    TEST_CASE("ZeroBytesAfterTheLastSectionAreAllowed") {
        const auto data = CharacterWriter(false).Int(0).Int(0).Int(0).Raw(B({0, 0, 0})).ToArray();
        CHECK(CharacterData::ReadBinary(data, "padded.bcf").Animations.empty());
    }

    TEST_CASE("OtherCmxVersionsAreRejected") {
        const auto data = Ascii("// Character File.\r\nversion 301\r\n0\r\n0\r\n0\r\n");
        const auto error = Thrown([&] { CharacterData::ReadText(data, "version.cmx"); });
        CHECK(Contains(error, "unsupported CMX version"));
    }

    TEST_CASE("TextBlankLineWhereANumberIsExpectedIsRejected") {
        const auto data = Ascii("version 300\r\n\r\n");
        const auto error = Thrown([&] { CharacterData::ReadText(data, "blank.cmx"); });
        CHECK(Contains(error, "blank line"));
    }

    TEST_CASE("ByteOrderMarkBeforeTheCommentIsSkipped") {
        auto data = B({0xEF, 0xBB, 0xBF});
        const auto body = Sample(true);
        data.insert(data.end(), body.begin(), body.end());
        CHECK(CharacterData::ReadText(data, "bom.cmx").Skeletons.size() == 1);
    }
}
