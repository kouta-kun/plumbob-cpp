#include "SimsEngine/Simulation/ChangeActionStringPrimitive.hpp"

#include <string>
#include <string_view>

#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Simulation/InteractionMenus.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

namespace {

// string.Replace(string, string), ordinal.
std::string ReplaceAll(const std::string& text, std::string_view from, const std::string& to) {
    std::string result;
    std::size_t at = 0;
    for (std::size_t found = text.find(from); found != std::string::npos; found = text.find(from, at)) {
        result.append(text, at, found - at);
        result += to;
        at = found + from.size();
    }
    result.append(text, at, std::string::npos);
    return result;
}

const Content::BehaviorScope* AsBehaviorScope(const ITreeTable* table) {
    return dynamic_cast<const Content::BehaviorScope*>(table);
}

}  // namespace

PrimitiveResult ChangeActionStringPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    const auto table = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    const int index = operand[4] - 1;
    const Content::BehaviorScope* scope = AsBehaviorScope(frame.Table.get());
    if (scope == nullptr && me->TypeRecord != nullptr) scope = AsBehaviorScope(me->TypeRecord->BehaviorScope.get());
    if (scope == nullptr) {
        XObject* stackObject = context.StackObject();
        if (stackObject != nullptr && stackObject->TypeRecord != nullptr)
            scope = AsBehaviorScope(stackObject->TypeRecord->BehaviorScope.get());
    }
    std::optional<std::string> text;
    if (scope != nullptr)
        text = InteractionMenus::String(*scope->Private, static_cast<std::uint16_t>(table),
                                        static_cast<std::uint16_t>(index), world.Language);
    else if (world.Host != nullptr)
        text = world.Host->StringTableEntry(table, index);

    if (InteractionMenuContext* menu = world.InteractionMenu) {
        const std::string menuText = text ? ExpandPrintfSpecifiers(*text, context) : std::string();
        menu->Add(menuText, frame.StackObject, frame);
        return PrimitiveResult::True;
    }

    const std::optional<std::string> expandedText =
        text ? std::optional<std::string>(ExpandActionText(*text, context)) : std::nullopt;

    auto* person = dynamic_cast<XPerson*>(me);
    if (world.ActionStringRecordWriteEnabled && person != nullptr) {
        if (person->CurrentActionRecord == nullptr) person->CurrentActionRecord = std::make_shared<ActionQueueSlot>();
        const std::shared_ptr<ActionQueueSlot> action = person->CurrentActionRecord;
        action->ActionText = expandedText;
        action->Flags |= 0x80;
    }

    if (world.ActionStringDisplayActive && world.Host != nullptr)
        world.Host->ChangeActionString(me, frame.StackObject, expandedText);

    return PrimitiveResult::True;
}

std::string ChangeActionStringPrimitive::ExpandActionText(const std::string& text, const TreeContext& context) {
    const std::string formatted = InteractionMenuContext(*context.World).Expand(text, context.Me, *context.Frame);

    return ExpandPrintfSpecifiers(formatted, context);
}

std::string ChangeActionStringPrimitive::ExpandPrintfSpecifiers(const std::string& input, const TreeContext& context) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    std::string formatted = input;

    if (formatted.find("%s") != std::string::npos) {
        XObject* targetObj = context.StackObject();
        if (targetObj == nullptr) {
            auto* p = dynamic_cast<XPerson*>(me);
            targetObj = p != nullptr ? world.ObjectByStackObject(p, frame.StackObject)
                                     : world.ObjectById(frame.StackObject);
        }
        std::optional<std::string> targetName;
        if (targetObj != nullptr) {
            const auto record = targetObj->TypeRecord;
            if (record != nullptr) targetName = record->CatalogName;
            if (!targetName) targetName = targetObj->Name;
            if (!targetName) {
                if (auto* tp = dynamic_cast<XPerson*>(targetObj)) {
                    if (const auto* n = world.Neighbors.Find((*tp)[PersonData::NeighborId])) targetName = (*n)->Name;
                }
            }
            if (!targetName && record != nullptr) targetName = record->Name;
        }
        formatted = ReplaceAll(formatted, "%s", targetName.value_or(std::string()));
    }

    if (formatted.find("%d") != std::string::npos) {
        const std::int16_t numVal = !frame.Locals.empty() ? frame.Locals[0] : me->Temporaries.at(0);
        formatted = ReplaceAll(formatted, "%d", std::to_string(numVal));
    }

    return formatted;
}

}  // namespace SimsEngine::Simulation
