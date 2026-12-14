#include "SimsEngine/World/RoofGrid.hpp"

#include <algorithm>

namespace SimsEngine::World {

RoofGrid::Resource RoofGrid::MeshResource(int row, int column) const {
    const int flagsValue = Flags(row, column);
    const int shape = flagsValue >> 4;
    const bool second = (flagsValue & Second) != 0;
    const auto* table = second ? SecondResources : PlainResources;
    const int id = table[shape * 2];
    return Resource{second ? id : 0x100 + id, table[shape * 2 + 1]};
}

void RoofGrid::Seed(int row, int column, bool roofed, bool blocked) {
    const auto index = At(row * size_ + column);
    flags[index] = static_cast<std::uint8_t>((flags[index] & ~(Roofed | Blocked)) | (roofed ? Roofed : 0) |
                                             (blocked ? Blocked : 0));
}

void RoofGrid::Plan(bool grow, const RoofGrid* upperRoof) {
    if (grow)
        for (std::size_t i = 0; i < flags.size(); i++)
            if ((flags[i] & Roofed) != 0 && (flags[i] & Grown) == 0) flags[i] &= static_cast<std::uint8_t>(~Roofed);
    if (upperRoof != nullptr)
        for (std::size_t i = 0; i < std::min(flags.size(), upperRoof->flags.size()); i++)
            if ((upperRoof->flags[i] & Roofed) != 0 && (upperRoof->flags[i] & Grown) == 0)
                flags[i] &= static_cast<std::uint8_t>(~Roofed);
    Grow(upperRoof);
    for (int round = 0; round < 9; round++) {
        Heights();
        if (!Kinds()) continue;
        Shapes();
        break;
    }
}

void RoofGrid::Grow(const RoofGrid* upperRoof) {
    for (int row = 1; row < size_ - 1; row++)
        for (int column = 1; column < size_ - 1; column++) {
            const int index = row * size_ + column;
            if ((flags[At(index)] & Roofed) != 0 || (flags[At(index)] & Blocked) != 0) continue;
            bool adjacent = false;
            for (int i = 0; i < 8 && !adjacent; i++) adjacent = !Open(row + Dy[i], column + Dx[i]);
            if (!adjacent) continue;
            if (upperRoof != nullptr && static_cast<std::size_t>(index) < upperRoof->flags.size() &&
                (upperRoof->flags[static_cast<std::size_t>(index)] & Roofed) != 0 &&
                (upperRoof->flags[static_cast<std::size_t>(index)] & Grown) == 0)
                continue;
            flags[At(index)] |= Roofed | Grown;
        }
}

void RoofGrid::Heights() {
    for (int row = 1; row < size_ - 1; row++)
        for (int column = 1; column < size_ - 1; column++) {
            if ((flags[At(row * size_ + column)] & Roofed) == 0) continue;
            for (int ring = 1;; ring++) {
                if (!RingRoofed(row, column, ring)) {
                    heights[At(row * size_ + column)] = static_cast<std::uint8_t>(ring - 1);
                    break;
                }
            }
        }
}

bool RoofGrid::RingRoofed(int row, int column, int ring) const {
    static constexpr int stepRow[] = {0, 1, 0, -1}, stepColumn[] = {1, 0, -1, 0};
    int y = row - ring, x = column - ring;
    for (int side = 0; side < 4; side++)
        for (int step = 0; step < ring * 2; step++) {
            if (y < 0 || y >= size_ || x < 0 || x >= size_ || (flags[At(y * size_ + x)] & Roofed) == 0) return false;
            y += stepRow[side];
            x += stepColumn[side];
        }
    return true;
}

bool RoofGrid::Kinds() {
    for (int row = 1; row < size_ - 1; row++)
        for (int column = 1; column < size_ - 1; column++) {
            const auto index = At(row * size_ + column);
            if ((flags[index] & Roofed) == 0) continue;
            const int height = heights[index];
            bool taller = false;
            int same = 0;
            for (int i = 0; i < 8; i++) {
                const auto neighbour = At((row + Dy[i]) * size_ + column + Dx[i]);
                if ((flags[neighbour] & Roofed) == 0) continue;
                if (heights[neighbour] == height) {
                    same |= 1 << i;
                } else if (height < heights[neighbour]) {
                    taller = true;
                    break;
                }
            }
            if (same != 0 && !taller)
                taller = std::any_of(std::begin(KindMasks), std::end(KindMasks),
                                     [same](int mask) { return (mask & same) == mask; });
            if (taller) flags[index] |= Second;
            else if ((flags[index] & Grown) != 0) flags[index] &= static_cast<std::uint8_t>(~Roofed);
            else flags[index] &= static_cast<std::uint8_t>(~Second);
            if ((flags[index] & Roofed) == 0) return false;
        }
    return true;
}

void RoofGrid::Shapes() {
    for (int row = 1; row < size_ - 1; row++)
        for (int column = 1; column < size_ - 1; column++) {
            const auto index = At(row * size_ + column);
            if ((flags[index] & Roofed) == 0) continue;
            const int height = heights[index];
            int mask;
            if ((flags[index] & Second) == 0) {
                mask = 0;
                for (int i = 0; i < 4; i++) {
                    const auto neighbour = At((row + ShapeDy[i]) * size_ + column + ShapeDx[i]);
                    if ((flags[neighbour] & Roofed) != 0 && (flags[neighbour] & Second) == 0 &&
                        heights[neighbour] == height)
                        mask |= 1 << i;
                }
            } else {
                mask = 0xf;
                for (int i = 0; i < 8; i++) {
                    const auto neighbour = At((row + ShapeDy[i]) * size_ + column + ShapeDx[i]);
                    if ((flags[neighbour] & Roofed) == 0 || heights[neighbour] < height) mask &= ShapeMasks[i];
                }
            }
            flags[index] = static_cast<std::uint8_t>((flags[index] & 0x0f) | (mask << 4));
        }
}

}  // namespace SimsEngine::World
