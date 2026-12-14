#include "SimsEngine/World/WallpaperTool.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "SimsEngine/Simulation/IFamilyBudget.hpp"
#include "SimsEngine/World/LotSupport.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::World {

bool WallpaperTool::CanChangeStyle(std::uint8_t style) {
    return style != 0 && style != 2 && style != 12 && style != 13 && style != 14;
}

bool WallpaperTool::Dot(int x, int y, int bit, int side, int pattern, bool erase) {
    insufficientFunds_ = false;
    error_ = 0;
    if (bit != 1 && bit != 2 && bit != 4 && bit != 8 && bit != 0x10 && bit != 0x20)
        throw Base::ArgumentException("bit must be 1, 2, 4, 8, 16 or 32");
    if (bit == 0x10)
        side = side == 0 ? 4 : side;
    else if (bit == 0x20)
        side = side == 0 ? 1 : side;
    if ((bit == 0x10 && side != 2 && side != 4) || (bit == 0x20 && side != 1 && side != 3) || (bit < 0x10 && side != 0))
        throw Base::ArgumentException("side does not belong to that edge");
    if (!erase && !catalog_->Contains(pattern))
        throw Base::ArgumentException("Wall pattern " + std::to_string(pattern) + " is not in the build catalog");
    if (x < 1 || y < 1 || x > LotWalls::Size - 2 || y > LotWalls::Size - 2) return false;
    if (tiles_ && !tiles_->InsideLot(x, y)) return false;
    const auto record = walls_->At(x, y);
    if ((record[0] & bit) != bit) return false;
    const int slot = bit == 1 ? 4 : bit == 2 ? 5 : bit == 4 ? 7 : bit == 8 ? 6 : side == 1 || side == 2 ? 6 : 7;
    const int target = erase ? 0 : pattern;
    const std::uint16_t current = walls_->GetPattern(x, y, slot);
    if (current == target) return false;
    std::uint16_t style = 0;
    switch (bit) {
        case 1: style = walls_->GetStyle(x, y, 0); break;
        case 2: style = walls_->GetStyle(x, y, 1); break;
        case 4: style = walls_->GetStyle(x + 1, y, 0); break;
        case 8: style = walls_->GetStyle(x, y + 1, 1); break;
        default: style = walls_->GetStyle(x, y, 1); break;
    }
    if (std::find(FenceStyles.begin(), FenceStyles.end(), style) != FenceStyles.end()) {
        error_ = FenceError;
        return false;
    }
    int cost = 0;
    if (erase) {
        cost = LotSupport::ToInt32(-0.5 - catalog_->Price(current) * RefundFactor);
    } else {
        cost = catalog_->Price(target);
        if (cost >= 1 && pending_ + cost > budget_->ReadFamilyBudget()) {
            insufficientFunds_ = true;
            return false;
        }
    }
    if (target < 0 || target > 0xFFFF) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    walls_->SetPattern(x, y, slot, static_cast<std::uint16_t>(target));
    pending_ += cost;
    return true;
}

int WallpaperTool::Fill(const RoomMap& rooms, int x, int y, int pattern, bool erase, int side) {
    insufficientFunds_ = false;
    error_ = 0;
    if (x < 0 || y < 0 || x >= LotWalls::Size || y >= LotWalls::Size) return 0;
    int room = rooms.RoomAt(x, y);
    if (room == RoomMap::NoRoom && x >= 1 && x <= LotWalls::Size - 2 && y >= 1 && y <= LotWalls::Size - 2) {
        const int diagonal = walls_->At(x, y)[0] & 0x30;
        if (diagonal == 0x10) {
            const auto roomSide2 = rooms.RoomAtPosition(x * 16 + 4, y * 16 + 4);
            const auto roomSide4 = rooms.RoomAtPosition(x * 16 + 12, y * 16 + 12);
            switch (side) {
                case 2:
                case 3: room = roomSide2; break;
                case 4: room = roomSide4; break;
                default:
                    room = roomSide4 != RoomMap::NoRoom && !rooms.IsOutside(roomSide4)   ? roomSide4
                           : roomSide2 != RoomMap::NoRoom && !rooms.IsOutside(roomSide2) ? roomSide2
                           : roomSide4 != RoomMap::NoRoom                                ? roomSide4
                                                                                         : roomSide2;
                    break;
            }
        } else if (diagonal == 0x20) {
            const auto roomSide1 = rooms.RoomAtPosition(x * 16 + 4, y * 16 + 12);
            const auto roomSide3 = rooms.RoomAtPosition(x * 16 + 12, y * 16 + 4);
            switch (side) {
                case 1:
                case 2: room = roomSide1; break;
                case 3: room = roomSide3; break;
                default:
                    room = roomSide1 != RoomMap::NoRoom && !rooms.IsOutside(roomSide1)   ? roomSide1
                           : roomSide3 != RoomMap::NoRoom && !rooms.IsOutside(roomSide3) ? roomSide3
                           : roomSide1 != RoomMap::NoRoom                                ? roomSide1
                                                                                         : roomSide3;
                    break;
            }
        }
    }
    if (room == RoomMap::NoRoom) return 0;

    const int initialPending = pending_;
    struct Painted {
        int X;
        int Y;
        std::uint16_t Pat4;
        std::uint16_t Pat5;
        std::uint16_t Pat6;
        std::uint16_t Pat7;
    };
    std::vector<Painted> snapshot;
    int changed = 0;
    bool sawFenceError = false;

    const auto tryPaint = [&](int tx, int ty, int bit, int edgeSide) {
        // A braced list is evaluated in order.
        const Painted before{tx,
                             ty,
                             walls_->GetPattern(tx, ty, 4),
                             walls_->GetPattern(tx, ty, 5),
                             walls_->GetPattern(tx, ty, 6),
                             walls_->GetPattern(tx, ty, 7)};
        if (Dot(tx, ty, bit, edgeSide, pattern, erase)) {
            snapshot.push_back(before);
            changed++;
            return true;
        }
        if (insufficientFunds_) {
            for (int i = static_cast<int>(snapshot.size()) - 1; i >= 0; i--) {
                const auto& item = snapshot[i];
                walls_->SetPattern(item.X, item.Y, 4, item.Pat4);
                walls_->SetPattern(item.X, item.Y, 5, item.Pat5);
                walls_->SetPattern(item.X, item.Y, 6, item.Pat6);
                walls_->SetPattern(item.X, item.Y, 7, item.Pat7);
            }
            pending_ = initialPending;
            insufficientFunds_ = true;
            error_ = 0;
            return false;
        }
        if (error_ == FenceError) {
            sawFenceError = true;
            error_ = 0;
        }
        return true;
    };

    std::vector<std::pair<int, int>> roomTiles;
    for (const auto& [tx, ty] : rooms.TilesInRoom(static_cast<std::uint16_t>(room))) roomTiles.emplace_back(tx, ty);
    for (const auto& [tx, ty] : roomTiles) {
        if (tx < 1 || ty < 1 || tx > LotWalls::Size - 2 || ty > LotWalls::Size - 2) continue;
        const int flags = walls_->At(tx, ty)[0];
        for (const int bit : {1, 2, 4, 8}) {
            if ((flags & bit) == 0) continue;
            if (!tryPaint(tx, ty, bit, 0)) return 0;
        }
        const int diag = flags & 0x30;
        if (diag == 0x10) {
            if (!tryPaint(tx, ty, 0x10, 2) || !tryPaint(tx, ty, 0x10, 4)) return 0;
        } else if (diag == 0x20) {
            if (!tryPaint(tx, ty, 0x20, 1) || !tryPaint(tx, ty, 0x20, 3)) return 0;
        }
    }

    for (int ty = 1; ty < LotWalls::Size - 1; ty++)
        for (int tx = 1; tx < LotWalls::Size - 1; tx++) {
            if (rooms.RoomAt(tx, ty) != RoomMap::NoRoom) continue;
            const int diag = walls_->At(tx, ty)[0] & 0x30;
            if (diag == 0x10) {
                if (rooms.RoomAtPosition(tx * 16 + 4, ty * 16 + 4) == room && !tryPaint(tx, ty, 0x10, 2)) return 0;
                if (rooms.RoomAtPosition(tx * 16 + 12, ty * 16 + 12) == room && !tryPaint(tx, ty, 0x10, 4)) return 0;
            } else if (diag == 0x20) {
                if (rooms.RoomAtPosition(tx * 16 + 4, ty * 16 + 12) == room && !tryPaint(tx, ty, 0x20, 1)) return 0;
                if (rooms.RoomAtPosition(tx * 16 + 12, ty * 16 + 4) == room && !tryPaint(tx, ty, 0x20, 3)) return 0;
            }
        }

    error_ = changed == 0 && sawFenceError ? FenceError : 0;
    return changed;
}

int WallpaperTool::Commit() {
    const int amount = pending_;
    if (amount != 0) budget_->AlterFamilyBudget(ExpenseCategory, amount);
    pending_ = 0;
    return amount;
}

}  // namespace SimsEngine::World
