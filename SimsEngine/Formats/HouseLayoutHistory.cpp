#include "SimsEngine/Formats/HouseLayoutHistory.hpp"

#include <algorithm>
#include <cmath>

#include "SimsEngine/Formats/PersistStream.hpp"

namespace SimsEngine::Formats {

int HouseLayoutHistory::Score() const {
    std::int32_t firstSum = 0;
    std::int32_t secondSum = 0;
    for (int index = 0; index < 6; index++) {
        firstSum = firstSum + values_[index * 2];
        secondSum = secondSum + values_[index * 2 + 1];
    }

    const auto denominator = std::max(firstSum, 1);
    const std::int32_t numerator = denominator - 2 * secondSum;
    const float ratio = std::clamp(numerator / static_cast<float>(denominator), 0.0f, 1.0f);
    // Math.Round, to even: the default rounding mode.
    return static_cast<int>(std::nearbyint(static_cast<double>(ratio * 100.0f)));
}

std::optional<HouseLayoutHistory> HouseLayoutHistory::Read(const IffFile& lot, int fillValue) {
    const auto* chunk = lot.Find(ResourceType::Parse("HOUS"), 1);
    if (!chunk) return std::nullopt;

    PersistReader reader(lot, *chunk);
    if (reader.Version() > 0x12) reader.String();

    std::array<std::int32_t, 12> values{};
    if (reader.Version() >= 0x26) {
        for (auto& value : values) value = reader.Int32();
        if (reader.Remaining() != 0)
            throw reader.Error(std::to_string(reader.Remaining()) + " trailing bytes after layout history");
    } else {
        for (int index = 0; index < 10; index++) values[index] = fillValue;
    }

    return HouseLayoutHistory(reader.Version(), values);
}

}  // namespace SimsEngine::Formats
