#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class AnimateSimPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr std::uint8_t StoreEventInLocal = 0x20;
    static constexpr std::uint8_t AnimationIdFromParameter = 0x04;
    static constexpr std::uint8_t PlayBackwardsFlag = 0x02;
    static constexpr std::uint8_t HurryFlag = 0x08;
    static void WriteEventResult(const TreeContext& context, std::uint8_t flags, std::uint8_t localEventIndex, std::int16_t value);
    static bool TryConsumeNullPlaybackExpectedEvent(XPerson* person, std::int16_t value, std::int8_t expectedCount,
                                                    std::int16_t& expectedValue);
    static std::optional<std::int16_t> TakeNullPlaybackMissingExpectedEvent(XPerson* person, std::int8_t expectedCount);
    static void ClearCarryForPrimaryStart(XPerson* person);
    static void RecordMissingAnimation(const TreeContext& context, XPerson* person, std::uint8_t source, std::int16_t id, std::uint8_t mode,
                                       std::optional<int> targetGuid, std::optional<std::uint16_t> tableId);
    static std::shared_ptr<const AvatarAnimationClip> ResolveClip(const TreeContext& context, XPerson* person, std::uint8_t source, std::int16_t id,
                                                                  bool idFromParameter, std::uint8_t flags,
                                                                  std::optional<int>& targetGuid,
                                                                  std::optional<std::uint16_t>& resolvedTableId);
    static std::shared_ptr<const AvatarAnimationClip> SanitizePetClip(SimulationWorld& world, XPerson* person, bool isPet,
                                                                      const std::shared_ptr<const AvatarAnimationClip>& clip);
    static void RunMissingAnimationTree(const TreeContext& context, XPerson* person);
    static XPerson* Person(const TreeContext& context);
};

}  // namespace SimsEngine::Simulation
