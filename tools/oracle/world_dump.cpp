// Lot architecture, roofs, catalogs, avatar maths and poses. Mirrors WorldDump.cs call for call.
// Every random draw goes into its own variable: C++ does not order argument evaluation.
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "Base/Text.hpp"
#include "SimsEngine/Character/AvatarDirection.hpp"
#include "SimsEngine/Character/Pose.hpp"
#include "SimsEngine/Content/CharacterSearchPath.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/AnimationCurves.hpp"
#include "SimsEngine/Formats/CharacterData.hpp"
#include "SimsEngine/Simulation/IFamilyBudget.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotFoundation.hpp"
#include "SimsEngine/World/LotGrass.hpp"
#include "SimsEngine/World/LotPool.hpp"
#include "SimsEngine/World/LotRoofCoverage.hpp"
#include "SimsEngine/World/LotRoadMarkings.hpp"
#include "SimsEngine/World/LotRoof.hpp"
#include "SimsEngine/World/LotRoofPlan.hpp"
#include "SimsEngine/World/LotTerrain.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/LotWater.hpp"
#include "SimsEngine/World/RoofCellMesh.hpp"
#include "SimsEngine/World/RoofFootprint.hpp"
#include "SimsEngine/World/RoofGrid.hpp"
#include "SimsEngine/World/RoofShade.hpp"
#include "SimsEngine/World/RoofShapeMesh.hpp"
#include "SimsEngine/World/RoomMap.hpp"
#include "SimsEngine/World/WallCatalog.hpp"
#include "SimsEngine/World/WallpaperCatalog.hpp"
#include "SimsEngine/World/WallpaperTool.hpp"

using namespace SimsEngine;
using namespace SimsEngine::Formats;
using namespace SimsEngine::World;
using SimsEngine::Character::AvatarDirection;
using SimsEngine::Character::Pose;
using SimsEngine::Simulation::LotGeometry;

namespace {
std::uint32_t seed = 1;
int R(int n) {
    seed = seed * 1103515245u + 12345u;
    return static_cast<int>((seed >> 8) % static_cast<std::uint32_t>(n));
}
float RF() { return (R(4001) - 2000) / 128.0f; }
std::uint64_t h;
void Out(const std::string& s) {
    std::fwrite(s.data(), 1, s.size(), stdout);
    std::fputc('\n', stdout);
}
void Init() { h = 14695981039346656037ull; }
void A(std::int64_t v) {
    for (int i = 0; i < 8; i++) h = (h ^ static_cast<std::uint8_t>(v >> (8 * i))) * 1099511628211ull;
}
void F(float f) { A(std::isnan(f) ? 0x7fc00000 : std::bit_cast<std::int32_t>(f)); }
void B(bool b) { A(b ? 1 : 0); }
void Bytes(Base::ByteSpan bytes) {
    A(static_cast<std::int64_t>(bytes.size()));
    for (const auto v : bytes) h = (h ^ v) * 1099511628211ull;
}
void Lot(const IffFile& f) { Bytes(f.Bytes().Span()); }
void Done(const std::string& name) {
    char hex[24];
    std::snprintf(hex, sizeof hex, " %016llX", static_cast<unsigned long long>(h));
    Out(name + hex);
}
void Try(const std::string& name, const std::function<void()>& action) {
    try {
        action();
    } catch (const std::exception&) {
        Out(name + " ERR");
    }
}
std::string N(long long v) { return std::to_string(v); }

template <typename List>
void V(const List& list) {
    A(static_cast<std::int64_t>(list.size()));
    for (const auto& v : list) {
        F(v.X);
        F(v.Height);
        F(v.Y);
        F(v.U);
        F(v.V);
    }
}
void Geometry(const RoofShapeGeometry& g) {
    V(g.Surface);
    A(static_cast<std::int64_t>(g.Walls.size()));
    for (const auto& w : g.Walls) {
        V(w.Vertices);
        A(w.OutwardX);
        A(w.OutwardY);
        A(w.Line);
        A(w.From);
        A(w.To);
    }
    V(g.Trim);
}
void RoofValue(const std::optional<DrawnRoof>& roof) {
    B(roof.has_value());
    if (!roof) return;
    const auto& r = *roof;
    A(r.Level);
    A(r.X);
    A(r.Y);
    A(r.Width);
    A(r.Depth);
    A(static_cast<int>(r.Shape));
    A(r.Facing);
    B(r.Pitch.has_value());
    F(r.Pitch.value_or(0));
    A(r.Window);
    B(r.Rise.has_value());
    F(r.Rise.value_or(0));
    A(r.Edge ? static_cast<int>(*r.Edge) : -1);
    B(r.Baked);
}
DrawnRoof RandomRoof(int limit) {
    DrawnRoof roof;
    roof.Level = 1 + R(3);
    roof.X = R(limit);
    roof.Y = R(limit);
    roof.Width = 1 + R(9);
    roof.Depth = 1 + R(9);
    roof.Shape = static_cast<RoofShape>(R(4));
    roof.Facing = R(4);
    if (R(3) == 0) roof.Pitch = R(100) / 50.0f;
    roof.Window = static_cast<std::uint32_t>(R(4) == 0 ? R(100000) : 0);
    if (R(3) == 0) roof.Rise = R(150) / 50.0f;
    if (R(3) == 0) roof.Edge = static_cast<RoofEdge>(R(3));
    roof.Baked = R(5) == 0;
    return roof;
}

struct Budget : Simulation::IFamilyBudget {
    int Funds = 0;
    std::int64_t Total = 0;
    int ReadFamilyBudget() override { return Funds; }
    void AlterFamilyBudget(int type, int amount) override { Total += type * 1000003LL + amount; }
    void AdvanceBudgetDay() override {}
};

void Rooms(const RoomMap& m) {
    A(m.RoomCount);
    B(m.HasAuthoritativeOutsideRooms);
    for (const auto id : m.RoomIds) {
        A(id);
        B(m.IsOutside(id));
        B(m.LightControlFlag75(id));
        for (const auto& [x, y] : m.TilesInRoom(id)) {
            A(x);
            A(y);
        }
        Try("area", [&] {
            A(m.RoomHalfArea(id, false));
            A(m.RoomHalfArea(id, true));
        });
    }
    static constexpr std::pair<int, int> Points[] = {{8, 8}, {4, 4}, {12, 12}, {12, 4}, {4, 12}};
    for (int y = -1; y <= 64; y++)
        for (int x = -1; x <= 64; x++) {
            for (const auto& [sx, sy] : Points) A(m.RoomAtPosition(x * 16 + sx, y * 16 + sy));
            A(m.RouteBlockingMaskAt(x, y));
            for (int d = 0; d < 8; d++) B(m.BlocksRouteDirectionAt(x, y, d));
            A(m.RoomKeyWallAdjacencyAt(x, y));
            A(m.RoomKeyWallAdjacencyGridByteAt(x, y));
            A(m.DiagonalKind(x, y));
            B(m.HasDiagonalWall(x, y));
            B(m.HasRoomDividingDiagonal(x, y));
            A(m.WaterGridByteAt(x, y));
            A(m.FloorGridWordOrZeroAt(x, y));
            const auto adjacent = m.AdjacentRoomsAtTile(x, y);
            A(adjacent ? adjacent->first * 65536LL + adjacent->second : -1);
            const auto wall = m.ExpandedWallAt(x, y);
            B(wall.has_value());
            if (wall) Bytes(wall->Bytes);
            if (const auto input = m.StatisticsInputAt(x, y))
                for (const bool branch : {false, true}) {
                    const auto c = RoomTileStatistics::AccumulateKnown(*input, branch);
                    A(c.Counter38);
                    A(c.Counter3C);
                    A(c.Counter54);
                    A(c.Counter60);
                    A(c.Counter64);
                }
        }
}

void House(const std::string& path, const std::string& game, const WallpaperCatalog& wallpaper) {
    Out("HOUSE " + path.substr(game.size()));
    seed = 7;
    std::optional<IffFile> opened;
    Try("open", [&] { opened.emplace(IffFile::Open(path)); });
    if (!opened) return;
    const IffFile& lot = *opened;
    for (int lv = 0; lv <= 17; lv++) {
        Try("walls" + N(lv), [&] {
            Init();
            B(LotWalls::HasStoredArray(lot, lv));
            B(LotWalls::HasNonEmptyWalls(lot, lv));
            auto w = LotWalls::Read(lot, lv);
            const auto all = [&] {
                B(w.HasAnySegment());
                for (int x = 0; x < 64; x++)
                    for (int y = 0; y < 64; y++) {
                        for (const auto v : w.At(x, y)) A(v);
                        A(w.GetStyle(x, y, 0));
                        A(w.GetStyle(x, y, 1));
                        for (int s = 4; s < 8; s++) A(w.GetPattern(x, y, s));
                    }
            };
            all();
            Lot(w.WriteTo(lot));
            for (int i = 0; i < 2000; i++) {
                const int x = R(64);
                const int y = R(64);
                const int k = R(5);
                if (k == 0) {
                    const int b = R(8);
                    const auto v = static_cast<std::uint8_t>(R(3) == 0 ? 0 : R(256));
                    w.At(x, y)[b] = v;
                } else if (k == 1) {
                    const int side = R(2);
                    const auto v = static_cast<std::uint16_t>(R(i < 1000 ? 256 : 700));
                    w.SetStyle(x, y, side, v);
                } else if (k == 2) {
                    const int slot = 4 + R(4);
                    const auto v = static_cast<std::uint16_t>(R(i < 1000 ? 256 : 700));
                    w.SetPattern(x, y, slot, v);
                } else if (k == 3) {
                    std::ranges::fill(w.At(x, y), std::uint8_t{0});
                } else {
                    const int side = R(2);
                    A(w.GetStyle(x, y, side));
                }
            }
            all();
            Lot(w.WriteTo(lot));
            Done("walls" + N(lv));
        });
        Try("floors" + N(lv), [&] {
            Init();
            B(LotFloors::HasStoredArray(lot, lv));
            B(LotFloors::HasNonEmptyFloor(lot, lv));
            auto f = LotFloors::Read(lot, lv);
            B(f.HasAnyPattern());
            std::vector<std::uint16_t> flat(4096);
            for (int x = 0; x < 64; x++)
                for (int y = 0; y < 64; y++) {
                    flat[x * 64 + y] = f.At(x, y);
                    A(f.At(x, y));
                }
            A(LotRoadMarkings::AlignWithRuns(flat, 64));
            for (const auto v : flat) A(v);
            Lot(f.WriteTo(lot));
            for (int i = 0; i < 500; i++) {
                const int x = R(64);
                const int y = R(64);
                const auto v = static_cast<std::uint16_t>(R(2) == 0 ? 10 + R(2) : R(200));
                f.Set(x, y, v);
            }
            for (int x = 0; x < 64; x++)
                for (int y = 0; y < 64; y++) flat[x * 64 + y] = f.At(x, y);
            A(LotRoadMarkings::AlignWithRuns(flat, 64));
            for (const auto v : flat) A(v);
            Lot(f.WriteTo(lot));
            f.Set(1, 1, 300);
            Lot(f.WriteTo(lot));
            Done("floors" + N(lv));
        });
    }
    Try("terrain", [&] {
        Init();
        auto t = LotTerrain::Read(lot);
        for (int x = 0; x < 64; x++)
            for (int y = 0; y < 64; y++) {
                for (const auto v : t.Corners(x, y)) A(v);
                A(t.Height(x, y));
                B(t.EditableTile(x, y));
                B(t.IsFlatAt(x, y, t.ReferenceHeight(x, y)));
            }
        const auto snap = t.Snapshot();
        for (int i = 0; i < 200; i++) {
            const int x = R(68) - 2;
            const int y = R(68) - 2;
            const auto v = static_cast<std::uint8_t>(R(256));
            t.SetHeight(x, y, v);
        }
        Lot(t.WriteTo(lot));
        t.Restore(snap);
        Lot(t.WriteTo(lot));
        Done("terrain");
    });
    Try("water", [&] {
        Init();
        auto w = LotWater::Read(lot);
        for (int x = -1; x <= 64; x++)
            for (int y = -1; y <= 64; y++) {
                A(w.At(x, y));
                B(w.IsWater(x, y));
            }
        Lot(w.WriteTo(lot));
        for (int i = 0; i < 3000; i++) {
            int x = R(20);
            x += R(2) == 0 ? -1 : 45;
            const int y = R(20) + 20;
            if (R(3) == 0)
                w.ClearWater(x, y);
            else
                w.SetWater(x, y);
        }
        for (int x = 0; x < 64; x++)
            for (int y = 0; y < 64; y++) A(w.At(x, y));
        Lot(w.WriteTo(lot));
        Done("water");
    });
    Try("grass", [&] {
        Init();
        auto g = LotGrass::Read(lot);
        for (int x = 0; x < 64; x++)
            for (int y = 0; y < 64; y++) A(g.At(x, y));
        Lot(g.WriteTo(lot));
        for (int i = 0; i < 300; i++) {
            const int x = R(64);
            const int y = R(64);
            const int v = R(400) - 70;
            g.Set(x, y, v);
            A(g.At(x, y));
        }
        Lot(g.WriteTo(lot));
        Done("grass");
    });
    Try("pool", [&] {
        Init();
        auto p = LotPool::Read(lot);
        const auto all = [&] {
            for (int x = 0; x < 64; x++)
                for (int y = 0; y < 64; y++) {
                    B(p.IsPool(x, y, 1));
                    B(p.Occupies(x, y, 1));
                    B(p.IsDeck(x, y, 1));
                }
            Lot(p.WriteTo(lot));
        };
        all();
        const auto tiles = LotTiles::Read(lot);
        const auto terrain = LotTerrain::Read(lot);
        auto walls = LotWalls::Read(lot, 1);
        p.RebuildDeck(tiles, terrain, walls);
        all();
        for (int i = 0; i < 1500; i++) {
            const int x = R(30) + 17;
            const int y = R(30) + 17;
            const int k = R(5);
            if (k < 2)
                p.AddPool(x, y);
            else if (k == 2)
                p.RemovePool(x, y);
            else if (k == 3)
                p.ClearDeck(x, y);
            else {
                const auto v = static_cast<std::uint8_t>(R(64));
                walls.At(x, y)[0] = v;
            }
        }
        all();
        p.RebuildDeck(tiles, terrain, walls);
        all();
        p.RebuildDeck(tiles, terrain, walls, [](int x, int y) { return (x + y) % 5 == 0; });
        all();
        Done("pool");
    });
    Try("tiles", [&] {
        Init();
        const auto tiles = LotTiles::Read(lot);
        for (int level = -1; level <= 18; level++) B(tiles.HasAnyBuildableTile(level));
        for (int x = 0; x < 64; x++)
            for (int y = 0; y < 64; y++) {
                B(tiles.InsideLot(x, y));
                B(tiles.Buildable(x, y, 1));
                B(tiles.Buildable(x, y, 2));
                B(tiles.Dug(x, y));
            }
        B(tiles.AnyDug());
        B(LotTiles::HasBasement(lot));
        A(LotTiles::BuiltStories(lot));
        Lot(LotTiles::RefreshStructuralFlags(lot));
        std::vector<std::pair<int, int>> dug;
        for (int i = 0; i < 40; i++) {
            const int x = R(70) - 3;
            const int y = R(70) - 3;
            dug.emplace_back(x, y);
        }
        const auto basement = LotTiles::WithDug(lot, dug, true);
        Lot(basement);
        Lot(LotTiles::RefreshStructuralFlags(basement));
        Lot(LotTiles::WithDug(basement, dug, false));
        Done("tiles");
    });
    std::optional<RoomMap> map;
    for (int lv = 1; lv <= 16; lv++) {
        if (lv > 1 && !RoomMap::HasLevel(lot, lv)) continue;
        Try("rooms" + N(lv), [&] {
            Init();
            auto m = RoomMap::Build(lot, lv, 64, 64, lv == 1 || lv % 2 == 0);
            // The C# keeps a reference, so the wall overlays below show through it.
            Rooms(m);
            for (int i = 0; i < 300; i++) {
                const int x = R(66) - 1;
                const int y = R(66) - 1;
                const auto style = static_cast<std::uint16_t>(R(20));
                const auto selected = static_cast<std::uint32_t>(R(64));
                const int fx = R(66) - 1;
                const int fy = R(66) - 1;
                const int turns = R(4);
                const auto from = m.ExpandedWallAt(fx, fy);
                if (!from) {
                    A(-1);
                    continue;
                }
                const auto wallBit = 1u << R(6);
                const auto orientation = static_cast<std::uint8_t>(R(4));
                const auto rotated = from->WithRotatedSides(turns)
                                         .WithWallStyleOverlay(style, selected)
                                         .WithWallSideOrientation(wallBit, orientation);
                Bytes(rotated.Bytes);
                B(m.ApplyWallStyleOverlay(x, y, style, selected, rotated));
            }
            A(m.WallRevision);
            Rooms(m);
            Done("rooms" + N(lv));
            if (lv == 1) map = std::move(m);
        });
    }
    Try("foundation", [&] {
        Init();
        auto f = LotFoundation::Read(lot);
        const auto all = [&](const LotFoundation& f) {
            B(f.Any());
            A(f.Revision());
            for (const auto q : f.Patterns()) A(q);
            static constexpr std::pair<int, int> Steps[] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}, {1, 1}};
            for (int x = -1; x <= 64; x++)
                for (int y = -1; y <= 64; y++) {
                    B(f.IsFoundation(x, y));
                    B(f.IsWholeFoundation(x, y));
                    A(f.RaisedHalf(x, y));
                    A(f.Units(x, y));
                    A(f.Pattern(x, y));
                    A(f.SidePattern(x, y, (x + y + 4) % 5));
                    F(f.TileHeight(x, y));
                    F(f.HalfLift(x, y, (x + 2 * y + 6) % 5));
                    B(f.IsSteps(x, y));
                    B(f.Occupies(x, y));
                    A(f.StepsDirection(x, y));
                    F(f.TileLift(x, y, ((x * 7 + y) & 15) / 8.0f - 0.5f, ((y * 5 + x) & 15) / 8.0f - 0.5f));
                    F(f.PointLift(x + 0.3f, y + 0.7f));
                    F(f.VertexLift(x, y));
                    F(f.WallObjectLift(x, y, x + y, x * y));
                    B(f.Matches(x, y, 4, 21));
                    for (const auto& [dx, dy] : Steps) {
                        F(f.EdgeLift(x, y, x + dx, y + dy));
                        B(f.EdgeBlocked(x, y, x + dx, y + dy));
                    }
                }
            Lot(f.WriteTo(lot));
        };
        all(f);
        for (int i = 0; i < 1500; i++) {
            const int x = R(24) - 2;
            const int y = R(24) + 20;
            const int k = R(5);
            if (k == 0) {
                const bool raised = R(4) != 0;
                const int u = R(8);
                const auto p = static_cast<std::uint16_t>(R(40));
                f.SetFoundation(x, y, raised, u, p);
            } else if (k == 1) {
                const int half = R(6);
                const int u = 2 + 2 * R(3);
                const auto p = static_cast<std::uint16_t>(R(40));
                f.SetHalfFoundation(x, y, half, u, p);
            } else if (k == 2) {
                const int d = R(6) - 1;
                f.SetSteps(x, y, d);
            } else if (k == 3) {
                const int side = R(6) - 1;
                const auto p = static_cast<std::uint16_t>(R(3) == 0 ? 65535 : R(30));
                B(f.SetSidePattern(x, y, side, p));
            } else {
                A(LotFoundation::DiagonalSide(R(6)));
                A(LotFoundation::StepCount(R(8)));
                const float rise = RF();
                F(LotFoundation::StepFraction(rise, R(8)));
                const int half = R(6);
                const float fx = RF();
                const float fy = RF();
                B(LotFoundation::InHalf(half, fx, fy));
                const int other = R(6);
                B(LotFoundation::HalfTouches(other, R(4)));
                B(f.RaisedAtEdge(x, y, R(4)));
                F(f.TileTopLift(x, y));
            }
        }
        const RoomMap* ground = map ? &*map : nullptr;
        all(f);
        all(f.Clone());
        all(f.WithOverhangs(nullptr));
        all(f.WithOverhangs(ground));
        all(f.WithOverhangs(ground, [](int x, int y) { return (x * 3 + y) % 4 != 0; }));
        all(LotFoundation::Read(f.WriteTo(lot)));
        Done("foundation");
    });
    Try("wallpaper", [&] {
        Init();
        auto walls = LotWalls::Read(lot, 1);
        Budget budget;
        const auto tiles = LotTiles::Read(lot);
        WallpaperTool tool(walls, wallpaper, budget, &tiles);
        const auto state = [&](bool r) {
            B(r);
            A(tool.Pending());
            B(tool.InsufficientFunds());
            A(tool.Error());
        };
        for (int i = 0; i < 6000; i++) {
            const int x = R(66) - 1;
            const int y = R(66) - 1;
            const int bit = 1 << R(6);
            int side = bit < 16 ? 0 : bit == 16 ? (R(2) == 0 ? 2 : 4) : (R(2) == 0 ? 1 : 3);
            if (R(9) == 0) side = 0;
            const int pattern = R(30);
            const bool erase = R(4) == 0;
            budget.Funds = R(10) == 0 ? R(20) : 100000;
            if (R(20) == 0) A(tool.Commit());
            try {
                state(tool.Dot(x, y, bit, side, pattern, erase));
            } catch (const Base::ArgumentException&) {
                A(-1);
            }
        }
        for (int i = 0; i < 150 && map; i++) {
            const int x = R(64);
            const int y = R(64);
            const int pattern = R(30);
            const bool erase = R(5) == 0;
            const int side = R(5);
            budget.Funds = R(5) == 0 ? R(200) : 1000000;
            try {
                A(tool.Fill(*map, x, y, pattern, erase, side));
            } catch (const Base::ArgumentException&) {
                A(-1);
            }
            A(tool.Pending());
            B(tool.InsufficientFunds());
            A(tool.Error());
        }
        A(tool.Commit());
        A(budget.Total);
        Lot(walls.WriteTo(lot));
        Done("wallpaper");
    });
    Try("roof", [&] {
        Init();
        auto roof = LotRoof::Read(lot);
        F(roof.Pitch());
        for (const char c : roof.Style()) A(static_cast<unsigned char>(c));
        B(roof.Present());
        Lot(roof.WriteTo(lot));
        B(roof.SetPitch(R(300) / 100.0f - 0.2f));
        B(roof.SetStyle("style" + N(R(5))));
        Lot(roof.WriteTo(lot));
        auto plan = LotRoofPlan::Read(lot);
        A(static_cast<int>(plan.Auto()));
        A(static_cast<int>(plan.Trim()));
        A(static_cast<int>(plan.TrimColor()));
        A(static_cast<std::int64_t>(plan.Roofs().size()));
        for (const auto& r : plan.Roofs()) RoofValue(r);
        for (int i = 0; i < 60; i++) {
            const int k = R(5);
            if (k < 3) {
                B(plan.Add(RandomRoof(50)));
            } else if (k == 3) {
                const int level = 1 + R(3);
                const int x = R(50);
                const int y = R(50);
                const int w = 1 + R(9);
                const int d = 1 + R(9);
                A(plan.Erase(level, x, y, w, d));
            } else {
                const int level = 1 + R(3);
                const int x = R(50);
                const int y = R(50);
                RoofValue(plan.DormerAt(level, x, y));
                for (const auto& r : plan.Overlapping(level, x, y, 5, 5)) RoofValue(r);
            }
        }
        for (const auto& r : plan.Roofs()) RoofValue(r);
        const auto written = plan.WriteTo(lot);
        Lot(written);
        auto again = LotRoofPlan::Read(written);
        for (const auto& r : again.Roofs()) RoofValue(r);
        if (!again.Roofs().empty()) {
            const auto first = again.Roofs()[0];
            const auto selected = LotRoofPlan::WithSelection(written, first);
            Lot(selected);
            RoofValue(LotRoofPlan::Selection(selected));
            const auto ghost = LotRoofPlan::WithGhost(written, first);
            Lot(ghost);
            RoofValue(LotRoofPlan::Ghost(ghost));
            const auto erasing = LotRoofPlan::WithErasing(written, {first});
            Lot(erasing);
            for (const auto& r : LotRoofPlan::Erasing(erasing)) RoofValue(r);
            const auto extra = RandomRoof(50);
            A(again.Bake({extra, first}));
        }
        Done("roof");
    });
}

void Catalogs(const std::string& game) {
    Out("CATALOGS");
    for (int lang = 0; lang <= 21; lang++) {
        const auto l = static_cast<std::uint8_t>(lang);
        Try("cat" + N(lang), [&] {
            Init();
            const auto f = FloorCatalog::Open(game, l);
            A(f.TerrainPrice());
            A(f.WaterPrice());
            for (const auto p : f.Patterns()) {
                A(p);
                A(f.Price(p));
            }
            const auto wp = WallpaperCatalog::Open(game, l);
            for (int p = 0; p < 1200; p++) {
                B(wp.Contains(p));
                A(wp.Price(p));
            }
            const auto w = WallCatalog::Open(game, l);
            for (const auto p : w.Styles()) {
                A(p);
                A(w.Price(p));
            }
            Done("cat" + N(lang));
        });
    }
    for (const bool floor : {true, false}) {
        const auto& list = floor ? FloorCatalog::DynamicEntries(game) : WallpaperCatalog::DynamicEntries(game);
        for (const auto& e : list) {
            Init();
            Try("entry", [&] { Bytes(e.Open()->Bytes().Span()); });
            std::string upper = Base::ToUpperInvariant(e.FileName);
            std::shared_ptr<const IffFile> iff;
            const bool found = floor ? FloorCatalog::TryOpenFloorIffByName(game, upper, iff)
                                     : WallpaperCatalog::TryOpenWallpaperIffByName(game, upper, iff);
            B(found);
            if (found) Bytes(iff->Bytes().Span());
            Done(std::string(floor ? "floor " : "wall ") + N(e.PatternId) + " " + e.FileName);
        }
    }
    const auto gameData = *Content::ObjectRegistry::Resolve(game, "GameData");
    for (const auto& [p, f] : FloorCatalog::DynamicFiles(gameData)) Out("ff " + N(p) + " " + f);
    for (const auto& [p, f] : WallpaperCatalog::DynamicFiles(gameData)) Out("wf " + N(p) + " " + f);
    for (const std::string name : {"Build.iff", "BUILD.IFF", "walls.iff", "floors.iff", "Sprites.iff", "nothing.iff"}) {
        Init();
        const auto core = FloorCatalog::TryOpenCoreIff(gameData, name);
        B(core != nullptr);
        if (core) Bytes(core->Bytes().Span());
        Done("core " + name);
    }
}

void Roofs() {
    Out("ROOFS");
    seed = 11;
    for (int n = 0; n < 1500; n++) {
        Try("shape" + N(n), [&] {
            Init();
            const auto roof = RandomRoof(20);
            const float pitch = R(200) / 100.0f;
            const float dormerBase = R(100) / 40.0f;
            const float depth = R(3) * 0.1f;
            std::vector<RoofCut> cuts;
            for (int i = R(4) - 1; i > 0; i--) {
                const int a = R(3) - 1;
                const int b = R(3) - 1;
                const int c = R(30) - 10;
                cuts.push_back({static_cast<float>(a), static_cast<float>(b), static_cast<float>(c)});
            }
            const RoofShapeMesh::PointHidden hiddenPoint = [](float x, float, float y) {
                return (static_cast<int>(x) + static_cast<int>(y)) % 4 == 0;
            };
            const bool noPoint = R(2) == 0;
            const auto g = RoofShapeMesh::Build(roof, pitch, dormerBase, depth,
                                                noPoint ? RoofShapeMesh::PointHidden{} : hiddenPoint, cuts);
            Geometry(g);
            F(RoofShapeMesh::DormerRidge(roof, pitch, dormerBase));
            const int ww = R(400);
            const int wh = R(400);
            F(RoofShapeMesh::DormerRiseForWindow(ww, wh, pitch).value_or(-1));
            const int mod = 2 + R(5);
            const RoofShapeMesh::TileHidden hidden = [mod](int x, int y) { return (x * 3 + y) % mod == 0; };
            const RoofShapeMesh::TileHidden solid = [mod](int x, int y) { return (x + y * 5) % mod == 1; };
            Geometry(RoofShapeMesh::Without(g, hidden));
            Geometry(RoofShapeMesh::Without(g, hidden, solid, [](const RoofWallFace& face, int x, int y) {
                return (face.Line + x + y) % 3 == 0;
            }));
            V(RoofShapeMesh::ExposedCutTrim(g.Surface, hidden, solid, 0.15f));
            V(RoofShapeMesh::CutCaps(g.Surface, hidden));
            V(RoofShapeMesh::Clip(g.Surface, hidden));
            V(RoofShapeMesh::EaveTrim(g.Surface, 0.08f));
            const auto otherRoof = RandomRoof(20);
            const auto other = RoofShapeMesh::Build(otherRoof, R(150) / 100.0f);
            const bool clip = R(2) == 0;
            V(RoofShapeMesh::Above(g.Surface, other.Surface, clip));
            for (int i = 0; i < 30; i++) {
                const float x = R(2000) / 64.0f;
                const float y = R(2000) / 64.0f;
                F(RoofShapeMesh::HeightAt(g.Surface, x, y).value_or(-99));
            }
            RoofShade shade(32);
            shade.AddSurface(other.Surface);
            const int bx = R(32);
            const int by = R(32);
            shade.AddBlock(bx, by, R(50) / 10.0f);
            if (n % 10 == 0) V(shade.Film(g.Surface));
            Done("shape" + N(n));
        });
    }
    for (int n = 0; n < 400; n++) {
        Try("grid" + N(n), [&] {
            Init();
            const int size = 8 + R(20);
            const int density = 1 + R(9);
            RoofGrid upper(size);
            RoofGrid grid(size);
            for (auto* target : {&upper, &grid})
                for (int row = 0; row < size; row++)
                    for (int column = 0; column < size; column++) {
                        const bool roofed = R(10) < density;
                        const bool blocked = R(10) == 0;
                        target->Seed(row, column, roofed, blocked);
                    }
            upper.Plan();
            const bool grow = R(2) == 0;
            const bool useUpper = R(2) == 0;
            grid.Plan(grow, useUpper ? &upper : nullptr);
            for (int row = 0; row < size; row++)
                for (int column = 0; column < size; column++) {
                    A(grid.Flags(row, column));
                    A(grid.Height(row, column));
                    if (!grid.Has(row, column)) continue;
                    Try("cell", [&] {
                        const auto resource = grid.MeshResource(row, column);
                        A(resource.Id);
                        A(resource.QuarterTurns);
                        V(RoofCellMesh::Build(grid, row, column, 0.5f));
                    });
                }
            Done("grid" + N(n));
        });
    }
    for (int resource = -1; resource <= 17; resource++)
        Try("resource" + N(resource), [&] {
            Init();
            V(RoofCellMesh::Build(resource, 0.75f));
            Done("resource" + N(resource));
        });
}

void Maths() {
    Out("MATH");
    seed = 99;
    Init();
    for (int i = 0; i < 100000; i++) {
        const float a = RF();
        const float b = RF();
        const float c = R(400) / 128.0f;
        const auto direction = static_cast<std::int16_t>(R(20000));
        F(AvatarDirection::Angle(direction));
        F(AvatarDirection::Angle(a));
        F(AvatarDirection::LotFacingAngle(a));
        bool clamped = false;
        F(AvatarDirection::Approach(a, b, c, clamped));
        B(clamped);
        F(AvatarDirection::Toward(a, b));
        A(AvatarDirection::ToObjectDirection(a * 3.7f));
        std::optional<float> animator;
        if (R(3) != 0) animator = a;
        const auto od = static_cast<std::int16_t>(R(8));
        std::optional<float> inherited;
        if (R(3) == 0) inherited = c;
        F(AvatarDirection::ShortestDelta(a, b));
        F(AvatarDirection::RootDirection(animator, od, b, inherited));
        const int px = R(1000);
        const int py = R(1000);
        const auto sd = static_cast<std::int16_t>(R(32) - 8);
        const auto p = LotGeometry::SlotPosition({px, py, 1}, sd, a, b);
        A(p.X);
        A(p.Y);
        bool limited = false;
        const bool seeking = R(4) != 0;
        F(Pose::AdvanceHeadAdjustment(a / 8, b, c, seeking, limited));
        B(limited);
        const float ty = RF();
        F(Pose::HeadDirection({a, b}, {c, ty}, 1.5f));
        const auto fade = Pose::LocomotionFade(c, a, c / 4, 0.6f, 0.2f, b * 100, c);
        B(fade.has_value());
        if (fade) {
            F(fade->TargetWeight);
            A(fade->DurationMilliseconds);
        }
    }
    Done("math");
    Init();
    for (int level = -3; level < 20; level++) {
        A(LotGeometry::Elevation(level));
        A(LotGeometry::LevelAtElevation(level));
        for (int o = -18; o < 19; o++) {
            A(LotGeometry::OffsetLevel(level, o));
            A(LotGeometry::ElevationDelta(level, o));
        }
    }
    Done("levels");
}

void P(const Character::PoseList& pose) {
    for (const auto& b : *pose) {
        B(b.Animated);
        for (const auto& v : {b.LocalTranslation, b.WorldTranslation}) {
            F(v.X);
            F(v.Y);
            F(v.Z);
        }
        for (const auto& r : {b.LocalRotation, b.WorldRotation}) {
            F(r.X);
            F(r.Y);
            F(r.Z);
            F(r.W);
        }
    }
}

void Poses(const std::string& game) {
    Out("POSES");
    const auto anim = Content::CharacterSearchPath::Animation(game);
    std::vector<const Content::CharacterFile*> files;
    for (const auto& file : anim->Files()) files.push_back(&file);
    std::stable_sort(files.begin(), files.end(),
                     [](const auto* a, const auto* b) { return Base::CompareOrdinalIgnoreCase(a->Name(), b->Name()) < 0; });
    std::vector<Skeleton> skeletons;
    std::vector<std::pair<Animation, std::string>> animations;
    for (const auto* file : files) {
        const auto extension = file->Extension();
        const bool text = Base::EqualsOrdinalIgnoreCase(extension, ".cmx");
        if (!text && !Base::EqualsOrdinalIgnoreCase(extension, ".bcf")) continue;
        try {
            const auto data = text ? CharacterData::ReadText(file->Read(), file->Name())
                                   : CharacterData::ReadBinary(file->Read(), file->Name());
            skeletons.insert(skeletons.end(), data.Skeletons.begin(), data.Skeletons.end());
            for (const auto& a : data.Animations) animations.emplace_back(a, file->Name());
        } catch (const std::exception&) {
            Out(file->Name() + " ERR");
        }
    }
    Out("skeletons " + N(static_cast<long long>(skeletons.size())) + " animations " +
        N(static_cast<long long>(animations.size())));
    std::vector<const Skeleton*> unique;
    std::set<std::string> names;
    for (const auto& s : skeletons)
        if (names.insert(s.Name).second) unique.push_back(&s);
    for (const auto* s : unique)
        Try("bind " + s->Name, [&] {
            Init();
            P(Pose::BindPose(*s));
            const auto bind = Pose::BindPose(*s);
            for (const auto& b : *bind) {
                const auto v = Pose::RegistrationTranslation(b, "HeadFake");
                F(v.X);
                F(v.Y);
                F(v.Z);
            }
            Done("bind " + s->Name);
        });
    seed = 5;
    std::size_t n = 0;
    Character::PoseList previous;
    const Skeleton* previousSkeleton = nullptr;
    for (const auto& [a, source] : animations) {
        const auto* curveFile = anim->Find(a.CurveName + ".cfp");
        if (!curveFile) continue;
        try {
            const auto curves =
                AnimationCurveFile::Read(curveFile->Read(), curveFile->Name(), a.TranslationCount, a.RotationCount);
            const std::string want = a.Name.starts_with("a2") ? "adult" : a.Name.starts_with("c2") ? "child" : "";
            const Skeleton* s = nullptr;
            for (const auto* k : unique)
                if (!want.empty() && k->Name == want) {
                    s = k;
                    break;
                }
            if (!s) s = unique.at(n % unique.size());
            n++;
            Init();
            const int length = a.PlaybackFrameCount();
            for (int i = 0; i < 6; i++) {
                const double frame = i == 0 ? 0 : i == 1 ? length - 0.5 : R(length * 100 + 200) / 100.0 - 1;
                const float weight = R(3) == 0 ? R(100) / 100.0f : 1.0f;
                const bool loop = R(2) == 0;
                const bool interpolate = R(5) != 0;
                const bool unblended = R(4) != 0;
                Character::PoseList basis;
                if (previousSkeleton == s && R(2) == 0) basis = previous;
                const auto pose = Pose::Sample(*s, a, curves, frame, basis, weight, loop, interpolate, unblended);
                P(pose);
                P(Pose::ApplyHeadAdjustment(*s, pose, (R(600) - 300) / 100.0f));
                previous = pose;
                previousSkeleton = s;
            }
            const auto has = [&](const char* bone) {
                return std::ranges::any_of(s->Bones, [&](const auto& b) { return b.Name == bone; });
            };
            if (has("ROOT") && has("PELVIS")) {
                const auto st = Pose::LocomotionStrides(*s, a, curves, 0, "ROOT", length / 2.0f, "PELVIS");
                F(st.MarkerOneStride);
                F(st.MarkerTwoStride);
            }
            Done("anim " + source + " " + a.Name + " " + s->Name);
        } catch (const std::exception&) {
            Out("anim " + source + " " + a.Name + " ERR");
        }
    }
}
void Covered(const IffFile& lot, const std::string& name) {
    const auto levels =
        LotRoofCoverage::Build(lot, std::max(2, LotTiles::BuiltStories(lot)), std::vector<Simulation::XObject*>{});
    for (const auto& [level, coverage] : levels) {
        Init();
        B(coverage->Classic().has_value());
        A(coverage->Size());
        for (int row = 0; row < coverage->Size(); row++)
            for (int column = 0; column < coverage->Size(); column++) {
                B(coverage->Has(row, column));
                B(coverage->HasShaped(row, column));
            }
        for (int x = 0; x < 64; x++)
            for (int y = 0; y < 64; y++) B(coverage->UnderUpperFloor(x, y));
        A(static_cast<std::int64_t>(coverage->Roofs().size()));
        for (std::size_t i = 0; i < coverage->Roofs().size() && i < 40; i++) {
            const auto roof = coverage->Roofs()[i];
            RoofValue(roof);
            for (const auto& cut : coverage->Cuts(roof)) {
                F(cut.A);
                F(cut.B);
                F(cut.C);
            }
            const float dormerBase = roof.Shape == RoofShape::Dormer ? coverage->DormerBase(roof, 0.5f) : 0;
            F(dormerBase);
            Geometry(coverage->Shape(roof, 0.5f, dormerBase, 0.15f));
            if (roof.Shape == RoofShape::Dormer) {
                A(coverage->DormerFrontWall(roof, 0.5f));
                F(coverage->DormerRiseForWindow(roof, 0.5f, 64, 90).value_or(-1));
            }
            F(coverage->SurfaceHeight(roof, roof.X + roof.Width / 2.0f, roof.Y + roof.Depth / 2.0f, 0.5f)
                  .value_or(-99));
        }
        for (int i = 0; i < 60; i++) {
            const int x = 2 + R(58);
            const int y = 2 + R(58);
            F(coverage->HostHeight(x + 0.5f, y + 0.25f, 0.5f));
            RoofValue(coverage->PlaceDormer(level, x, y, 0.5f));
        }
        Done(name + N(level));
    }
}

std::vector<std::string> Houses(const std::string& game) {
    std::vector<std::string> houses;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(game)) {
        const auto name = entry.path().filename().string();
        if (entry.is_regular_file() && name.size() >= 9 && Base::EqualsOrdinalIgnoreCase(name.substr(0, 5), "House") &&
            Base::EqualsOrdinalIgnoreCase(name.substr(name.size() - 4), ".iff"))
            houses.push_back(entry.path().string());
    }
    std::ranges::sort(houses);
    return houses;
}
}  // namespace

void DumpCoverage(const std::string& game) {
    seed = 21;
    for (int n = 0; n < 600; n++) {
        Init();
        const int size = 6 + R(20);
        const int density = 1 + R(9);
        std::vector<bool> mask(size * size);
        std::vector<bool> blocked(size * size);
        for (std::size_t i = 0; i < mask.size(); i++) {
            mask[i] = R(10) < density;
            blocked[i] = R(12) == 0;
        }
        for (const auto& r : RoofFootprint::Cover(mask, size,
                                                  n % 2 == 0 ? std::nullopt : std::optional(blocked))) {
            A(r.X);
            A(r.Y);
            A(r.Width);
            A(r.Depth);
            A(r.Facing);
        }
        Done("cover" + N(n));
    }
    for (const auto& path : Houses(game)) {
        Out("HOUSE " + path.substr(game.size()));
        seed = 31;
        std::optional<IffFile> opened;
        Try("open", [&] { opened.emplace(IffFile::Open(path)); });
        if (!opened) continue;
        const IffFile& lot = *opened;
        Try("plain", [&] { Covered(lot, "plain"); });
        Try("gable", [&] {
            auto plan = LotRoofPlan::Read(lot);
            plan.SetAuto(AutoRoofStyle::Gable);
            for (int i = 0; i < 6; i++) plan.Add(RandomRoof(50));
            Covered(plan.WriteTo(lot), "gable");
        });
    }
}

void DumpWorld(const std::string& game) {
    const auto wallpaper = WallpaperCatalog::Open(game);
    for (const auto& path : Houses(game)) House(path, game, wallpaper);
    Catalogs(game);
    Roofs();
    Maths();
    Poses(game);
}
