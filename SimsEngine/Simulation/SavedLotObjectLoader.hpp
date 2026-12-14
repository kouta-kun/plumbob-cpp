#pragma once

#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/ObjectTypeTable.hpp"
#include <span>

namespace SimsEngine::Simulation {

class SavedLotObjectLoader {
private:
    static const Formats::ResourceType ObjectTypesType;
    static const Formats::ResourceType LotObjectsType;
    static const Formats::ResourceType TypeAttributesType;
    static const Formats::ResourceType SlotsType;
    static const Base::HashSet<std::int16_t> GenericSimsCallPersonRecordTypes;

public:
    using Registry = std::shared_ptr<Content::ObjectRegistry>;
    using TypeAttributeMap = Base::Dictionary<std::uint32_t, std::vector<std::int16_t>>;
    using FamilyNumberMap = Base::Dictionary<std::uint32_t, int>;
    using RoomMaps = Base::Dictionary<int, std::shared_ptr<World::RoomMap>>;

    static std::unique_ptr<SimulationWorld> Load(const Formats::IffFile& lot, const Registry& registry,
                                                 Content::GlobalLibrary& library, std::uint8_t language = 1,
                                                 const Formats::IffFile* neighborhood = nullptr);

private:
    static std::optional<std::vector<XObject*>> CreateObjectGroup(SimulationWorld& world, std::uint32_t guid,
                                                                  const Registry& registry,
                                                                  Content::GlobalLibrary& library,
                                                                  std::uint8_t language, bool registerSavedType);
    static int InstanceAttributeCount(const Content::ObjectEntry& entry);

public:
    static XObject* CreateInstance(SimulationWorld& world, std::uint32_t guid, const Registry& registry,
                                   Content::GlobalLibrary& library, std::uint8_t language, bool registerSavedType,
                                   bool toolObject = false);

private:
    struct FunctionPair {
        std::uint16_t Guard = 0;
        std::uint16_t Action = 0;
    };
    static std::vector<std::uint16_t> SafeActionFunctions(const Content::ObjectEntry& entry);
    static std::vector<FunctionPair> SafeFunctionEntries(const Content::ObjectEntry& entry);
    static std::optional<std::string> SafeCatalogString(const Content::ObjectEntry& entry, int index,
                                                        std::uint8_t language);
    static std::shared_ptr<const Formats::InteractionTable> SafeFindInteractionTable(
        const Content::ObjectEntry& entry, const Content::BehaviorScope* scope, std::uint8_t language,
        const std::shared_ptr<const Content::ObjectEntry>& masterFallback);

public:
    static std::optional<std::int16_t> AnimatorBodyStringMode(const Content::ObjectEntry& entry, std::uint8_t language);
    static std::optional<std::int16_t> MapAnimatorBodyString13(const std::string& value);

private:
    static std::optional<Formats::PersonCharacter> DefaultPersonCharacter(const Content::ObjectEntry& entry,
                                                                          std::uint8_t language);

public:
    static std::uint32_t SavedTreeFingerprint(const ITreeTable* scope, std::uint16_t root);
    static RoomMaps ReadRoomMaps(const Formats::IffFile& lot, int simulationVersion, int minLevels = 2);
    static Base::Bytes ReadPlacementEligibilityGrid(const Formats::IffFile& lot, int simulationVersion);
    static std::unique_ptr<SimulationWorld> Restore(
        const std::vector<Formats::LotObject>& savedObjects, const std::vector<Formats::ObjectTypeEntry>& savedTypes,
        const std::function<std::shared_ptr<const Content::ObjectEntry>(std::uint32_t)>& findDefinition,
        const std::function<std::shared_ptr<const ITreeTable>(const Content::ObjectEntry&)>& findBehaviorScope,
        const TypeAttributeMap* attributesByGuid = nullptr, int objectManagerVersion = 0x39,
        const Registry& typeRegistry = nullptr, const Formats::Neighbors* savedNeighbors = nullptr,
        const Formats::SimulationState* savedSimulationState = nullptr, std::uint8_t language = 1,
        const FamilyNumberMap* familyNumbersByGuid = nullptr);

private:
    static void RestorePendingActionRequests(SimulationWorld& world);

public:
    static void RepairLegacyMissingMotiveChanges(SimulationWorld& world);

private:
    static void TryRunLegacyMotiveDeltaSetup(SimulationWorld& world, XPerson* person,
                                             const std::shared_ptr<const Content::BehaviorScope>& scope,
                                             std::int16_t treeId, std::int16_t stackObject);
    static void RepairLegacyZeroCodeOwners(SimulationWorld& world, XObject* owner);
    static void InitializeGenericSimsCallPersonTypeRecords(XObject* instance, const Registry& typeRegistry,
                                                           std::uint8_t language);
    static std::shared_ptr<Formats::IffFile> OpenAdjacentNeighborhoodFile(const Formats::IffFile& lot);
    static int TypeAttributeCount(const Content::ObjectEntry& entry, std::uint32_t typeAttributeGuid,
                                  const Registry& registry);
    static std::optional<TypeAttributeMap> ReadMergedTypeAttributes(const Formats::IffFile& lot,
                                                                    const Formats::IffFile* neighborhood = nullptr);
    static std::shared_ptr<Formats::Neighbors> ReadAdjacentNeighbors(const Formats::IffFile& lot,
                                                                     const Formats::IffFile* neighborhood = nullptr);
    static std::optional<FamilyNumberMap> ReadAdjacentFamilyNumbers(const Formats::IffFile& lot,
                                                                    const Formats::IffFile* neighborhood = nullptr);
    static void RestoreNeighbors(SimulationWorld& world, const Formats::Neighbors& savedNeighbors,
                                 const Registry& registry, const FamilyNumberMap* familyNumbersByGuid);
    static void RestoreCatalogNeighbors(SimulationWorld& world, const Registry& registry,
                                        const FamilyNumberMap* familyNumbersByGuid);
    static void ApplyLoadedClockEligibility(SimulationWorld& world, XObject* instance, std::uint32_t effectiveGuid,
                                            int version, std::optional<int> savedFlags);
    static Formats::ResourceFormatException MissingChunk(const Formats::IffFile& lot, Formats::ResourceType type);
    static void PadSlotVector(XObject* instance);
    static void RestoreSlotDefinitions(XObject* instance, const Content::ObjectEntry& entry);
    static void RestoreObjectSlotDefinitions(XObject* instance, const Content::ObjectEntry& entry);

public:
    static std::optional<std::uint32_t> PlaceholderGuid(const Formats::ObjectTypeEntry& type,
                                                        const Formats::PersonState* person = nullptr);
};

}  // namespace SimsEngine::Simulation
