#pragma once

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

class InteractionMenuContext {
public:
    explicit InteractionMenuContext(SimulationWorld& world) : world_(&world) {}
    std::shared_ptr<ActionQueueSlot> Current;
    std::vector<std::shared_ptr<ActionQueueSlot>> Choices;
    void AddBase(std::shared_ptr<ActionQueueSlot> action);
    void Add(const std::string& text, std::int16_t stackObject, StackFrame& frame);
    std::string Expand(const std::string& text, XObject* actor, StackFrame& frame);

private:
    std::string SubstituteMenuText(const std::string& text, XObject* actor, XObject* owner, StackFrame& frame, int depth,
                                   bool strict = true);
    XObject* ResolveReferencedObject(XObject* actor, std::int16_t refId);
    static std::int16_t ReadAttributeValue(XObject* stackObject, XObject* owner, int index, const std::string& token);

    // Thrown and caught inside this class.
    class UnresolvedMenuToken : public Base::NotSupportedException {
    public:
        using Base::NotSupportedException::NotSupportedException;
    };

    std::string Grade(const std::vector<std::int16_t>& locals, int index);
    std::optional<std::string> FameTitle(int level);
    std::optional<std::string> FamilyOfNeighbor(std::int16_t oneBasedNeighborId);
    static int FamilyNumberOfLocal(std::int16_t value) { return value; }

public:
    std::int16_t FamilyOutput = 0;
    std::int16_t NeighborOutput = 0;

private:
    std::optional<std::string> NeighborLocal(int index, bool& aborted);
    std::string TokenNameLocal(XPerson* person, int index);
    struct Job {
        std::int16_t Career = 0;
        int Level = 0;
    };
    static Job JobArguments(XPerson* person, const std::vector<std::int16_t>& locals, int careerIndex, int levelIndex,
                            const std::string& token);
    std::string JobOffer(XPerson* person, const std::vector<std::int16_t>& locals, int careerIndex, int levelIndex);
    std::string JobString(XPerson* person, const std::vector<std::int16_t>& locals, int careerIndex, int levelIndex,
                          bool description);
    static bool IsFemale(XPerson* person);
    std::string NeighborName(std::int16_t oneBasedNeighborId);
    static bool IsInternalUserLabel(const std::optional<std::string>& value);
    std::optional<std::string> NeighborDisplayName(const NeighborState& neighbor);
    std::optional<std::string> ObjectName(XObject* item);
    static std::int16_t Read(const std::vector<std::int16_t>* values, int index, const std::string& token);
    static std::string FormatTime(const std::vector<std::int16_t>& values, int hourIndex, int minuteIndex);

    SimulationWorld* world_;
};

class InteractionMenus {
public:
    static XObject* Target(SimulationWorld& world, XObject* clicked);
    static std::vector<std::shared_ptr<ActionQueueSlot>> Read(SimulationWorld& world, XPerson* person,
                                                              XObject* clicked);

private:
    static void AppendForTarget(SimulationWorld& world, XPerson* person, XObject* target,
                                InteractionMenuContext& context);

public:
    static std::optional<std::string> String(StackFrame& frame, std::int16_t table, int index, std::uint8_t language);
    static std::optional<std::string> String(const Formats::IffFile& file, std::uint16_t table, std::uint16_t index,
                                             std::uint8_t language);
};

}  // namespace SimsEngine::Simulation
