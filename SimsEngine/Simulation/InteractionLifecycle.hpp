#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/Simulation/Names.hpp"
#include <deque>
#include <set>

namespace SimsEngine::Simulation {

class InteractionLifecycle {
public:
    static constexpr std::uint16_t AcquireLaneOpcode = 0x00F0;
    static constexpr std::uint16_t ReleaseLaneOpcode = 0x00F1;
    static constexpr std::uint16_t SetAttachmentOpcode = 0x00F2;
    static constexpr std::uint16_t InterruptRequestedOpcode = 0x00F3;

private:
    static constexpr std::uint8_t SupportedVersion = 1;
    static constexpr std::uint8_t RinkCapability = 1;
    static constexpr std::uint8_t AcquireBit = 1;
    static constexpr std::uint8_t ReleaseBit = 2;
    static constexpr std::uint8_t AttachmentBit = 4;
    static constexpr std::uint8_t InterruptBit = 8;

public:
    static constexpr const char* SkateAttachment = "ice-rink.skates";

    static PrimitiveResult Execute(const TreeContext& context, const Formats::BhavInstruction& instruction);

private:
    struct Waiter {
        XPerson* Actor = nullptr;
        int ActionSequence = 0;
    };
    struct Lease {
        XPerson* Actor = nullptr;
        int ActionSequence = 0;
        int Lane = 0;
    };
    struct RinkState {
        XObject* Rink = nullptr;
        int LaneCount = 0;
        Base::Dictionary<int, Lease> Leases;
        std::deque<std::shared_ptr<Waiter>> Waiters;
        Base::HashSet<int> UsedLanes;
    };

    static bool HasRinkCapability(const Formats::IffFile& file);
    static std::uint8_t ReadCapabilityMask(const Formats::IffFile& file);
    static PrimitiveResult Acquire(const TreeContext& context, Base::ByteSpan operand);
    static PrimitiveResult Release(const TreeContext& context, Base::ByteSpan operand);
    static PrimitiveResult SetAttachment(const TreeContext& context, Base::ByteSpan operand);
    static PrimitiveResult InterruptRequested(const TreeContext& context, Base::ByteSpan operand);
    static void ValidateZeroPadding(Base::ByteSpan operand, int used, const std::string& operation);
    static SimulationException BadOperand(const std::string& operation, const std::string& detail);
    PrimitiveResult Acquire(XObject* rink, XPerson* actor, int actionSequence, int laneCount, int& lane);
    void Release(XObject* rink, XPerson* actor, int actionSequence);

public:
    bool OwnsAction(XObject* rink, XPerson* actor, int actionSequence) const;
    int LeaseCount(XObject* rink) const;
    int WaiterCount(XObject* rink) const;

private:
    static void SetAttachment(XPerson* actor, bool visible);

public:
    bool InterruptRequested(XPerson* actor, int actionSequence) const;
    bool ExitRequested(XPerson* actor, int actionSequence) const;
    bool TryRequestGracefulExit(XPerson* actor, int actionSequence);
    void FinalizeAction(XPerson* actor, int actionSequence);
    void CancelWaiter(XObject* rink, XPerson* actor, int actionSequence);
    void FinalizeActor(XPerson* actor);
    void FinalizeRink(XObject* rink);

private:
    static void RemoveWaiter(RinkState& state, XPerson* actor, int actionSequence);
    void Prune(const std::shared_ptr<RinkState>& state);

    Base::Dictionary<std::int16_t, std::shared_ptr<RinkState>> rinks_;
    std::set<std::pair<std::int16_t, int>> exitRequests_;  // (Actor, Sequence); never enumerated
};

}  // namespace SimsEngine::Simulation
