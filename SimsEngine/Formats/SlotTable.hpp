#pragma once

#include <cstdint>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

struct Slot {
    std::uint16_t Type = 0;
    float X = 0;
    float Y = 0;
    float Z = 0;
    int Standing = 0;
    int Sitting = 0;
    int Ground = 0;
    std::uint32_t Flags = 0;
    int SnapTargetSlot = 0;
    int MinProximity = 0;
    int MaxProximity = 0;
    int OptimalProximity = 0;
    int MaxSize = 0;
    int Reserved14 = 0;
    float Gradient = 0;
    int Height = 0;
    int Facing = 0;
    int Resolution = 0;
    friend bool operator==(const Slot&, const Slot&) = default;
};

class SlotTable {
public:
    static SlotTable Read(const IffFile& file, const IffChunk& chunk);

    int Version() const { return version_; }
    const std::vector<Slot>& Slots() const { return slots_; }

private:
    static constexpr int MinV3SlotEntryBytes = 30;
    SlotTable(int version, std::vector<Slot> slots) : version_(version), slots_(std::move(slots)) {}
    static Slot ReadSlot(ResourceReader& reader, int version);
    static float Float(ResourceReader& reader);

    int version_;
    std::vector<Slot> slots_;
};

}  // namespace SimsEngine::Formats
