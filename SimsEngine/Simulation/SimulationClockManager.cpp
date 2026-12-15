#include "SimsEngine/Simulation/SimulationClockManager.hpp"

#include <limits>
#include <string>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/SimulationClockControl.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

std::uint32_t SimulationClockManager::FlagsAt(int oneBasedIndex) const {
    return oneBasedIndex > 0 && oneBasedIndex <= static_cast<int>(Entries.size()) ? Entries[oneBasedIndex - 1]->Flags
                                                                                  : 0;
}

XObject* SimulationClockManager::ObjectAt(int oneBasedIndex) const {
    return oneBasedIndex > 0 && oneBasedIndex <= static_cast<int>(Entries.size()) ? Entries[oneBasedIndex - 1]->Object
                                                                                  : nullptr;
}

void SimulationClockManager::SetFlag(int oneBasedIndex, int bitIndex, bool enabled) {
    auto& entry = EntryAt(oneBasedIndex);
    if (bitIndex < 0 || bitIndex > 15) throw Base::ArgumentOutOfRangeException("bitIndex");
    const std::uint32_t mask = 1u << (bitIndex + 16);
    entry.Flags = enabled ? entry.Flags | mask : entry.Flags & ~mask;
}

SimulationClockManagerEntry& SimulationClockManager::EntryAt(int oneBasedIndex) const {
    if (oneBasedIndex <= 0 || oneBasedIndex > static_cast<int>(Entries.size()))
        throw Base::ArgumentOutOfRangeException("oneBasedIndex");
    return *Entries[oneBasedIndex - 1];
}

int SimulationClockManager::Register(XObject* item) {
    if (!item) throw Base::ArgumentNullException("item");
    const int slot = item->Id > 0 ? item->Id : FirstFreeSlot();
    if (slot > std::numeric_limits<std::int16_t>::max())
        throw Base::InvalidOperationException("The Sims.exe object-manager slot exceeds its signed-short range.");
    while (static_cast<int>(Entries.size()) < slot)
        Entries.push_back(std::make_shared<SimulationClockManagerEntry>(nullptr, 0x0000ffff));

    const auto& entry = Entries[slot - 1];
    if (entry->Object && entry->Object != item)
        throw Base::InvalidOperationException("Clock-manager slot " + std::to_string(slot) +
                                              " is already occupied by object " +
                                              std::to_string(entry->Object->Id) + ".");
    Entries[slot - 1] = std::make_shared<SimulationClockManagerEntry>(item, 0x0000ffff);
    item->ClockManagerIndex = static_cast<std::int16_t>(slot);
    return slot;
}

bool SimulationClockManager::Remove(XObject* item) {
    if (!item) throw Base::ArgumentNullException("item");
    const int slot = item->ClockManagerIndex;
    if (slot < 1 || slot > static_cast<int>(Entries.size()) || Entries[slot - 1]->Object != item) return false;
    Entries[slot - 1] = std::make_shared<SimulationClockManagerEntry>(nullptr, Entries[slot - 1]->Flags);
    item->ClockManagerIndex = 0;
    return true;
}

void SimulationClockManager::SetTickEnabled(XObject* item, bool enabled) {
    if (!item) throw Base::ArgumentNullException("item");
    const int slot = item->ClockManagerIndex;
    if (slot < 1 || slot > static_cast<int>(Entries.size()) || Entries[slot - 1]->Object != item)
        throw Base::InvalidOperationException("Object " + std::to_string(item->Id) +
                                              " is not registered with the clock manager.");

    SetFlag(slot, 0, enabled);
}

int SimulationClockManager::FirstFreeSlot() const {
    for (std::size_t index = 0; index < Entries.size(); index++)
        if (!Entries[index]->Object) return static_cast<int>(index) + 1;
    return static_cast<int>(Entries.size()) + 1;
}

SimulationClockManagerResult SimulationClockManager::Evaluate(
    const SimulationClockControl& control, std::int16_t clockState28, int tickCounter,
    const std::function<bool(XObject*, int)>& tickObject) {
    if (!tickObject) throw Base::ArgumentNullException("tickObject");
    ObjectCallbacksLastEvaluation = 0;
    RejectedObjectLastEvaluation.reset();
    while (cursor_ < static_cast<int>(Entries.size())) {
        // A callback can replace the slot; the C# loop keeps using the entry it read.
        const auto entry = Entries[cursor_];
        if (!entry->Object) {
            cursor_++;
            continue;
        }

        if ((entry->Flags & 0x00040000u) != 0) {
            if (clockState28 != 0) {
                entry->Object->PrepareClockSpecialUpdate();
                return SimulationClockManagerResult::SpecialUpdateRequired;
            }
            entry->Flags &= ~0x00040000u;
        }

        if ((entry->Flags & 0x00010000u) != 0 && (!control.GlobalTimeHold() || (entry->Flags & 0x00020000u) != 0)) {
            if (entry->WaitTicks() < 1) {
                ObjectCallbacksLastEvaluation++;
                if (!tickObject(entry->Object, tickCounter)) {
                    RejectedObjectLastEvaluation = entry->Object->Id;
                    return SimulationClockManagerResult::ObjectRejected;
                }
                if (clockState28 != 0) {
                    entry->Object->PrepareClockSpecialUpdate();
                    return SimulationClockManagerResult::SpecialUpdateRequired;
                }
            } else {
                entry->SetWaitTicks(static_cast<std::int16_t>(entry->WaitTicks() - 1));
            }
        }

        cursor_++;
    }

    cursor_ = 0;
    return SimulationClockManagerResult::PassComplete;
}

}  // namespace SimsEngine::Simulation
