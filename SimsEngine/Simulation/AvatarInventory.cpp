#include "SimsEngine/Simulation/AvatarInventory.hpp"

namespace SimsEngine::Simulation {

bool AvatarInventory::Add(int key1, int key2, std::int16_t count) {
    if (count == 0) return true;
    const int found = Find(key1, key2);
    if (found >= 0) {
        const int sum = entries_[found].Count + count;
        entries_[found].Count = sum < Capacity ? static_cast<std::int16_t>(sum) : static_cast<std::int16_t>(Capacity);
        return true;
    }
    if (static_cast<int>(entries_.size()) >= Capacity) return false;
    entries_.push_back({key1, key2, count});
    return true;
}

bool AvatarInventory::Remove(int key1, int key2, std::int16_t count) {
    if (count == 0) return true;
    const int found = Find(key1, key2);
    if (found < 0) return false;
    if (count == -1 || entries_[found].Count <= 1)
        entries_.erase(entries_.begin() + found);
    else
        entries_[found].Count--;
    return true;
}

void AvatarInventory::RemoveAllOfType(int type) {
    std::erase_if(entries_, [type](const Entry& entry) { return entry.Key1 == type; });
}

bool AvatarInventory::Adjust(int index, std::int16_t count) {
    if (count == 0) return true;
    if (index < 0 || index >= static_cast<int>(entries_.size())) return false;
    if (count < 0) {
        entries_.erase(entries_.begin() + index);
        return true;
    }
    const int next = entries_[index].Count - count;
    if (next <= 0)
        entries_.erase(entries_.begin() + index);
    else
        entries_[index].Count = static_cast<std::int16_t>(next);
    return true;
}

std::int16_t AvatarInventory::FindIndex(int key1, int key2, std::int16_t& index) const {
    const int found = Find(key1, key2);
    index = found < 0 ? std::int16_t{-1} : static_cast<std::int16_t>(found);
    return found < 0 ? std::int16_t{0} : entries_[found].Count;
}

std::int16_t AvatarInventory::FindNext(int key1, std::int16_t& cursor, int key2) const {
    const auto start = static_cast<std::int16_t>(cursor + 1);
    for (int i = start; i >= 0 && i < static_cast<int>(entries_.size()); i++) {
        const auto& entry = entries_[i];
        if (entry.Key1 == key1 && (key2 == 0 || entry.Key2 == key2)) {
            cursor = static_cast<std::int16_t>(i);
            return entry.Count;
        }
    }
    cursor = -1;
    return 0;
}

void AvatarInventory::FilterOut(int key1) { RemoveAllOfType(key1); }

int AvatarInventory::Find(int key1, int key2) const {
    for (std::size_t i = 0; i < entries_.size(); i++)
        if (entries_[i].Key1 == key1 && entries_[i].Key2 == key2) return static_cast<int>(i);
    return -1;
}

}  // namespace SimsEngine::Simulation
