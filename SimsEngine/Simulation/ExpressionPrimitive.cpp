#include "SimsEngine/Simulation/ExpressionPrimitive.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

const std::array<bool, 21> ExpressionPrimitive::Writes = {false, false, false, true, true, true, true,
                                                          true,  false, true,  true, true, true, true,
                                                          false, false, false, true, true, true, true};

bool ExpressionPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    const auto lhsData = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    const auto rhsData = static_cast<std::int16_t>(operand[2] | operand[3] << 8);
    const std::uint8_t op = operand[5];
    const auto lhsOwner = static_cast<DataOwner>(static_cast<std::int8_t>(operand[6]));
    const auto rhsOwner = static_cast<DataOwner>(static_cast<std::int8_t>(operand[7]));
    return Execute(context, lhsOwner, lhsData, static_cast<ExpressionOperator>(op), rhsOwner, rhsData);
}

bool ExpressionPrimitive::Execute(const TreeContext& context, DataOwner lhsOwner, std::int16_t lhsData,
                                  ExpressionOperator op, DataOwner rhsOwner, std::int16_t rhsData) {
    const bool writes = static_cast<std::size_t>(op) < Writes.size() && Writes[static_cast<std::size_t>(op)];
    std::int16_t rhs = Variables::Get(context, rhsOwner, rhsData);
    std::int16_t stairThreshold = 0;
    if (!writes && lhsOwner == DataOwner::My && lhsData == static_cast<std::int16_t>(ObjectData::Room) &&
        rhsOwner == DataOwner::Literal && rhsData == 0x0400 &&
        TryResolveStairUpperRoomThreshold(context, stairThreshold)) {
        rhs = stairThreshold;
    }
    Variable lhs = writes ? Variables::Reference(context, lhsOwner, lhsData)
                          : Variable::ReadOnly(Variables::Get(context, lhsOwner, lhsData));
    bool onUpperLevel = false;
    if (!writes && lhsOwner == DataOwner::My && lhsData == static_cast<std::int16_t>(ObjectData::Room) &&
        rhsOwner == DataOwner::Literal && rhsData == 0x0400 && TryResolveBasementStairSide(context, onUpperLevel)) {
        lhs = Variable::ReadOnly(onUpperLevel ? static_cast<std::int16_t>(0x0400) : static_cast<std::int16_t>(0));
    }
    const std::int16_t left = lhs.Value();
    bool result = false;
    switch (op) {
        case ExpressionOperator::GreaterThan: result = rhs < left; break;
        case ExpressionOperator::LessThan: result = left < rhs; break;
        case ExpressionOperator::EqualTo: result = left == rhs; break;
        case ExpressionOperator::GreaterThanOrEqualTo: result = rhs <= left; break;
        case ExpressionOperator::LessThanOrEqualTo: result = left <= rhs; break;
        case ExpressionOperator::NotEqualTo: result = left != rhs; break;
        case ExpressionOperator::AddTo:
            Arithmetic(lhs, rhs, [](int a, int b) { return a + b; }, [](float a, float b) { return b + a; });
            result = true;
            break;
        case ExpressionOperator::SubtractFrom:
            Arithmetic(lhs, rhs, [](int a, int b) { return a - b; }, [](float a, float b) { return a - b; });
            result = true;
            break;
        case ExpressionOperator::AssignTo:
            Arithmetic(lhs, rhs, [](int, int b) { return b; }, [](float, float b) { return b; });
            result = true;
            break;
        case ExpressionOperator::MultiplyBy:
            Arithmetic(lhs, rhs, [](int a, int b) { return a * b; }, [](float a, float b) { return b * a; });
            result = true;
            break;
        case ExpressionOperator::DivideBy:
            if (rhs == 0) throw SimulationException(SimulationError::DivideByZero);
            Arithmetic(lhs, rhs, [](int a, int b) { return a / b; }, [](float a, float b) { return a / b; });
            result = true;
            break;
        case ExpressionOperator::IsFlagSet:
            result = (Flag(rhs) & left) != 0;
            break;
        case ExpressionOperator::SetFlag: {
            const int flag = Flag(rhs);
            const Variable variable = ShortOnly(lhs);
            variable.SetShort(static_cast<std::int16_t>(static_cast<std::uint16_t>(lhs.Short()) |
                                                        static_cast<std::uint16_t>(flag)));
            result = true;
            break;
        }
        case ExpressionOperator::ClearFlag: {
            const int flag = Flag(rhs);
            const Variable variable = ShortOnly(lhs);
            variable.SetShort(static_cast<std::int16_t>(static_cast<std::uint16_t>(lhs.Short()) &
                                                        ~static_cast<std::uint16_t>(flag)));
            result = true;
            break;
        }
        case ExpressionOperator::IncrementAndLessThan:
            result = Step(lhs, 1) < rhs;
            break;
        case ExpressionOperator::DecrementAndGreaterThan:
            result = rhs < Step(lhs, -1);
            break;
        case ExpressionOperator::ModuloBy: {
            ShortOnly(lhs);
            if (rhs == 0) throw SimulationException(SimulationError::DivideByZero);
            const std::int16_t a = lhs.Short() < 0 ? static_cast<std::int16_t>(-lhs.Short()) : lhs.Short();
            const std::int16_t b = rhs < 0 ? static_cast<std::int16_t>(-rhs) : rhs;
            lhs.SetShort(static_cast<std::int16_t>(a % b));
            result = true;
            break;
        }
        case ExpressionOperator::AndWith: {
            const Variable variable = ShortOnly(lhs);
            variable.SetShort(static_cast<std::int16_t>(lhs.Short() & rhs));
            result = true;
            break;
        }
        case ExpressionOperator::OrWith: {
            const Variable variable = ShortOnly(lhs);
            variable.SetShort(static_cast<std::int16_t>(lhs.Short() | rhs));
            result = true;
            break;
        }
        case ExpressionOperator::XorWith: {
            const Variable variable = ShortOnly(lhs);
            variable.SetShort(static_cast<std::int16_t>(lhs.Short() ^ rhs));
            result = true;
            break;
        }
        case ExpressionOperator::AssignSquareRoot: {
            const Variable variable = ShortOnly(lhs);
            variable.SetShort(Variable::Truncate(std::sqrt(static_cast<double>(rhs))));
            result = true;
            break;
        }
        default:
            throw SimulationException(SimulationError::BadOperator);
    }
    if (writes && lhs.IsFloat() &&
        (lhsOwner == DataOwner::MyMotive || lhsOwner == DataOwner::StackObjectMotive ||
         lhsOwner == DataOwner::StackObjectMotiveByTemporary))
        lhs.SetFloat(std::clamp(lhs.Float(), MotiveMinimum, MotiveMaximum));
    return result;
}

Variable ExpressionPrimitive::ShortOnly(Variable variable) {
    if (variable.IsShort()) return variable;
    throw SimulationException(SimulationError::ExpressionAttemptingToWriteInAReadOnlyArea);
}

void ExpressionPrimitive::Arithmetic(Variable lhs, std::int16_t rhs, const std::function<int(int, int)>& onShort,
                                     const std::function<float(float, float)>& onFloat) {
    if (lhs.IsShort())
        lhs.SetShort(static_cast<std::int16_t>(onShort(lhs.Short(), rhs)));
    else if (lhs.IsFloat())
        lhs.SetFloat(onFloat(lhs.Float(), static_cast<float>(rhs)));
    else
        throw SimulationException(SimulationError::ExpressionAttemptingToWriteInAReadOnlyArea);
}

// Flag operations use 1-based indexing (1 through 16); flag index 0 tests the sign bit without
// modifying the value.
int ExpressionPrimitive::Flag(std::int16_t rhs) {
    if (static_cast<std::uint16_t>(rhs) > 16) throw SimulationException(SimulationError::FlagReferenceIsOutOfRange);
    return static_cast<int>(1u << ((static_cast<std::int8_t>(rhs) - 1) & 31));
}

std::int16_t ExpressionPrimitive::Step(Variable lhs, int by) {
    if (lhs.IsShort()) {
        const auto value = static_cast<std::int16_t>(lhs.Short() + by);
        lhs.SetShort(value);
        return value;
    }
    if (lhs.IsFloat()) {
        lhs.SetFloat(lhs.Float() + static_cast<float>(by));
        return Variable::Truncate(lhs.Float());
    }
    throw SimulationException(SimulationError::ExpressionAttemptingToWriteInAReadOnlyArea);
}

bool ExpressionPrimitive::TryResolveBasementStairSide(const TreeContext& context, bool& onUpperLevel) {
    onUpperLevel = false;
    XObject* target = context.StackObject();
    if (target == nullptr || target->RuntimeClass != Formats::ObjectClass::Portal) return false;

    bool spansBasement = false;
    bool spansGround = false;
    for (const XObject* member : context.World->MultiTileMembers(target)) {
        spansBasement |= LotGeometry::IsBasement(member->Position.Height);
        spansGround |= member->Position.Height == 1;
    }
    if (!spansBasement || !spansGround) return false;

    onUpperLevel = !LotGeometry::IsBasement(context.Me->Position.Height);
    return true;
}

bool ExpressionPrimitive::TryResolveStairUpperRoomThreshold(const TreeContext& context, std::int16_t& threshold) {
    threshold = 0x0400;
    XObject* target = context.StackObject();
    if (target == nullptr || target->RuntimeClass != Formats::ObjectClass::Portal) return false;

    const std::vector<XObject*> members = context.World->MultiTileMembers(target);
    if (members.size() < 2) return false;

    int minHeight = std::numeric_limits<int>::max();
    int maxHeight = std::numeric_limits<int>::min();
    for (const XObject* member : members) {
        const int h = member->Position.Height;
        if (h <= 0) continue;
        if (h < minHeight) minHeight = h;
        if (h > maxHeight) maxHeight = h;
    }

    if (minHeight < 2 || maxHeight <= minHeight || maxHeight > LotGeometry::MaxSupportedStories) return false;

    const int scaled = (maxHeight - 1) * 0x0400;
    if (scaled > std::numeric_limits<std::int16_t>::max())
        throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    threshold = static_cast<std::int16_t>(scaled);
    return true;
}

}  // namespace SimsEngine::Simulation
