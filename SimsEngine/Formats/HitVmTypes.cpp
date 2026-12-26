#include "SimsEngine/Formats/HitVmTypes.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <random>

#include "Base/Exceptions.hpp"

namespace SimsEngine::Formats {

Random::Random() : Random(static_cast<std::int32_t>(std::random_device{}())) {}

Random::Random(std::int32_t seed) {
    constexpr std::int32_t Max = std::numeric_limits<std::int32_t>::max();
    const std::int32_t subtraction = seed == std::numeric_limits<std::int32_t>::min() ? Max : std::abs(seed);
    std::int32_t mj = 161803398 - subtraction;
    seedArray_[55] = mj;
    std::int32_t mk = 1;
    int ii = 0;
    for (int i = 1; i < 55; i++) {
        if ((ii += 21) >= 55) ii -= 55;
        seedArray_[ii] = mk;
        mk = mj - mk;
        if (mk < 0) mk += Max;
        mj = seedArray_[ii];
    }
    for (int k = 1; k < 5; k++) {
        for (int i = 1; i < 56; i++) {
            int n = i + 30;
            if (n >= 55) n -= 55;
            seedArray_[i] -= seedArray_[1 + n];
            if (seedArray_[i] < 0) seedArray_[i] += Max;
        }
    }
}

int Random::InternalSample() {
    constexpr std::int32_t Max = std::numeric_limits<std::int32_t>::max();
    int locINext = inext_;
    if (++locINext >= 56) locINext = 1;
    int locINextp = inextp_;
    if (++locINextp >= 56) locINextp = 1;
    std::int32_t retVal = seedArray_[locINext] - seedArray_[locINextp];
    if (retVal == Max) retVal--;
    if (retVal < 0) retVal += Max;
    seedArray_[locINext] = retVal;
    inext_ = locINext;
    inextp_ = locINextp;
    return retVal;
}

int Random::Next(int maxValue) {
    if (maxValue < 0) throw Base::ArgumentOutOfRangeException("'maxValue' must be greater than zero.");
    const double sample = InternalSample() * (1.0 / std::numeric_limits<std::int32_t>::max());
    return static_cast<int>(sample * maxValue);
}

HitSmartList::HitSmartList(const std::vector<int>& items, std::optional<int> explicitCrush) {
    for (const int item : items) {
        available_.push_back(item);
    }
    if (explicitCrush.has_value()) {
        Crush = std::max(0, *explicitCrush);
        HasExplicitCrush = true;
    } else {
        Crush = TotalCount() >> 1;
    }
}

void HitSmartList::Add(int id) {
    if (std::find(available_.begin(), available_.end(), id) == available_.end() &&
        std::find(used_.begin(), used_.end(), id) == used_.end()) {
        available_.push_back(id);
    }
    if (!HasExplicitCrush) {
        Crush = TotalCount() >> 1;
    }
}

void HitSmartList::Remove(int id) {
    std::erase(available_, id);
    if (std::find(used_.begin(), used_.end(), id) != used_.end()) {
        std::vector<int> kept;
        while (!used_.empty()) {
            const int item = used_.front();
            used_.erase(used_.begin());
            if (item != id) kept.push_back(item);
        }
        while (!kept.empty()) {
            used_.push_back(kept.front());
            kept.erase(kept.begin());
        }
    }
    if (!HasExplicitCrush) {
        Crush = TotalCount() >> 1;
    }
    while (static_cast<int>(used_.size()) > Crush && !used_.empty()) {
        available_.push_back(used_.front());
        used_.erase(used_.begin());
    }
}

void HitSmartList::Clear() {
    available_.clear();
    used_.clear();
    if (!HasExplicitCrush) {
        Crush = 0;
    }
}

void HitSmartList::SetCrush(int crush) {
    Crush = std::max(0, crush);
    HasExplicitCrush = true;
    while (static_cast<int>(used_.size()) > Crush) {
        available_.push_back(used_.front());
        used_.erase(used_.begin());
    }
}

std::optional<int> HitSmartList::Choose(Random& rng) {
    if (available_.empty()) {
        if (used_.empty()) return std::nullopt;
        const int recycled = used_.front();
        used_.erase(used_.begin());
        used_.push_back(recycled);
        return recycled;
    }

    const int idx = rng.Next(static_cast<int>(available_.size()));
    const int chosen = available_[idx];
    available_.erase(available_.begin() + idx);
    used_.push_back(chosen);
    while (static_cast<int>(used_.size()) > Crush && !used_.empty()) {
        available_.push_back(used_.front());
        used_.erase(used_.begin());
    }
    return chosen;
}

}  // namespace SimsEngine::Formats
