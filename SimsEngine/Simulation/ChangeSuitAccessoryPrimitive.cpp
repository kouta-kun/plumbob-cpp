#include "SimsEngine/Simulation/ChangeSuitAccessoryPrimitive.hpp"

#include <algorithm>
#include <string>

#include "Base/Exceptions.hpp"
#include "Base/Number.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/FanRainwear.hpp"
#include "SimsEngine/Simulation/FanSeasons.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"
#include "SimsEngine/World/MaterialFiles.hpp"

namespace SimsEngine::Simulation {

namespace {

// name.EndsWith(".apr", StringComparison.OrdinalIgnoreCase)
bool EndsWithApr(const std::string& name) {
    return name.size() >= 4 && Base::EqualsOrdinalIgnoreCase(std::string_view(name).substr(name.size() - 4), ".apr");
}

const Content::BehaviorScope* AsBehaviorScope(const ITreeTable* table) {
    return dynamic_cast<const Content::BehaviorScope*>(table);
}

}  // namespace

PrimitiveResult ChangeSuitAccessoryPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    const std::uint8_t index = operand[0];
    const std::uint8_t mode = operand[1];
    const std::uint8_t flags = operand[2];
    if (mode == RandomVariantMode) return ChooseVariant(context, index, flags);
    if (mode != 0 && mode != 2) throw SimulationException(SimulationError::InvalidSuitLocation);

    const Content::BehaviorScope* scope = mode == 2 ? AsBehaviorScope(context.Frame->Table.get()) : nullptr;
    if (scope == nullptr && mode == 2) {
        XObject* stackObject = context.StackObject();
        if (stackObject != nullptr && stackObject->TypeRecord != nullptr)
            scope = AsBehaviorScope(stackObject->TypeRecord->BehaviorScope.get());
    }
    if (scope == nullptr && context.Me->TypeRecord != nullptr)
        scope = AsBehaviorScope(context.Me->TypeRecord->BehaviorScope.get());
    if (scope == nullptr) scope = AsBehaviorScope(context.Frame->Table.get());
    if (scope == nullptr) throw SimulationException(SimulationError::InvalidSuitLocation);
    const auto file = mode == 0 ? scope->Global : scope->Private;
    const Formats::IffChunk* chunk = file->Find(Formats::ResourceType::Str, 304);
    if (chunk == nullptr) throw SimulationException(SimulationError::InvalidSuitLocation);
    const std::vector<std::string> strings =
        Formats::StringTable::Read(*file, *chunk).ForLanguage(context.World->Language);
    const int entry = index;
    if (entry >= static_cast<int>(strings.size()) || Base::Trim(strings[static_cast<std::size_t>(entry)]).empty())
        throw SimulationException(SimulationError::InvalidSuitIndex,
                                  "STR# 304 entry " + std::to_string(entry) + " is empty or missing in " +
                                      file->Source() + " (" + std::to_string(strings.size()) + " entries)");

    std::string appearance{Base::Trim(strings[static_cast<std::size_t>(entry)])};
    if (!EndsWithApr(appearance)) appearance += ".apr";
    XPerson* person = Person(context);
    if (!person->SavedCharacter)
        throw Base::InvalidOperationException("Person " + std::to_string(person->Id) +
                                              " has no saved character state for a suit change.");
    const Formats::PersonCharacter& character = *person->SavedCharacter;
    std::vector<Formats::PersonCharacter::Pair> appearances = character.ExtraParts;
    const std::string wanted = NormalizeAppearance(appearance);
    const auto existing = std::find_if(appearances.begin(), appearances.end(), [&wanted](const auto& part) {
        return NormalizeAppearance(part.first) == wanted;
    });
    if ((flags & 1) != 0) {
        if (existing != appearances.end()) appearances.erase(existing);
    } else if (existing == appearances.end()) {
        appearances.emplace_back(appearance, "");
    }
    person->SavedCharacter->ExtraParts = appearances;
    if (person->PresentationCharacter) person->PresentationCharacter->ExtraParts = appearances;
    return PrimitiveResult::True;
}

std::string ChangeSuitAccessoryPrimitive::NormalizeAppearance(const std::string& name) {
    return World::MaterialFiles::ToLowerInvariant(EndsWithApr(name) ? name : name + ".apr");
}

PrimitiveResult ChangeSuitAccessoryPrimitive::ChooseVariant(const TreeContext& context, std::uint8_t index,
                                                            std::uint8_t flags) {
    XPerson* person = Person(context);
    if ((flags & 1) != 0) return PrimitiveResult::True;
    const std::int16_t tryOn = (*person)[PersonData::CostumeTrunkOffsetHouseParty];
    if (index < 8) {
        (*person)[PersonData::CostumeTrunkOffsetHouseParty] = 0;
    } else {
        SimulationWorld& world = *context.World;
        const std::int16_t previous = (*person)[PersonData::CostumeTrunkOffsetHouseParty];
        const std::int16_t age = (*person)[PersonData::PersonAge];
        const bool ageDrawsTen = age == 0 || age > MaximumChildAge;
        std::int16_t variant = 0;
        if (index == (*person)[PersonData::CurrentOutfit]) {
            variant = ageDrawsTen ? DrawDifferentVariant(world, previous)
                                  : static_cast<std::int16_t>(previous == 0 ? 1 : 0);
        } else {
            variant = ageDrawsTen ? static_cast<std::int16_t>(world.NextRandom() % VariantCount)
                                  : static_cast<std::int16_t>(world.NextRandom() & 1);
        }
        (*person)[PersonData::CostumeTrunkOffsetHouseParty] = variant;
    }
    (*person)[PersonData::CurrentOutfit] = index;
    if (index == FanRainwear::Outfit) {
        if (const auto seasons = context.World->FanSeasons) {
            (*person)[PersonData::CostumeTrunkOffsetHouseParty] = FanRainwear::TryOnOffsetAfterChange(tryOn);
            if (!seasons->HasRaincoat(person)) (*person)[PersonData::CurrentOutfit] = 0;
        }
    }
    return PrimitiveResult::True;
}

std::int16_t ChangeSuitAccessoryPrimitive::DrawDifferentVariant(SimulationWorld& world, std::int16_t previous) {
    std::uint32_t draw = 0;
    do {
        draw = world.NextRandom() % VariantCount;
    } while (draw == static_cast<std::uint32_t>(static_cast<std::int32_t>(previous)));
    return static_cast<std::int16_t>(draw);
}

XPerson* ChangeSuitAccessoryPrimitive::Person(const TreeContext& context) {
    if (auto* person = dynamic_cast<XPerson*>(context.Me)) return person;
    throw Base::InvalidOperationException("Object " + std::to_string(context.Me->Id) +
                                          " is not a person; FUN_0045cd1f runs for persons only.");
}

}  // namespace SimsEngine::Simulation
