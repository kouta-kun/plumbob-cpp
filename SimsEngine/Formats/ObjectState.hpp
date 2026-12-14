#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "SimsEngine/Formats/PersistStream.hpp"
#include "SimsEngine/Formats/PersistWriter.hpp"
#include "SimsEngine/Formats/PersonState.hpp"

namespace SimsEngine::Formats {

struct ObjectStackFrame {
    std::int16_t StackObject = 0;
    std::uint16_t Tree = 0;
    std::int16_t Node = 0;
    std::vector<std::int16_t> Parameters;
    std::vector<std::int16_t> Locals;
    int Value0x08 = 0;
    std::int16_t CodeOwner = 0;
};

enum class ObjectClass { Object, Person, MultiTileObject, Portal };

struct MultiTileState {
    int Value0x1A0 = 0;
    int Value0x1A4 = 0;
    std::optional<int> Value0x1A8;
    int Value0x194 = 0;
    int Value0x198 = 0;
    int Value0x19C = 0;
    std::int16_t LeadObject = 0;
    std::optional<std::vector<float>> PortalValues;
};

struct ObjectRelationship {
    int Value0x0C = 0;
    std::vector<std::int32_t> Values;
};

struct ObjectHead {
    std::vector<std::int32_t> Values0x108;
    int Value0x110 = 0;
    std::optional<int> Value0x114;
    std::vector<std::int16_t> Attributes;
    std::vector<std::int16_t> Temps;
    std::vector<std::int16_t> Data;

    // 1/16-tile units.
    int X() const { return Values0x108.at(4); }
    // 1/16-tile units.
    int Y() const { return Values0x108.at(5); }
    int Level() const { return Value0x110 & 0xff; }

    static ObjectHead Read(PersistReader& stream, int version);
};

struct ObjectState {
    std::vector<std::int32_t> Values0x108;
    int Value0x110 = 0;
    std::optional<int> Value0x114;
    std::vector<std::int16_t> Attributes;
    std::vector<std::int16_t> Temps;
    std::vector<std::int16_t> Data;
    int StackSize = 0;
    std::vector<ObjectStackFrame> Stack;
    std::vector<std::optional<ObjectRelationship>> Relationships;
    std::vector<std::int16_t> Slots;
    std::vector<std::int16_t> Values0x34;
    std::optional<int> ManagerFlags;
    std::optional<PersonState> Person;
    std::optional<MultiTileState> MultiTile;

    static ObjectState Read(PersistReader& stream, int version, ObjectClass objectClass, bool placeholder = false);
    static void Write(PersistWriter& stream, const ObjectState& state, int version, ObjectClass objectClass,
                      bool placeholder = false);
    static int Count16(PersistReader& stream);

private:
    static constexpr int SparseRelationshipTableMarker = -1;
    static void WriteHead(PersistWriter& stream, const ObjectState& state, int version);
};

}  // namespace SimsEngine::Formats
