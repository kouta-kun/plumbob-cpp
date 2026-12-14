#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/SimulationClockControl.hpp"

namespace SimsEngine::Simulation {

class SimulationClockManagerEntry {
public:
    SimulationClockManagerEntry(XObject* item, std::uint32_t flags) : Object(item), Flags(flags) {}
    XObject* Object = nullptr;
    std::uint32_t Flags = 0;
    std::int16_t WaitTicks() const { return static_cast<std::int16_t>(Flags); }
    void SetWaitTicks(std::int16_t value) {
        Flags = (Flags & 0xffff0000u) | static_cast<std::uint16_t>(value);
    }
};

enum class SimulationClockManagerResult {
    PassComplete,
    ObjectRejected,
    SpecialUpdateRequired,
};

class SimulationClockManager {
public:
    std::vector<std::shared_ptr<SimulationClockManagerEntry>> Entries;
    int ObjectCallbacksLastEvaluation = 0;
    std::optional<std::int16_t> RejectedObjectLastEvaluation;
    int Cursor() const { return cursor_; }

    std::uint32_t FlagsAt(int oneBasedIndex) const;
    XObject* ObjectAt(int oneBasedIndex) const;
    std::int16_t WaitTicksAt(int oneBasedIndex) const { return EntryAt(oneBasedIndex).WaitTicks(); }
    void SetWaitTicksAt(int oneBasedIndex, std::int16_t ticks) { EntryAt(oneBasedIndex).SetWaitTicks(ticks); }
    void SetFlag(int oneBasedIndex, int bitIndex, bool enabled);

private:
    SimulationClockManagerEntry& EntryAt(int oneBasedIndex) const;

public:
    int Register(XObject* item);
    bool Remove(XObject* item);
    void SetTickEnabled(XObject* item, bool enabled);

private:
    int FirstFreeSlot() const;

public:
    SimulationClockManagerResult Evaluate(const SimulationClockControl& control, std::int16_t clockState28,
                                          int tickCounter, const std::function<bool(XObject*, int)>& tickObject);

private:
    int cursor_ = 0;
};

}  // namespace SimsEngine::Simulation
