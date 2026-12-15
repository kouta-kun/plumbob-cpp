#include "SimsEngine/Simulation/ShowStringPrimitive.hpp"

#include <string>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult ShowStringPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    const auto table = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    const auto index = static_cast<std::int16_t>(operand[2] | operand[3] << 8);
    XObject* lookupObject = world.ObjectByStackObject(me, frame.StackObject);
    const int stringIndex = index > 0 ? index - 1 : -1;
    std::optional<std::string> text;
    if (stringIndex >= 0) {
        text = StringTableEntry(frame, world, lookupObject, me, table, stringIndex);
        if (!text && world.Host != nullptr) text = world.Host->StringTableEntry(table, stringIndex);
    }
    if (text && !text->empty()) {
        const auto record = me->TypeRecord;
        if (record == nullptr)
            throw Base::InvalidOperationException("Object " + std::to_string(me->Id) +
                                                  " has no type record to name the message.");
        const std::string message = record->Name.value_or(std::string()) + " : " + *text;
        world.RecordUiMessage(UiMessage, message);
        if (world.Host != nullptr) world.Host->BroadcastString(UiMessage, message);
    }
    return PrimitiveResult::True;
}

std::optional<std::string> ShowStringPrimitive::StringTableEntry(StackFrame& frame, SimulationWorld& world,
                                                                 XObject* stackObject, XObject* me, std::int16_t table,
                                                                 int index) {
    const auto* scope = dynamic_cast<const Content::BehaviorScope*>(frame.Table.get());
    if (scope == nullptr) return world.StringTableEntry(stackObject, me, table, index);

    const auto& file =
        frame.TreeId >= SemiGlobalTreeIdStart && scope->SemiGlobal != nullptr ? scope->SemiGlobal : scope->Private;
    const Formats::IffChunk* chunk = file->Find(Formats::ResourceType::Str, static_cast<std::uint16_t>(table));
    if (chunk == nullptr) return std::nullopt;
    const std::vector<std::string> strings = Formats::StringTable::Read(*file, *chunk).ForLanguage(world.Language);
    if (index >= 0 && index < static_cast<int>(strings.size())) return strings[static_cast<std::size_t>(index)];
    return std::nullopt;
}

}  // namespace SimsEngine::Simulation
