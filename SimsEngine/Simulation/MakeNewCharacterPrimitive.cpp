#include "SimsEngine/Simulation/MakeNewCharacterPrimitive.hpp"

#include <algorithm>
#include <string>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Number.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/InteractionBehaviorScope.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"
#include "SimsEngine/Simulation/WardrobeSuitService.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult MakeNewCharacterPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    CheckLocal(frame, operand[0]);
    CheckLocal(frame, operand[2]);
    CheckLocal(frame, operand[1]);

    if (ISimulationHost* host = world.Host) {
        XObject* character = host->CreateCharacter(operand[3]);
        if (character == nullptr) return PrimitiveResult::False;
        frame.StackObject = character->Id;
        return PrimitiveResult::True;
    }

    if (const auto registry = world.ObjectRegistry) {
        const std::int16_t neighborId =
            CreateNeighborFromTemplate(context, world, registry, me, frame, operand[3], frame.Locals[operand[0]],
                                       frame.Locals[operand[1]], frame.Locals[operand[2]]);
        if (neighborId == 0) return PrimitiveResult::False;
        frame.StackObject = neighborId;
        return PrimitiveResult::True;
    }

    XObject* fallback = CreateFromTemplate(world, operand[3]);
    if (fallback == nullptr) return PrimitiveResult::False;
    frame.StackObject = fallback->Id;
    return PrimitiveResult::True;
}

std::int16_t MakeNewCharacterPrimitive::CreateNeighborFromTemplate(
    const TreeContext& context, SimulationWorld& world, const std::shared_ptr<Content::ObjectRegistry>& registry,
    XObject* me, StackFrame& frame, int mode, std::int16_t colorLocal, std::int16_t age, std::int16_t gender) {
    static_cast<void>(context);
    const std::uint32_t templateGuid = mode == 1 ? 0x4a70df92u : mode == 2 ? 0x7bea0977u : 0x7fd96b54u;
    const auto templateEntry = registry->Find(templateGuid);
    if (templateEntry == nullptr) return 0;

    std::string skin = "lgt";
    if (age >= 0) {
        std::shared_ptr<const Formats::IffFile> semiGlobal;
        if (const auto* scope = dynamic_cast<const Content::BehaviorScope*>(frame.Table.get()))
            semiGlobal = scope->SemiGlobal;
        if (semiGlobal == nullptr && me->TypeRecord != nullptr) {
            if (const auto* scope = dynamic_cast<const Content::BehaviorScope*>(me->TypeRecord->BehaviorScope.get()))
                semiGlobal = scope->SemiGlobal;
        }
        const Formats::IffChunk* skinChunk =
            semiGlobal != nullptr ? semiGlobal->Find(Formats::ResourceType::Str, 0x2000) : nullptr;
        if (skinChunk != nullptr) {
            const std::vector<std::string> skinStrings =
                Formats::StringTable::Read(*semiGlobal, *skinChunk).ForLanguage(world.Language);
            if (colorLocal < 0 || colorLocal >= static_cast<int>(skinStrings.size()) ||
                skinStrings[static_cast<std::size_t>(colorLocal)].empty())
                throw SimulationException(SimulationError::InvalidSkinColor);
            skin = skinStrings[static_cast<std::size_t>(colorLocal)];
        } else {
            switch (colorLocal) {
                case 0: skin = "unknown"; break;
                case 1: skin = "lgt"; break;
                case 2: skin = "drk"; break;
                case 3: skin = "med"; break;
                default: throw SimulationException(SimulationError::InvalidSkinColor);
            }
        }
    }

    const auto guidInUse = [&world](std::uint32_t guid) {
        for (const auto& pair : world.Neighbors) {
            if (pair.second->TypeRecordKey == static_cast<int>(guid)) return true;
        }
        return false;
    };
    std::uint32_t newGuid = 0;
    do {
        const std::uint32_t high = world.NextRandom() << 16;
        newGuid = high | (world.NextRandom() & 0xffffu);
    } while (newGuid == 0 || registry->Find(newGuid) != nullptr || guidInUse(newGuid));

    const Formats::IffChunk* objdChunk = templateEntry->Chunk;
    Base::Bytes objdBytes = objdChunk->Data().ToArray();
    if (objdBytes.size() >= 0x20)
        Base::BinaryPrimitives::WriteUInt32LittleEndian(std::span<std::uint8_t>(objdBytes).subspan(0x1c, 4), newGuid);
    if (objdBytes.size() >= 0x90)
        Base::BinaryPrimitives::WriteUInt32LittleEndian(std::span<std::uint8_t>(objdBytes).subspan(0x8c, 4),
                                                        templateGuid);
    std::shared_ptr<const Formats::IffFile> clonedFile = std::make_shared<const Formats::IffFile>(
        templateEntry->File->WithChunkData(Formats::ResourceType::Objd, objdChunk->Id, objdBytes));
    const std::uint16_t bodyStringsId = templateEntry->Definition[Formats::ObjdField::BodyStringsId];
    std::string characterName;
    if (!world.NewCharacterName.empty()) {
        characterName = world.NewCharacterName;
    } else {
        const std::optional<std::string> text = world.UiTextString(142, 4);
        characterName = text ? *text : "No childname";
    }
    const int resolvedGenderMode = mode == 1   ? (gender != 0 ? 3 : 2)
                                   : mode == 2 ? (gender != 0 ? 5 : 4)
                                               : (gender != 0 ? 1 : 0);

    InteractionBehaviorRuntimeContext targetContext;
    WardrobeSuitService::PopulateContextFromEntry(registry, templateEntry.get(), world.Language, targetContext, false);

    if (age < 0) {
        if (auto* sourcePerson = dynamic_cast<XPerson*>(me)) {
            const std::shared_ptr<InteractionBehaviorScope> sourceScope = InteractionBehaviorScope::Initialize();
            InteractionBehaviorRuntimeContext* sourceContext =
                WardrobeSuitService::BeginPersonScope(world, sourcePerson, *sourceScope);
            targetContext.SetString(0x01, sourceContext->StringAt(0x01));
            targetContext.SetString(0x0d, sourceContext->StringAt(0x0d));
            targetContext.SetString(0x0e, sourceContext->StringAt(0x0e));
            targetContext.SetString(0x0f, sourceContext->StringAt(0x0f));
            targetContext.SetString(0x02, sourceContext->StringAt(0x02));
            targetContext.SetString(0x03, sourceContext->StringAt(0x03));
            sourceScope->Close();
            if (sourcePerson->Name && !Base::Trim(*sourcePerson->Name).empty()) {
                characterName = *sourcePerson->Name;
            } else if (const auto record = sourcePerson->TypeRecord;
                       record != nullptr && record->CatalogName && !Base::Trim(*record->CatalogName).empty()) {
                characterName = *record->CatalogName;
            }
        }
        clonedFile = WardrobeSuitService::CommitContextToFile(registry, clonedFile, bodyStringsId, world.Language,
                                                              targetContext);
    } else {
        const bool isChild = mode == 0 && age < 18;
        targetContext.SetString(0x0e, isChild ? "9" : "27");
        targetContext.SetString(0x01, mode == 1 ? "dog" : mode == 2 ? "cat" : isChild ? "child" : "adult");
        targetContext.SetString(0x0f, skin);
        const char* sex = "catfemale";
        switch (resolvedGenderMode) {
            case 0: sex = "male"; break;
            case 1: sex = "female"; break;
            case 2: sex = "dogmale"; break;
            case 3: sex = "dogfemale"; break;
            case 4: sex = "catmale"; break;
            default: break;
        }
        targetContext.SetString(0x0d, std::string(sex));

        if (WardrobeSuitService::HasCatalog(registry)) {
            const auto bodies = WardrobeSuitService::GetActionList(world, nullptr, &targetContext, 0, false);
            const int bodyCount = bodies != nullptr ? static_cast<int>(bodies->Entries.size()) : 0;
            if (resolvedGenderMode == 0 || resolvedGenderMode == 1) {
                const auto heads = WardrobeSuitService::GetActionList(world, nullptr, &targetContext, 0, true);
                const int headCount = heads != nullptr ? static_cast<int>(heads->Entries.size()) : 0;
                if (bodyCount == 0 || headCount == 0) return 0;

                const int headIdx = static_cast<int>(world.NextRandom() % static_cast<std::uint32_t>(headCount));
                targetContext.SetString(0x03, InteractionBehaviorActionQueryBuilder::BuildSelectedActionUpdate(
                                                  *heads->Entries[static_cast<std::size_t>(headIdx)]));
                const int bodyIdx = static_cast<int>(world.NextRandom() % static_cast<std::uint32_t>(bodyCount));
                targetContext.SetString(0x02, InteractionBehaviorActionQueryBuilder::BuildSelectedActionUpdate(
                                                  *bodies->Entries[static_cast<std::size_t>(bodyIdx)]));
            } else {
                if (bodyCount == 0) return 0;
                const std::int16_t selectedBreed = world.Dialog[PetBreedDialogIndex];
                world.Dialog[PetBreedDialogIndex] = -1;
                const int breedIdx =
                    selectedBreed >= 0 && selectedBreed < bodyCount
                        ? static_cast<int>(selectedBreed)
                        : static_cast<int>(world.NextRandom() % static_cast<std::uint32_t>(bodyCount));
                targetContext.SetString(0x02, InteractionBehaviorActionQueryBuilder::BuildSelectedActionUpdate(
                                                  *bodies->Entries[static_cast<std::size_t>(breedIdx)]));
            }
        }

        clonedFile = WardrobeSuitService::CommitContextToFile(registry, clonedFile, bodyStringsId, world.Language,
                                                              targetContext);
    }

    const std::uint16_t ctssId = templateEntry->Definition[Formats::ObjdField::CatalogStringsId];
    if (ctssId != 0) {
        if (const Formats::IffChunk* ctssChunk = clonedFile->Find(Formats::ResourceType::Ctss, ctssId)) {
            const Formats::StringTable ctssTable = Formats::StringTable::Read(*clonedFile, *ctssChunk);
            std::vector<std::string> existingCtss = ctssTable.ForLanguage(world.Language);
            if (existingCtss.empty())
                existingCtss.push_back(characterName);
            else
                existingCtss[0] = characterName;
            clonedFile = std::make_shared<const Formats::IffFile>(clonedFile->WithChunkDataResized(
                Formats::ResourceType::Ctss, ctssId, ctssTable.WriteLanguageValues(existingCtss, world.Language)));
        }
    }

    const auto checkedShort = [](int value) {
        if (value > 0x7fff || value < -0x8000)
            throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
        return static_cast<std::int16_t>(value);
    };
    int slot = -1;
    const int limit = world.NeighborRosterComplete ? static_cast<int>(world.NeighborWalkOrder.size())
                                                   : world.CompleteNeighborSlotPrefix;
    for (int i = 0; i < limit; i++) {
        if (world.NeighborWalkOrder.at(static_cast<std::size_t>(i)) == nullptr &&
            !world.Neighbors.ContainsKey(checkedShort(i + 1))) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        slot = static_cast<int>(world.NeighborWalkOrder.size());
        world.NeighborWalkOrder.push_back(nullptr);
    }
    while (world.Neighbors.ContainsKey(checkedShort(slot + 1))) {
        slot = static_cast<int>(world.NeighborWalkOrder.size());
        world.NeighborWalkOrder.push_back(nullptr);
    }

    const std::int16_t neighborId = checkedShort(slot + 1);
    std::string number = std::to_string(neighborId);
    if (number.size() < 5) number.insert(0, 5 - number.size(), '0');
    registry->RegisterFile(clonedFile, "User" + number + ".iff", Content::ObjectScan::People);
    registry->DirtyPeopleGuids.Add(newGuid);
    auto clonedEntry = registry->Find(newGuid);
    if (clonedEntry == nullptr) clonedEntry = templateEntry;
    std::vector<std::int16_t> definition;
    for (const std::uint16_t value : clonedEntry->Definition.Fields())
        definition.push_back(static_cast<std::int16_t>(value));
    const auto neighbor = std::make_shared<NeighborState>(neighborId, std::move(definition));
    neighbor->Name = characterName;
    neighbor->TypeRecordKey = static_cast<int>(newGuid);
    neighbor->PersonRecordVersion = 9;
    neighbor->FriendEligibilityObjectFlagsB4 = 4u;
    auto* source = dynamic_cast<XPerson*>(me);
    neighbor->PersonData[static_cast<std::size_t>(PersonData::PersonAge)] =
        age < 0 && source != nullptr ? (*source)[PersonData::PersonAge] : age;
    neighbor->PersonData[static_cast<std::size_t>(PersonData::Gender)] =
        age < 0 && source != nullptr ? (*source)[PersonData::Gender] : gender;
    neighbor->PersonData[65] = static_cast<std::int16_t>(resolvedGenderMode);
    world.ClearRemovedNeighbor(neighborId);
    world.Neighbors.Set(neighborId, neighbor);
    world.NeighborWalkOrder[static_cast<std::size_t>(slot)] = neighbor;
    return neighborId;
}

XObject* MakeNewCharacterPrimitive::CreateFromTemplate(SimulationWorld& world, int mode) {
    if (!world.ObjectFactory) return nullptr;
    return world.ObjectFactory(mode == 1 ? 0x4a70df92 : mode == 2 ? 0x7bea0977 : 0x7fd96b54);
}

void MakeNewCharacterPrimitive::CheckLocal(StackFrame& frame, std::uint8_t index) {
    if (index >= frame.Locals.size()) throw SimulationException(SimulationError::StackNumberOutOfRange);
}

}  // namespace SimsEngine::Simulation
