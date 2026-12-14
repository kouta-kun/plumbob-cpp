#pragma once

// Forward declarations for the Simulation headers. No C# counterpart.

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/Memory.hpp"
#include "Base/Numerics.hpp"

namespace SimsEngine::Formats {
class Bhav;
struct BhavInstruction;
struct FameTuning;
class Family;
class IffFile;
struct Interaction;
class InteractionTable;
struct LotObject;
class LotObjects;
struct Neighbor;
class NeighborhoodData;
class Neighbors;
struct ObjectState;
struct ObjectTypeEntry;
struct PersonAction;
struct PersonState;
struct PersonValueEntry;
class SimulationState;
class SimulatorConstants;
struct BudgetDay;
}  // namespace SimsEngine::Formats

namespace SimsEngine::Content {
struct BehaviorScope;
class GlobalLibrary;
struct ObjectEntry;
class ObjectRegistry;
class CharacterSearchPath;
}  // namespace SimsEngine::Content

// Declared by the World port.
namespace SimsEngine::World {
class RoomMap;
class RoomLightCoordinateGrid;
struct RoomScoreTuning;
class LotTiles;
class LotTerrain;
class LotFoundation;
}  // namespace SimsEngine::World

namespace SimsEngine::Simulation {

struct ObjectPosition;

class ActionQueueSlot;
class AssociatedPlacementHelper;
class AvatarAnimationPlayback;
struct AvatarAnimationClip;
struct AvatarAnimationSoundEvent;
class AvatarInventory;
class FanSeasons;
struct FindBestInteractionTuning;
struct FindLocationParams;
struct GenericSimsCallPendingRequest;
class GenericSimsCallRecordTarget;
class InteractionBehaviorAction;
class InteractionBehaviorActionList;
class InteractionBehaviorRuntimeContext;
class InteractionBehaviorScope;
class InteractionMenuContext;
class InteractionScopeTable;
class NeighborState;
class RelationshipTable;
class ObjectRuntimeSlot;
class ISimulationHost;
class ISimulationAutonomyHost;
class ISimulationCareerHost;
class IFamilyBudget;
class INeighborhoodFamilies;
class ISimulationMenuTextSources;
class ITreeTable;
class RoutingSlotRequest;
struct RouteState;
struct RouteWaypoint;
class SimulationDialogRecord;
class SimulationWorld;
class StackFrame;
struct SpecialEffectRequest;
struct TreeContext;
class TreeStack;
class TypeRecord;
class Variable;
class XObject;
class XPerson;

}  // namespace SimsEngine::Simulation
