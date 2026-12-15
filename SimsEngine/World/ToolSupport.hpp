#pragma once

#include <cstdint>
#include <limits>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"

// Shared by the build-mode tools.
namespace SimsEngine::World::ToolSupport {

// C#'s checked(...) on an int and on a ushort.
inline int Checked(std::int64_t value) {
    if (value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max())
        throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    return static_cast<int>(value);
}
inline std::uint16_t CheckedWord(int value) {
    if (value < 0 || value > 0xffff) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    return static_cast<std::uint16_t>(value);
}

inline bool IsPerson(const Simulation::XObject* item) {
    return dynamic_cast<const Simulation::XPerson*>(item) != nullptr;
}
inline std::int16_t Definition(const Simulation::XObject* item, Formats::ObjdField field) {
    return item->Definition.at(static_cast<std::size_t>(field));
}
inline std::uint16_t Flags(const Simulation::XObject* item, Simulation::ObjectData field) {
    return static_cast<std::uint16_t>((*item)[field]);
}
inline int TypeKey(const Simulation::XObject* item) { return item->TypeRecord ? item->TypeRecord->Key : 0; }
// Whether the object was built as the given kind of build-mode item.
inline bool AlternativeType(const Simulation::XObject* item, int type) {
    return item->TypeRecord && item->TypeRecord->AutonomyAlternativeTypeFlag == type;
}

}  // namespace SimsEngine::World::ToolSupport
