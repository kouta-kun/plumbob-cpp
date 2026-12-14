#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

class AvatarInventory {
public:
    struct Entry {
        int Key1 = 0;
        int Key2 = 0;
        std::int16_t Count = 0;
    };

    bool Changed = false;
    void MarkChanged() { Changed = true; }
    const std::vector<Entry>& Entries() const { return entries_; }
    bool Add(int key1, int key2, std::int16_t count);
    bool Remove(int key1, int key2, std::int16_t count);
    void RemoveAllOfType(int type);
    bool Adjust(int index, std::int16_t count);
    std::int16_t FindIndex(int key1, int key2, std::int16_t& index) const;
    std::int16_t FindNext(int key1, std::int16_t& cursor, int key2) const;
    void FilterOut(int key1);

private:
    static constexpr int Capacity = 0x7fff;
    int Find(int key1, int key2) const;

    std::vector<Entry> entries_;
};

}  // namespace SimsEngine::Simulation
