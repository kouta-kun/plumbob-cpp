#pragma once

#include <deque>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "Base/Collections.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/World/LotRoofPlan.hpp"
#include "SimsEngine/World/RoofGrid.hpp"
#include "SimsEngine/World/RoofShapeMesh.hpp"

namespace SimsEngine::World {

// A diagonal wall that cuts the corner off the roof over its tile.
struct RoofDiagonal {
    int X = 0;
    int Y = 0;
    RoofCut Cut;
    bool Low = false;
    bool Left = false;
};

class LotRoofCoverage {
public:
    using Mask = std::optional<std::vector<bool>>;
    // By level, from the top story down.
    using Levels = Base::Dictionary<int, std::shared_ptr<LotRoofCoverage>>;

    std::vector<RoofCut> Cuts(const DrawnRoof& roof) const;

    bool UnderUpperFloor(int x, int y) const { return TileFlag(upperFloors_, x, y); }

    // Kept for the life of this object; the reference stays valid.
    const RoofShapeGeometry& Shape(const DrawnRoof& roof, float lotPitch, float dormerBase = 0, float trimDepth = 0);

    const std::optional<RoofGrid>& Classic() const { return classic_; }

    const std::vector<DrawnRoof>& Roofs() const { return roofs_; }

    int Size() const { return size_; }

    bool HasShaped(int row, int column) const { return Inside(row, column) && shaped_[row * size_ + column]; }

    bool Has(int row, int column) const {
        return Inside(row, column) && (shaped_[row * size_ + column] || (classic_ && classic_->Has(row, column)));
    }

    float DormerBase(const DrawnRoof& dormer, float lotPitch);

    int DormerFrontWall(const DrawnRoof& dormer, float lotPitch);

    std::optional<float> DormerRiseForWindow(const DrawnRoof& dormer, float lotPitch, int windowWidth,
                                             int windowHeight);

    std::optional<DrawnRoof> PlaceDormer(int level, int x, int y, float lotPitch);

    std::optional<float> SurfaceHeight(const DrawnRoof& roof, float x, float y, float lotPitch);

    float HostHeight(float x, float y, float lotPitch);

    static Levels Build(const Formats::IffFile& lot, int stories, const std::vector<Simulation::XObject*>& objects,
                        const Base::Dictionary<int, RoofGrid>* classicGrids = nullptr);

    static std::vector<RoofDiagonal> Diagonals(const Formats::IffFile& lot, int level);

    static Mask UpperFloors(const Formats::IffFile& lot, int level);

    static Mask IndoorRooms(const Formats::IffFile& lot, int level);

private:
    struct RawKey {
        DrawnRoof Roof;
        float LotPitch;
        bool FootprintOnly;
        bool operator==(const RawKey&) const = default;
    };
    struct ShapeKey {
        DrawnRoof Roof;
        float LotPitch;
        float DormerBase;
        float TrimDepth;
        bool operator==(const ShapeKey&) const = default;
    };
    struct Neighbouring {
        std::vector<RoofMeshVertex> Earlier;
        std::vector<RoofMeshVertex> Later;
    };

    LotRoofCoverage() = default;

    bool Inside(int row, int column) const {
        return row >= 0 && row < size_ && column >= 0 && column < size_;
    }

    bool TileFlag(const Mask& mask, int x, int y) const {
        const int tiles = size_ / 2;
        return mask && x >= 0 && x < tiles && y >= 0 && y < tiles && (*mask)[y * tiles + x];
    }

    const std::vector<RoofMeshVertex>& RawSurface(const DrawnRoof& roof, float lotPitch, bool footprintOnly);

    Neighbouring Neighbours(const DrawnRoof& roof, float lotPitch, bool footprintOnly);

    std::pair<float, float> DormerEnds(const DrawnRoof& dormer, float lotPitch);

    std::optional<RoofGrid> classic_;
    std::vector<DrawnRoof> roofs_;
    std::vector<bool> shaped_;
    int size_ = 0;
    Mask upperFloors_;
    Mask indoor_;
    Mask upperIndoor_;
    std::vector<RoofDiagonal> diagonals_;
    std::optional<DrawnRoof> ghost_;
    // Deques, so that adding to a cache does not move what was handed out.
    std::deque<std::pair<RawKey, std::vector<RoofMeshVertex>>> rawSurfaces_;
    std::deque<std::pair<ShapeKey, RoofShapeGeometry>> shapes_;
};

}  // namespace SimsEngine::World
