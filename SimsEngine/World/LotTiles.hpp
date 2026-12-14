#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/LotArray.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::World {

class LotTiles {
public:
    using Objects = std::vector<Simulation::XObject*>;

    static std::uint16_t FlagsChunkId(int level);
    static LotTiles Read(const Formats::IffFile& lot);

    bool InsideLot(int x, int y) const;
    bool Buildable(int x, int y, int level) const;
    bool HasAnyBuildableTile(int level) const;
    static bool HasBasement(const Formats::IffFile& lot);
    bool AnyDug() const;
    bool Dug(int x, int y) const;
    static int BuiltStories(const Formats::IffFile& lot, const Objects* objects = nullptr);
    static Formats::IffFile RefreshStructuralFlags(const Formats::IffFile& lot, const Objects* objects = nullptr);
    static Formats::IffFile WithDug(const Formats::IffFile& lot, const std::vector<std::pair<int, int>>& tiles, bool dug);

private:
    using Grids = std::array<std::optional<Formats::LotArray>, Simulation::LotGeometry::MaxSupportedStories>;
    static constexpr std::uint8_t DugFlag = 0x80;

    explicit LotTiles(Grids grids) : grids_(std::move(grids)) {}
    static Formats::IffFile RefreshBasementFlags(const Formats::IffFile& lot, const Formats::LotArray& templateShape,
                                                 const Objects& items);

    Grids grids_;
};

}  // namespace SimsEngine::World
