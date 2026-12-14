#include "SimsEngine/Formats/CharacterData.hpp"

#include "Base/BinaryPrimitives.hpp"

namespace SimsEngine::Formats {

int Bone::WiggleLengthBits() const {
    return !Floats.empty() ? Base::BinaryPrimitives::SingleToInt32Bits(Floats[0]) : 0;
}

std::optional<std::pair<int, std::string>> Animation::FindTagTime(const std::string& name, const std::string& value) const {
    for (const auto& motion : Motions) {
        for (auto event = motion.Events.rbegin(); event != motion.Events.rend(); ++event)
            for (const auto& property : event->Properties)
                if (property.Name == name && property.Value == value) return std::pair{event->Time, motion.Name};
    }
    return std::nullopt;
}

CharacterData CharacterData::ReadText(const Base::ReadOnlyMemory& data, const std::string& source) {
    const auto span = data.Span();
    const int start = span.size() >= 3 && span[0] == 0xEF && span[1] == 0xBB && span[2] == 0xBF ? 3 : 0;
    auto cursor = CharacterCursor::Text(data, source, start);
    if (cursor.ReadLineStartingWith("version ") != "version 300") throw cursor.Error("unsupported CMX version");
    return Read(cursor);
}

CharacterData CharacterData::ReadBinary(const Base::ReadOnlyMemory& data, const std::string& source) {
    auto cursor = CharacterCursor::Binary(data, source);
    return Read(cursor);
}

CharacterData CharacterData::Read(CharacterCursor& cursor) {
    CharacterData data;
    data.Skeletons.resize(cursor.Count(5));
    for (auto& skeleton : data.Skeletons) skeleton = ReadSkeleton(cursor);
    data.Appearances.resize(cursor.Count(5));
    for (auto& appearance : data.Appearances) appearance = ReadAppearance(cursor);
    data.Animations.resize(cursor.Count(5));
    for (auto& animation : data.Animations) animation = ReadAnimation(cursor);
    cursor.ExpectEnd();
    return data;
}

Skeleton CharacterData::ReadSkeleton(CharacterCursor& cursor) {
    Skeleton skeleton;
    skeleton.Name = cursor.Text();
    skeleton.Bones.resize(cursor.Count(54));
    for (auto& bone : skeleton.Bones) bone = ReadBone(cursor);
    return skeleton;
}

Bone CharacterData::ReadBone(CharacterCursor& cursor) {
    Bone bone;
    bone.Name = cursor.Text();
    bone.Parent = cursor.Text();
    bone.Properties = ReadFlaggedProperties(cursor);
    bone.Translation = Base::Vector3{cursor.Float32(), cursor.Float32(), cursor.Float32()};
    bone.Rotation = Base::Quaternion{cursor.Float32(), cursor.Float32(), cursor.Float32(), cursor.Float32()};
    bone.Integers = std::vector<int>{cursor.Int32(), cursor.Int32(), cursor.Int32()};
    bone.Floats = std::vector<float>{cursor.Float32(), cursor.Float32()};
    return bone;
}

Appearance CharacterData::ReadAppearance(CharacterCursor& cursor) {
    Appearance appearance;
    appearance.Name = cursor.Text();
    appearance.Integers = std::vector<int>{cursor.Int32(), cursor.Int32()};
    appearance.Bindings.resize(cursor.Count(10));
    for (auto& binding : appearance.Bindings)
        binding = Binding{cursor.Text(), cursor.Text(), std::vector<int>{cursor.Int32(), cursor.Int32()}};
    return appearance;
}

Animation CharacterData::ReadAnimation(CharacterCursor& cursor) {
    Animation animation;
    animation.Name = cursor.Text();
    animation.CurveName = cursor.Text();
    animation.Floats = std::vector<float>{cursor.Float32(), cursor.Float32()};
    animation.Integer = cursor.Int32();
    animation.TranslationCount = ReadFrames(cursor);
    animation.RotationCount = ReadFrames(cursor);
    animation.Motions.resize(cursor.Count(30));
    for (auto& motion : animation.Motions) motion = ReadMotion(cursor);
    return animation;
}

Motion CharacterData::ReadMotion(CharacterCursor& cursor) {
    Motion motion;
    motion.Name = cursor.Text();
    motion.FrameCount = cursor.Int32();
    motion.Float = cursor.Float32();
    motion.Integers = std::vector<int>{cursor.Int32(), cursor.Int32(), cursor.Int32(), cursor.Int32()};
    motion.Properties = ReadFlaggedProperties(cursor);
    if (cursor.Int32() != 0) {
        const auto count = cursor.Count(8);
        for (int index = 0; index < count; index++) {
            const auto time = cursor.Int32();
            motion.Events.push_back(MotionEvent{time, ReadProperties(cursor)});
        }
    }
    return motion;
}

std::vector<PropertyPair> CharacterData::ReadProperties(CharacterCursor& cursor) {
    std::vector<PropertyPair> pairs(cursor.Count(2));
    for (auto& pair : pairs) pair = PropertyPair{cursor.Text(), cursor.Text()};
    return pairs;
}

std::vector<PropertyPair> CharacterData::ReadFlaggedProperties(CharacterCursor& cursor) {
    return cursor.Int32() != 0 ? ReadProperties(cursor) : std::vector<PropertyPair>{};
}

int CharacterData::ReadFrames(CharacterCursor& cursor) {
    const auto frames = cursor.Int32();
    if (frames < 0 || frames > MaximumFrames)
        throw cursor.Error("frame count " + std::to_string(frames) + " is outside 0 to " + std::to_string(MaximumFrames));
    return frames;
}

}  // namespace SimsEngine::Formats
