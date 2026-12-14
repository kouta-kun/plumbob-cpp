#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

// HOUS stores 5 historical value pairs plus 1 active current pair (12 int32s total).
class HouseLayoutHistory {
public:
    int Version() const { return version_; }
    int Score() const;

    static std::optional<HouseLayoutHistory> Read(const IffFile& lot, int fillValue);

private:
    HouseLayoutHistory(int version, const std::array<std::int32_t, 12>& values) : version_(version), values_(values) {}

    int version_;
    std::array<std::int32_t, 12> values_;
};

}  // namespace SimsEngine::Formats
