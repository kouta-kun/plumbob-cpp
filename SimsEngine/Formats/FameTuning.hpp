#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

struct FameTuning {
    std::vector<int> FameStarThresholds;
    std::vector<int> FameFriendThresholds;
    std::vector<std::vector<int>> FameSkillThresholds;

    static FameTuning Read(const std::string& path);
    static FameTuning Read(const IffFile& iff);

private:
    static std::vector<int> Integers(const IffFile& iff, std::uint16_t id);
    static std::vector<std::string> Strings(const IffFile& iff, std::uint16_t id);
    static std::vector<int> ParseSkillRow(const std::string& value, int row, const std::string& source);
};

}  // namespace SimsEngine::Formats
