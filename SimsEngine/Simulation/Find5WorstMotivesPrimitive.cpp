#include "SimsEngine/Simulation/Find5WorstMotivesPrimitive.hpp"

#include <string>
#include <utility>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

const std::array<Motive, 8> Find5WorstMotivesPrimitive::Candidates = {
    Motive::Energy,  Motive::Comfort, Motive::Hunger, Motive::Hygiene,
    Motive::Bladder, Motive::Room,    Motive::Social, Motive::Fun};

PrimitiveResult Find5WorstMotivesPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    const auto subject = static_cast<std::int16_t>(operand[4] | operand[5] << 8);
    const auto searchType = static_cast<std::uint16_t>(operand[6] | operand[7] << 8);
    XPerson* person = Subject(context, subject);
    if (searchType > MaximumSearchType) throw SimulationException(SimulationError::SearchTypeIsInvalid);
    const std::vector<Motive> worst = WorstFirst(person);
    for (int index = 0; index < Found; index++)
        context.Me->Temporaries.at(static_cast<std::size_t>(index)) =
            static_cast<std::int16_t>(worst[static_cast<std::size_t>(index)]);
    return PrimitiveResult::True;
}

XPerson* Find5WorstMotivesPrimitive::Subject(const TreeContext& context, std::int16_t subject) {
    XObject* item = nullptr;
    switch (subject) {
        case 1: item = context.World->ObjectByStackObject(context.Me, context.Frame->StackObject); break;
        case 2: item = nullptr; break;
        default: item = context.Me; break;
    }
    if (item == nullptr || item->Definition.at(TypeField) != XPerson::PersonType)
        throw SimulationException(SimulationError::ReferenceToTreeParameterWhenNoParameterExists);
    if (auto* person = dynamic_cast<XPerson*>(item)) return person;
    throw Base::InvalidOperationException("Object " + std::to_string(item->Id) +
                                          " has the person type but no person data.");
}

std::vector<Motive> Find5WorstMotivesPrimitive::WorstFirst(XPerson* person) {
    std::vector<Motive> list(Candidates.begin(), Candidates.end());
    for (std::size_t end = list.size() - 1; end > 0; end--) {
        std::size_t best = 0;
        for (std::size_t current = 1; current <= end; current++)
            if (Compare(person, list[current], list[best]) > 0) best = current;
        std::swap(list[best], list[end]);
    }
    return list;
}

int Find5WorstMotivesPrimitive::Compare(XPerson* person, Motive first, Motive second) {
    const double difference = static_cast<double>((*person)[first]) - (*person)[second];
    if (difference < -Tolerance) return -1;
    return difference > Tolerance ? 1 : 0;
}

}  // namespace SimsEngine::Simulation
