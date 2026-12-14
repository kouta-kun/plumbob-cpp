#pragma once

#include <cstdint>
#include <vector>

#include "Base/Exceptions.hpp"

namespace SimsEngine::World {

class RoofGrid {
public:
    struct Resource {
        int Id = 0;
        int QuarterTurns = 0;
        friend bool operator==(const Resource&, const Resource&) = default;
    };

    explicit RoofGrid(int size)
        : size_(size), flags(static_cast<std::size_t>(size * size)), heights(static_cast<std::size_t>(size * size)) {}

private:
    static constexpr std::uint8_t Roofed = 1, Second = 2, Grown = 4, Blocked = 8;
    static constexpr int Dx[] = {-1, 0, 1, 0, -1, 1, 1, -1};
    static constexpr int Dy[] = {0, 1, 0, -1, -1, -1, 1, 1};
    static constexpr int KindMasks[] = {0x2c, 0x46, 0x83, 0x19, 0x6e, 0xc7, 0x9b, 0x3d};
    static constexpr int ShapeDx[] = {0, 1, -1, 0, -1, 1, 1, -1};
    static constexpr int ShapeDy[] = {1, 0, 0, -1, -1, -1, 1, 1};
    static constexpr int ShapeMasks[] = {0xc, 10, 5, 3, 7, 0xb, 0xe, 0xd};

    static constexpr std::uint8_t PlainResources[] = {0, 0, 8, 2, 8, 1, 10, 1, 8, 3, 10, 2, 9, 1, 14, 2,
                                                      8, 0, 9, 0, 10, 0, 14, 1, 10, 3, 14, 3, 14, 0, 15, 0};
    static constexpr std::uint8_t SecondResources[] = {255, 255, 4, 1, 4, 2, 3, 0, 4, 0, 3, 3, 9, 1, 13, 1,
                                                       4, 3, 9, 0, 3, 1, 13, 2, 3, 2, 13, 0, 13, 3, 255, 255};

public:
    int Size() const { return size_; }

    std::uint8_t Flags(int row, int column) const { return flags[At(row * size_ + column)]; }

    int Height(int row, int column) const { return heights[At(row * size_ + column)]; }

    bool Has(int row, int column) const { return (Flags(row, column) & Roofed) != 0; }

    int Shape(int row, int column) const { return Flags(row, column) >> 4; }

    Resource MeshResource(int row, int column) const;

    bool IsSecondKind(int row, int column) const { return (Flags(row, column) & Second) != 0; }

    void Seed(int row, int column, bool roofed, bool blocked);

    void Plan(bool grow = false, const RoofGrid* upperRoof = nullptr);

    void Plan(const RoofGrid* upperRoof) { Plan(false, upperRoof); }

private:
    bool Open(int row, int column) const {
        return (flags[At(row * size_ + column)] & Roofed) == 0 || (flags[At(row * size_ + column)] & Grown) != 0;
    }

    void Grow(const RoofGrid* upperRoof = nullptr);

    void Heights();

    bool RingRoofed(int row, int column, int ring) const;

    bool Kinds();

    void Shapes();

    std::size_t At(int index) const {
        if (index < 0 || static_cast<std::size_t>(index) >= flags.size())
            throw Base::IndexOutOfRangeException("Index was outside the bounds of the array.");
        return static_cast<std::size_t>(index);
    }

    int size_;
    std::vector<std::uint8_t> flags;
    std::vector<std::uint8_t> heights;
};

}  // namespace SimsEngine::World
