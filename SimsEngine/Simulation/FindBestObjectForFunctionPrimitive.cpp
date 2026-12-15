#include "SimsEngine/Simulation/FindBestObjectForFunctionPrimitive.hpp"

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/GetDistanceToPrimitive.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult FindBestObjectForFunctionPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    const auto selector = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    const std::uint8_t flags = operand[6];

    const std::optional<FieldFunction> found = Criterion(me, selector);
    if (!found) return PrimitiveResult::False;

    XObject* owner = nullptr;
    if ((flags & FlagOwner) != 0) {
        const std::int16_t value = Variables::Get(
            context, static_cast<DataOwner>(static_cast<std::int16_t>(operand[4] | operand[5] << 8)),
            static_cast<std::int16_t>(operand[2] | operand[3] << 8));
        owner = world.ObjectByStackObject(me, value);
        if (owner == nullptr) owner = world.ObjectById(value);
        if (owner == nullptr) throw SimulationException(SimulationError::CouldNotFindObjectReference);
    }
    const std::int16_t matchRoom = (flags & FlagSameRoom) != 0
                                       ? (*(owner != nullptr ? owner : me))[ObjectData::Room]
                                       : static_cast<std::int16_t>(0);

    XObject* best = nullptr;
    float bestScore = 0.0f;
    // Snapshots the candidate set before evaluation because running a candidate's check script can add
    // or remove objects on the lot.
    const std::vector<XObject*> candidates = world.WalkOrder;
    for (XObject* candidate : candidates) {
        if ((*candidate)[ObjectData::LockoutCount] >= 1 || ((*candidate)[ObjectData::Flags] & 0x200) != 0 ||
            !PassesRooms(world, candidate, flags, matchRoom))
            continue;
        if (selector == ClassSelector) {
            if ((*candidate)[ObjectData::Category] != ClassSearchValue) continue;
            (*me)[ObjectData::FunctionScore] = ClassScore;
        } else {
            const auto [tree, check] = SimulationWorld::FunctionEntry(candidate, found->Function);
            if (tree == 0) continue;
            if (found->Field == NoData) {
                (*me)[ObjectData::FunctionScore] = ClassScore;
            } else {
                const std::int16_t basePoints = candidate->Data.at(static_cast<std::size_t>(found->Field));
                (*me)[ObjectData::FunctionScore] = basePoints;
                if (basePoints == 0) continue;
            }
            if (check != 0 && (!RunCheck(context, candidate, check) || (*me)[ObjectData::FunctionScore] == 0))
                continue;
        }
        const std::int16_t points = (*me)[ObjectData::FunctionScore];
        const double score = Score(me, candidate, points, selector);
        if (bestScore < score) {
            bestScore = static_cast<float>(score);
            best = candidate;
        }
    }

    if (best == nullptr) return PrimitiveResult::False;
    frame.StackObject = best->StackObjectKey();
    return PrimitiveResult::True;
}

std::optional<FindBestObjectForFunctionPrimitive::FieldFunction> FindBestObjectForFunctionPrimitive::Criterion(
    XObject* me, std::int16_t selector) {
    switch (selector) {
        case 0: return FieldFunction{31, 0x12};
        case 1: return FieldFunction{32, 0x13};
        case 2: return FieldFunction{33, 0x14};
        case 3: return FieldFunction{36, 0x15};
        case 6: return FieldFunction{37, 0x18};
        case 7: return FieldFunction{38, 0x19};
        case SitSelector: {
            auto* person = dynamic_cast<XPerson*>(me);
            if (person != nullptr && person->PersonData.at(PersonFieldAt60E) <= 1)
                return FieldFunction{NoData, SitFunction};
            return std::nullopt;
        }
        case 10: return FieldFunction{61, 0x0e};
        case 11: return FieldFunction{39, 0x1c};
        case 12: return FieldFunction{64, 0x10};
        case 13: return FieldFunction{65, 0x11};
        case 14: return FieldFunction{15, 0x1d};
        case ClassSelector: return FieldFunction{NoData, 0};
        default: return std::nullopt;
    }
}

bool FindBestObjectForFunctionPrimitive::PassesRooms(SimulationWorld& world, XObject* candidate, std::uint8_t flags,
                                                     std::int16_t matchRoom) {
    if ((flags & (FlagOutside | FlagOutsideSkip | FlagSameRoom)) == 0) return true;
    const std::int16_t room = (*candidate)[ObjectData::Room];
    if ((flags & FlagOutside) != 0)
        return room == NoRoom || !(RoomExists(world, room) && !world.RoomIsOutside(room));
    if ((flags & FlagOutsideSkip) != 0)
        return room != NoRoom && !(RoomExists(world, room) && world.RoomIsOutside(room));
    if ((flags & FlagSameRoom) != 0) return room == matchRoom;
    return true;
}

bool FindBestObjectForFunctionPrimitive::RoomExists(SimulationWorld& world, std::int16_t room) {
    return world.HasRoomRecord(room);
}

bool FindBestObjectForFunctionPrimitive::RunCheck(const TreeContext& context, XObject* candidate, std::int16_t check) {
    SimulationWorld& world = *context.World;
    TreeStack* stack = context.Stack;
    if (stack == nullptr)
        throw Base::InvalidOperationException("Find Best Object for Function needs the tree stack it runs on.");
    const std::shared_ptr<const ITreeTable> scope =
        candidate->TypeRecord != nullptr ? candidate->TypeRecord->BehaviorScope : nullptr;
    if (scope == nullptr) return false;
    struct Restore {
        SimulationWorld& World;
        bool Saved;
        ~Restore() { World.SelfRemovalEndsRun = Saved; }
    };
    const Restore restore{world, world.SelfRemovalEndsRun};
    world.SelfRemovalEndsRun = false;
    return stack->RunToReturn(scope, {}, true, check, candidate->StackObjectKey());
}

double FindBestObjectForFunctionPrimitive::Score(XObject* me, XObject* candidate, std::int16_t points,
                                                 std::int16_t selector) {
    double distance = GetDistanceToPrimitive::DistanceBetween(me, candidate);
    if (selector == OutsideSelector && distance > 1) distance *= 0.5;
    const double score = points - ScoreFactor * distance;
    return score < MinimumScore ? MinimumScore : score;
}

}  // namespace SimsEngine::Simulation
