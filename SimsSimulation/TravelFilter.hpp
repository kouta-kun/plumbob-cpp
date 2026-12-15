#pragma once

#include <cstdint>
#include <string>

namespace SimsSimulation {

struct TravelFilter {
    static constexpr int Unleashed = 3;
    static int Load(const std::string& userData, int number, std::uint8_t language, int fallback = 2);
    static void Save(const std::string& userData, int number, int filter, std::uint8_t language);
};

}  // namespace SimsSimulation
