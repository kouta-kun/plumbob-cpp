#include "SimsEngine/Simulation/InteractionScopeTable.hpp"

#include <algorithm>
#include <limits>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/AvatarInventory.hpp"

namespace SimsEngine::Simulation {

namespace {

int WithLowWord(int value, std::uint16_t lowWord) {
    return static_cast<int>((static_cast<std::uint32_t>(value) & 0xffff0000u) | lowWord);
}

InteractionScopeEntry ScopeEntry(const AvatarInventory::Entry& item) {
    return {item.Key1, item.Key2, static_cast<std::uint16_t>(item.Count)};
}

}  // namespace

std::shared_ptr<AvatarInventory> InteractionScopeTable::Backing() const {
    if (backingResolver_)
        if (auto resolved = backingResolver_()) return resolved;
    return backing_;
}

InteractionScopeTable::InteractionScopeTable(std::vector<InteractionScopeEntry> entries)
    : entries_(std::move(entries)) {}

InteractionScopeTable::InteractionScopeTable(std::shared_ptr<AvatarInventory> backing)
    : backing_(std::move(backing)) {
    if (!backing_) throw Base::ArgumentNullException("backing");
}

InteractionScopeTable::InteractionScopeTable(Resolver backingResolver)
    : backingResolver_(std::move(backingResolver)) {
    if (!backingResolver_) throw Base::ArgumentNullException("backingResolver");
}

bool InteractionScopeTable::IsBackedBy(const AvatarInventory& backing) const { return Backing().get() == &backing; }

bool InteractionScopeTable::TryBindResolver(Resolver backingResolver) {
    if (!backingResolver) throw Base::ArgumentNullException("backingResolver");
    if (backing_ || backingResolver_) return false;
    backingResolver_ = std::move(backingResolver);
    entries_.clear();
    return true;
}

int InteractionScopeTable::Count() const {
    const auto backing = Backing();
    return static_cast<int>(backing ? backing->Entries().size() : entries_.size());
}

std::shared_ptr<InteractionScopeTable> InteractionScopeTable::Clone() const {
    std::vector<InteractionScopeEntry> entries;
    if (const auto backing = Backing()) {
        for (const auto& entry : backing->Entries()) entries.push_back(ScopeEntry(entry));
    } else {
        entries = entries_;
    }
    auto copy = std::make_shared<InteractionScopeTable>(std::move(entries));
    copy->AvatarObjects.insert(copy->AvatarObjects.end(), AvatarObjects.begin(), AvatarObjects.end());
    return copy;
}

bool InteractionScopeTable::HasVisitorInventoryEntry(int animationKey) const {
    std::int16_t cursor = -1;
    std::uint16_t count = 0;
    return TryFindNext(0, cursor, animationKey, count) && static_cast<std::int16_t>(count) > 0;
}

int InteractionScopeTable::CountValue(int value) const {
    if (const auto backing = Backing())
        return static_cast<int>(
            std::ranges::count_if(backing->Entries(), [value](const auto& e) { return e.Key1 == value; }));
    return static_cast<int>(std::ranges::count_if(entries_, [value](const auto& e) { return e.Value == value; }));
}

bool InteractionScopeTable::TryFindNext(int value, std::int16_t& cursor, int mode, std::uint16_t& result) const {
    if (const auto backing = Backing()) {
        const auto count = backing->FindNext(value, cursor, mode);
        result = cursor >= 0 ? static_cast<std::uint16_t>(count) : std::uint16_t{0};
        return cursor >= 0;
    }

    const int first = cursor + 1;
    for (int index = first; index >= 0 && index < static_cast<int>(entries_.size()); index++) {
        const auto& entry = entries_[index];
        if (entry.Value != value || (mode != 0 && entry.Mode != mode)) continue;

        cursor = static_cast<std::int16_t>(index);
        result = static_cast<std::uint16_t>(entry.Result);
        return true;
    }

    cursor = -1;
    result = 0;
    return false;
}

bool InteractionScopeTable::TryGet(std::int16_t index, InteractionScopeEntry& entry) const {
    if (const auto backing = Backing()) {
        if (index >= 0 && index < static_cast<int>(backing->Entries().size())) {
            entry = ScopeEntry(backing->Entries()[index]);
            return true;
        }
        entry = {};
        return false;
    }

    if (index >= 0 && index < static_cast<int>(entries_.size())) {
        entry = entries_[index];
        return true;
    }

    entry = {};
    return false;
}

void InteractionScopeTable::RemoveEntriesWithKey(int key) {
    if (const auto backing = Backing()) {
        backing->FilterOut(key);
        backing->MarkChanged();
        return;
    }
    std::erase_if(entries_, [key](const auto& entry) { return entry.Value == key; });
}

bool InteractionScopeTable::AddOrIncrement(int key, int mode, int delta) {
    const auto amount = static_cast<std::int16_t>(delta);
    if (amount == 0) return true;

    if (const auto backing = Backing()) {
        const bool added = backing->Add(key, mode, amount);
        if (added) backing->MarkChanged();
        return added;
    }

    const auto found = std::ranges::find_if(
        entries_, [key, mode](const auto& entry) { return entry.Value == key && entry.Mode == mode; });
    if (found != entries_.end()) {
        const int updated = static_cast<std::int16_t>(found->Result) + amount;
        const std::int16_t lowWord = updated < std::numeric_limits<std::int16_t>::max()
                                         ? static_cast<std::int16_t>(updated)
                                         : std::numeric_limits<std::int16_t>::max();
        found->Result = WithLowWord(found->Result, static_cast<std::uint16_t>(lowWord));
        return true;
    }

    if (entries_.size() > 0x7ffe) return false;
    entries_.push_back({key, mode, static_cast<std::uint16_t>(amount)});
    return true;
}

bool InteractionScopeTable::TryAdvance(std::int16_t index, std::int16_t delta) {
    if (delta == 0) return true;
    if (const auto backing = Backing()) {
        if (index < 0 || index >= static_cast<int>(backing->Entries().size())) return false;
        const bool adjusted = backing->Adjust(index, delta < 0 ? std::int16_t{-1} : delta);
        if (adjusted) backing->MarkChanged();
        return adjusted;
    }
    if (index < 0 || index >= static_cast<int>(entries_.size())) return false;

    if (delta < 0) {
        entries_.erase(entries_.begin() + index);
        return true;
    }
    auto& entry = entries_[index];
    const auto value = static_cast<std::int16_t>(entry.Result);
    const std::int16_t remaining =
        value <= delta ? std::int16_t{0} : static_cast<std::int16_t>(value - delta);
    if (remaining > 0)
        entry.Result = WithLowWord(entry.Result, static_cast<std::uint16_t>(remaining));
    else
        entries_.erase(entries_.begin() + index);
    return true;
}

}  // namespace SimsEngine::Simulation
