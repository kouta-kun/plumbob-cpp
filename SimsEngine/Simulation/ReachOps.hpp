#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/ObjectPosition.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

class IReachOps {
public:
    virtual ~IReachOps() = default;
    virtual HolderValue GrabHolder(XObject* target) = 0;
    virtual float SlotPosition(XObject* holder, int slot) = 0;
    virtual int SlotCount(XObject* item) = 0;
    virtual bool NextAvatarEvent(XPerson* me, int& code) = 0;
    virtual bool ReachAnimationDone(XPerson* me) = 0;
    virtual void FinishReach(XPerson* me) = 0;
    virtual bool StartReachAnimation(XPerson* me, float position) = 0;
    virtual bool CanGrab(XObject* item, ObjectPosition at, XObject* who, int flag) = 0;
    virtual void Grab(XObject* item, ObjectPosition at, XObject* who, int flag) = 0;
    virtual bool CanPlace(XObject* target, ObjectPosition at, XObject* who, int flag) = 0;
    virtual void Place(XObject* target, ObjectPosition at, XObject* who, int flag) = 0;
};

class HostReachOps : public IReachOps {
public:
    explicit HostReachOps(ISimulationHost& host) : host_(&host) {}
    HolderValue GrabHolder(XObject* target) override;
    float SlotPosition(XObject* holder, int slot) override;
    int SlotCount(XObject* item) override;
    bool NextAvatarEvent(XPerson* me, int& code) override;
    bool ReachAnimationDone(XPerson* me) override;
    void FinishReach(XPerson* me) override;
    bool StartReachAnimation(XPerson* me, float position) override;
    bool CanGrab(XObject* item, ObjectPosition at, XObject* who, int flag) override;
    void Grab(XObject* item, ObjectPosition at, XObject* who, int flag) override;
    bool CanPlace(XObject* target, ObjectPosition at, XObject* who, int flag) override;
    void Place(XObject* target, ObjectPosition at, XObject* who, int flag) override;

private:
    ISimulationHost* host_;
};

class ReachOps : public IReachOps {
public:
    ReachOps(SimulationWorld& world, TreeStack* stack) : world_(&world), stack_(stack) {}
    HolderValue GrabHolder(XObject* target) override;
    float SlotPosition(XObject* holder, int slot) override;
    int SlotCount(XObject* item) override;
    bool NextAvatarEvent(XPerson* me, int& code) override;
    bool ReachAnimationDone(XPerson* me) override;
    void FinishReach(XPerson* me) override;
    bool StartReachAnimation(XPerson* me, float position) override;
    static int ReachIndex(float position, bool sitting);
    bool CanGrab(XObject* item, ObjectPosition at, XObject* who, int flag) override;
    void Grab(XObject* item, ObjectPosition at, XObject* who, int flag) override;
    bool CanPlace(XObject* target, ObjectPosition at, XObject* who, int flag) override;
    void Place(XObject* target, ObjectPosition at, XObject* who, int flag) override;

private:
    static const float SlotFactor;
    SimulationWorld* world_;
    TreeStack* stack_;
};

}  // namespace SimsEngine::Simulation
