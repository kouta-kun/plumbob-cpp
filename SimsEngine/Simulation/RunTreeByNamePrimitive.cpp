#include "SimsEngine/Simulation/RunTreeByNamePrimitive.hpp"

#include <string>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/PersonInteractionStack.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult RunTreeByNamePrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    TreeStack* stack = context.Stack;
    if (stack == nullptr) throw Base::InvalidOperationException("Run Tree By Name needs the tree stack it runs on.");
    if (frame.Waiting()) return stack->LastResult() ? PrimitiveResult::True : PrimitiveResult::False;

    const auto table = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    const int stringScopeFlag = operand[2] & 1;
    const std::uint8_t stringNumber = operand[4];
    // Resolves the stack object without throwing immediately so an empty name evaluates to false first.
    XObject* lookupObject = world.ObjectByStackObject(me, frame.StackObject);
    std::optional<std::string> name;
    if (stringNumber != 0) {
        name = StringTableEntry(frame, world, lookupObject, me, table, stringScopeFlag, stringNumber - 1);
        if (!name && world.Host != nullptr) name = world.Host->StringTableEntry(table, stringNumber - 1);
    }
    if (world.CaptureExecutionTrace) {
        std::optional<int> scopeKey;
        if (lookupObject != nullptr && lookupObject->TypeRecord != nullptr) scopeKey = lookupObject->TypeRecord->Key;
        world.NamedTreeLookupTrace.push_back(SimulationNamedTreeLookupTrace{
            me->Id, lookupObject != nullptr ? lookupObject->Id : static_cast<std::int16_t>(0), frame.TreeId,
            frame.Instruction, table, stringNumber, name, scopeKey, 0});
    }
    if (!name || name->empty()) return PrimitiveResult::False;

    const std::uint8_t mode = operand[5];
    if (mode > ModePush) throw SimulationException(SimulationError::BadParameterToCallNamedTree);

    XObject* stackObject = world.ObjectByStackObject(me, frame.StackObject);
    if (stackObject == nullptr) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);
    const std::shared_ptr<const ITreeTable> scope =
        stackObject->TypeRecord != nullptr ? stackObject->TypeRecord->BehaviorScope : nullptr;
    const auto* behaviorScope = dynamic_cast<const Content::BehaviorScope*>(scope.get());
    if (behaviorScope == nullptr) return PrimitiveResult::False;
    const std::int16_t treeId = behaviorScope->FindNamedTree(*name);
    if (world.CaptureExecutionTrace) {
        SimulationNamedTreeLookupTrace& trace = world.NamedTreeLookupTrace.back();
        trace.ScopeKey = stackObject->TypeRecord != nullptr ? std::optional<int>(stackObject->TypeRecord->Key)
                                                            : std::nullopt;
        trace.ResolvedTree = treeId;
    }
    if (treeId == 0) return PrimitiveResult::False;

    if (mode == ModePush) {
        const std::int16_t codeOwner = world.ResolveCodeOwner(stackObject, scope);
        auto* person = dynamic_cast<XPerson*>(me);
        const bool pushed =
            person != nullptr
                ? PersonInteractionStack::Push(person, stackObject, *stack, scope, treeId,
                                               stackObject->StackObjectKey(), false, codeOwner)
                : stack->PushFor(scope, stackObject->StackObjectKey(), treeId, codeOwner);
        if (!pushed) return PrimitiveResult::False;
        frame.SetWaiting(true);
        return PrimitiveResult::Again;
    }

    if (mode == ModeStackObject) {
        return TreeRunner::RunWithParameters(world, stackObject, scope, treeId, stackObject->StackObjectKey(),
                                             stackObject->Temporaries)
                   ? PrimitiveResult::True
                   : PrimitiveResult::False;
    }

    struct Restore {
        SimulationWorld& World;
        bool Saved;
        ~Restore() { World.SelfRemovalEndsRun = Saved; }
    };
    const Restore restore{world, world.SelfRemovalEndsRun};
    world.SelfRemovalEndsRun = false;
    return stack->RunToReturn(scope, {}, true, treeId, stackObject->StackObjectKey()) ? PrimitiveResult::True
                                                                                      : PrimitiveResult::False;
}

std::optional<std::string> RunTreeByNamePrimitive::StringTableEntry(StackFrame& frame, SimulationWorld& world,
                                                                    XObject* stackObject, XObject* me,
                                                                    std::int16_t table, int stringScopeFlag,
                                                                    int index) {
    const auto* scope = dynamic_cast<const Content::BehaviorScope*>(frame.Table.get());
    if (scope == nullptr) return world.StringTableEntry(stackObject, me, table, index);

    const auto& file = stringScopeFlag != 0 ? scope->Global
                       : frame.TreeId >= 8192 && scope->SemiGlobal != nullptr ? scope->SemiGlobal
                                                                              : scope->Private;
    const Formats::IffChunk* chunk = file->Find(Formats::ResourceType::Str, static_cast<std::uint16_t>(table));
    if (chunk == nullptr) return std::nullopt;
    const std::vector<std::string> strings = Formats::StringTable::Read(*file, *chunk).ForLanguage(world.Language);
    if (index >= 0 && index < static_cast<int>(strings.size())) return strings[static_cast<std::size_t>(index)];
    return std::nullopt;
}

}  // namespace SimsEngine::Simulation
