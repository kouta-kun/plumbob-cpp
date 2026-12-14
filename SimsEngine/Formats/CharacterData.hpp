#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Base/Memory.hpp"
#include "Base/Numerics.hpp"
#include "SimsEngine/Formats/CharacterCursor.hpp"

namespace SimsEngine::Formats {

struct PropertyPair {
    std::string Name;
    std::string Value;
    friend bool operator==(const PropertyPair&, const PropertyPair&) = default;
};

struct Bone {
    std::string Name;
    std::string Parent;
    std::vector<PropertyPair> Properties;
    Base::Vector3 Translation;
    Base::Quaternion Rotation;
    std::vector<int> Integers;
    std::vector<float> Floats;

    // Binary BCF stores int32 here; Sims.exe computes unused scratch vectors at load and never applies wiggle.
    int WiggleLengthBits() const;
    // Unused by Sims.exe during pose sampling or skinning.
    float WigglePower() const { return Floats.size() > 1 ? Floats[1] : 0.0f; }
};

struct Skeleton {
    std::string Name;
    std::vector<Bone> Bones;
};

struct Binding {
    std::string Bone;
    std::string Mesh;
    std::vector<int> Integers;
};

struct Appearance {
    std::string Name;
    std::vector<int> Integers;
    std::vector<Binding> Bindings;
};

struct MotionEvent {
    int Time = 0;
    std::vector<PropertyPair> Properties;
};

struct Motion {
    std::string Name;
    int FrameCount = 0;
    float Float = 0;
    std::vector<int> Integers;
    std::vector<PropertyPair> Properties;
    std::vector<MotionEvent> Events;
};

struct Animation {
    std::string Name;
    std::string CurveName;
    std::vector<float> Floats;
    int Integer = 0;
    int TranslationCount = 0;
    int RotationCount = 0;
    std::vector<Motion> Motions;

    int PlaybackFrameCount() const { return Motions.empty() ? 0 : Motions[0].FrameCount; }
    // (Time, Bone)
    std::optional<std::pair<int, std::string>> FindTagTime(const std::string& name, const std::string& value) const;
};

struct CharacterData {
    std::vector<Skeleton> Skeletons;
    std::vector<Appearance> Appearances;
    std::vector<Animation> Animations;

    static CharacterData ReadText(const Base::ReadOnlyMemory& data, const std::string& source);
    static CharacterData ReadBinary(const Base::ReadOnlyMemory& data, const std::string& source);

private:
    static constexpr int MaximumFrames = 10'000'000;

    static CharacterData Read(CharacterCursor& cursor);
    static Skeleton ReadSkeleton(CharacterCursor& cursor);
    static Bone ReadBone(CharacterCursor& cursor);
    static Appearance ReadAppearance(CharacterCursor& cursor);
    static Animation ReadAnimation(CharacterCursor& cursor);
    static Motion ReadMotion(CharacterCursor& cursor);
    static std::vector<PropertyPair> ReadProperties(CharacterCursor& cursor);
    static std::vector<PropertyPair> ReadFlaggedProperties(CharacterCursor& cursor);
    static int ReadFrames(CharacterCursor& cursor);
};

}  // namespace SimsEngine::Formats
