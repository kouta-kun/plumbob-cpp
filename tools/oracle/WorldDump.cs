// Lot architecture, roofs, catalogs, avatar maths and poses. Mirrors world_dump.cpp call for call.
using System.Numerics;
using SimsEngine.Character;
using SimsEngine.Content;
using SimsEngine.Formats;
using SimsEngine.Simulation;
using SimsEngine.World;

internal static class WorldDump
{
    private static uint seed = 1;
    private static int R(int n) { seed = unchecked(seed * 1103515245u + 12345u); return (int)((seed >> 8) % (uint)n); }
    private static float RF() => (R(4001) - 2000) / 128f;
    private static ulong h;
    private static StreamWriter O = null!;
    private static void Init() => h = 14695981039346656037;
    private static void A(long v) { for (var i = 0; i < 8; i++) h = unchecked((h ^ (byte)(v >> (8 * i))) * 1099511628211); }
    private static void F(float f) => A(float.IsNaN(f) ? 0x7fc00000 : BitConverter.SingleToInt32Bits(f));
    private static void B(bool b) => A(b ? 1 : 0);
    private static void Bytes(ReadOnlySpan<byte> b) { A(b.Length); foreach (var v in b) h = unchecked((h ^ v) * 1099511628211); }
    private static void Lot(IffFile f) => Bytes(f.Bytes.Span);
    private static void Done(string name) => O.WriteLine($"{name} {h:X16}");
    private static void Try(string name, Action a) { try { a(); } catch (Exception) { O.WriteLine($"{name} ERR"); } }

    private static void V(IReadOnlyList<RoofMeshVertex> list)
    {
        A(list.Count);
        foreach (var v in list) { F(v.X); F(v.Height); F(v.Y); F(v.U); F(v.V); }
    }

    private static void Geometry(RoofShapeGeometry g)
    {
        V(g.Surface); A(g.Walls.Length);
        foreach (var w in g.Walls) { V(w.Vertices); A(w.OutwardX); A(w.OutwardY); A(w.Line); A(w.From); A(w.To); }
        V(g.Trim);
    }

    private static void RoofValue(DrawnRoof? roof)
    {
        B(roof is not null);
        if (roof is not { } r) return;
        A(r.Level); A(r.X); A(r.Y); A(r.Width); A(r.Depth); A((int)r.Shape); A(r.Facing);
        B(r.Pitch is not null); F(r.Pitch ?? 0); A(r.Window); B(r.Rise is not null); F(r.Rise ?? 0);
        A(r.Edge is { } e ? (int)e : -1); B(r.Baked);
    }

    private static DrawnRoof RandomRoof(int limit)
    {
        var level = 1 + R(3); var x = R(limit); var y = R(limit); var width = 1 + R(9); var depth = 1 + R(9);
        var shape = (RoofShape)R(4); var facing = R(4);
        float? pitch = R(3) == 0 ? R(100) / 50f : null;
        var window = (uint)(R(4) == 0 ? R(100000) : 0);
        float? rise = R(3) == 0 ? R(150) / 50f : null;
        RoofEdge? edge = R(3) == 0 ? (RoofEdge)R(3) : null;
        var baked = R(5) == 0;
        return new DrawnRoof { Level = level, X = x, Y = y, Width = width, Depth = depth, Shape = shape, Facing = facing, Pitch = pitch, Window = window, Rise = rise, Edge = edge, Baked = baked };
    }

    public static void Run(StreamWriter output, string game)
    {
        O = output;
        var options = new EnumerationOptions { RecurseSubdirectories = true, MatchCasing = MatchCasing.CaseInsensitive };
        var houses = Directory.EnumerateFiles(game, "House*.iff", options).OrderBy(p => p, StringComparer.Ordinal).ToArray();
        var wallpaper = WallpaperCatalog.Open(game);
        foreach (var path in houses) House(path, game, wallpaper);
        Catalogs(game);
        Roofs();
        Maths();
        Poses(game);
    }

    private static void House(string path, string game, WallpaperCatalog wallpaper)
    {
        O.WriteLine("HOUSE " + path.Substring(game.Length));
        seed = 7;
        IffFile lot = null!;
        Try("open", () => lot = IffFile.Open(path));
        if (lot is null) return;
        for (var level = 0; level <= 17; level++)
        {
            var lv = level;
            Try($"walls{lv}", () =>
            {
                Init(); B(LotWalls.HasStoredArray(lot, lv)); B(LotWalls.HasNonEmptyWalls(lot, lv));
                var w = LotWalls.Read(lot, lv);
                void All() { B(w.HasAnySegment); for (var x = 0; x < 64; x++) for (var y = 0; y < 64; y++) { foreach (var v in w[x, y]) A(v); A(w.GetStyle(x, y, 0)); A(w.GetStyle(x, y, 1)); for (var s = 4; s < 8; s++) A(w.GetPattern(x, y, s)); } }
                All(); Lot(w.WriteTo(lot));
                for (var i = 0; i < 2000; i++)
                {
                    var x = R(64); var y = R(64); var k = R(5);
                    if (k == 0) { var b = R(8); var v = (byte)(R(3) == 0 ? 0 : R(256)); w[x, y][b] = v; }
                    else if (k == 1) { var side = R(2); var v = (ushort)R(i < 1000 ? 256 : 700); w.SetStyle(x, y, side, v); }
                    else if (k == 2) { var slot = 4 + R(4); var v = (ushort)R(i < 1000 ? 256 : 700); w.SetPattern(x, y, slot, v); }
                    else if (k == 3) { w[x, y].Clear(); }
                    else { var side = R(2); A(w.GetStyle(x, y, side)); }
                }
                All(); Lot(w.WriteTo(lot));
                Done($"walls{lv}");
            });
            Try($"floors{lv}", () =>
            {
                Init(); B(LotFloors.HasStoredArray(lot, lv)); B(LotFloors.HasNonEmptyFloor(lot, lv));
                var f = LotFloors.Read(lot, lv);
                B(f.HasAnyPattern);
                var flat = new ushort[4096]; for (var x = 0; x < 64; x++) for (var y = 0; y < 64; y++) { flat[x * 64 + y] = f[x, y]; A(f[x, y]); }
                A(LotRoadMarkings.AlignWithRuns(flat, 64)); foreach (var v in flat) A(v);
                Lot(f.WriteTo(lot));
                for (var i = 0; i < 500; i++) { var x = R(64); var y = R(64); var v = (ushort)(R(2) == 0 ? 10 + R(2) : R(200)); f[x, y] = v; }
                for (var x = 0; x < 64; x++) for (var y = 0; y < 64; y++) flat[x * 64 + y] = f[x, y];
                A(LotRoadMarkings.AlignWithRuns(flat, 64)); foreach (var v in flat) A(v);
                Lot(f.WriteTo(lot));
                f[1, 1] = 300; Lot(f.WriteTo(lot));
                Done($"floors{lv}");
            });
        }
        Try("terrain", () =>
        {
            Init(); var t = LotTerrain.Read(lot);
            for (var x = 0; x < 64; x++) for (var y = 0; y < 64; y++) { foreach (var v in t.Corners(x, y)) A(v); A(t.Height(x, y)); B(t.EditableTile(x, y)); B(t.IsFlatAt(x, y, t.ReferenceHeight(x, y))); }
            var snap = t.Snapshot();
            for (var i = 0; i < 200; i++) { var x = R(68) - 2; var y = R(68) - 2; var v = (byte)R(256); t.SetHeight(x, y, v); }
            Lot(t.WriteTo(lot)); t.Restore(snap); Lot(t.WriteTo(lot)); Done("terrain");
        });
        Try("water", () =>
        {
            Init(); var w = LotWater.Read(lot);
            for (var x = -1; x <= 64; x++) for (var y = -1; y <= 64; y++) { A(w[x, y]); B(w.IsWater(x, y)); }
            Lot(w.WriteTo(lot));
            for (var i = 0; i < 3000; i++) { var x = R(20); x += R(2) == 0 ? -1 : 45; var y = R(20) + 20; if (R(3) == 0) w.ClearWater(x, y); else w.SetWater(x, y); }
            for (var x = 0; x < 64; x++) for (var y = 0; y < 64; y++) A(w[x, y]);
            Lot(w.WriteTo(lot)); Done("water");
        });
        Try("grass", () =>
        {
            Init(); var g = LotGrass.Read(lot);
            for (var x = 0; x < 64; x++) for (var y = 0; y < 64; y++) A(g[x, y]);
            Lot(g.WriteTo(lot));
            for (var i = 0; i < 300; i++) { var x = R(64); var y = R(64); var v = R(400) - 70; g[x, y] = v; A(g[x, y]); }
            Lot(g.WriteTo(lot)); Done("grass");
        });
        Try("pool", () =>
        {
            Init(); var p = LotPool.Read(lot);
            void All() { for (var x = 0; x < 64; x++) for (var y = 0; y < 64; y++) { B(p.IsPool(x, y, 1)); B(p.Occupies(x, y, 1)); B(p.IsDeck(x, y, 1)); } Lot(p.WriteTo(lot)); }
            All();
            var tiles = LotTiles.Read(lot); var terrain = LotTerrain.Read(lot); var walls = LotWalls.Read(lot, 1);
            p.RebuildDeck(tiles, terrain, walls); All();
            for (var i = 0; i < 1500; i++) { var x = R(30) + 17; var y = R(30) + 17; var k = R(5); if (k < 2) p.AddPool(x, y); else if (k == 2) p.RemovePool(x, y); else if (k == 3) p.ClearDeck(x, y); else { var v = (byte)R(64); walls[x, y][0] = v; } }
            All(); p.RebuildDeck(tiles, terrain, walls); All(); p.RebuildDeck(tiles, terrain, walls, (x, y) => (x + y) % 5 == 0); All();
            Done("pool");
        });
        Try("tiles", () =>
        {
            Init(); var tiles = LotTiles.Read(lot);
            for (var level = -1; level <= 18; level++) B(tiles.HasAnyBuildableTile(level));
            for (var x = 0; x < 64; x++) for (var y = 0; y < 64; y++) { B(tiles.InsideLot(x, y)); B(tiles.Buildable(x, y, 1)); B(tiles.Buildable(x, y, 2)); B(tiles.Dug(x, y)); }
            B(tiles.AnyDug); B(LotTiles.HasBasement(lot)); A(LotTiles.BuiltStories(lot));
            Lot(LotTiles.RefreshStructuralFlags(lot));
            var dug = new List<(int, int)>(); for (var i = 0; i < 40; i++) { var x = R(70) - 3; var y = R(70) - 3; dug.Add((x, y)); }
            var basement = LotTiles.WithDug(lot, dug, true); Lot(basement); Lot(LotTiles.RefreshStructuralFlags(basement)); Lot(LotTiles.WithDug(basement, dug, false));
            Done("tiles");
        });
        RoomMap? map = null;
        for (var level = 1; level <= 16; level++)
        {
            var lv = level;
            if (lv > 1 && !RoomMap.HasLevel(lot, lv)) continue;
            Try($"rooms{lv}", () =>
            {
                Init(); var m = RoomMap.Build(lot, lv, 64, 64, lv == 1 || lv % 2 == 0);
                if (lv == 1) map = m;
                Rooms(m);
                for (var i = 0; i < 300; i++)
                {
                    var x = R(66) - 1; var y = R(66) - 1; var style = (ushort)R(20); var selected = (uint)R(64);
                    var fx = R(66) - 1; var fy = R(66) - 1; var turns = R(4);
                    if (m.ExpandedWallAt(fx, fy) is not { } from) { A(-1); continue; }
                    var rotated = from.WithRotatedSides(turns).WithWallStyleOverlay(style, selected).WithWallSideOrientation(1u << R(6), (byte)R(4));
                    Bytes(rotated.Bytes);
                    B(m.ApplyWallStyleOverlay(x, y, style, selected, rotated));
                }
                A(m.WallRevision);
                Rooms(m);
                Done($"rooms{lv}");
            });
        }
        Try("foundation", () =>
        {
            Init(); var f = LotFoundation.Read(lot);
            void All(LotFoundation f)
            {
                B(f.Any); A(f.Revision); foreach (var q in f.Patterns()) A(q);
                for (var x = -1; x <= 64; x++) for (var y = -1; y <= 64; y++)
                {
                    B(f.IsFoundation(x, y)); B(f.IsWholeFoundation(x, y)); A(f.RaisedHalf(x, y)); A(f.Units(x, y)); A(f.Pattern(x, y)); A(f.SidePattern(x, y, (x + y + 4) % 5));
                    F(f.TileHeight(x, y)); F(f.HalfLift(x, y, (x + 2 * y + 6) % 5)); B(f.IsSteps(x, y)); B(f.Occupies(x, y)); A(f.StepsDirection(x, y));
                    F(f.TileLift(x, y, ((x * 7 + y) & 15) / 8f - .5f, ((y * 5 + x) & 15) / 8f - .5f)); F(f.PointLift(x + .3f, y + .7f)); F(f.VertexLift(x, y));
                    F(f.WallObjectLift(x, y, x + y, x * y)); B(f.Matches(x, y, 4, 21));
                    foreach (var (dx, dy) in new[] { (1, 0), (0, 1), (-1, 0), (0, -1), (1, 1) }) { F(f.EdgeLift(x, y, x + dx, y + dy)); B(f.EdgeBlocked(x, y, x + dx, y + dy)); }
                }
                Lot(f.WriteTo(lot));
            }
            All(f);
            for (var i = 0; i < 1500; i++)
            {
                var x = R(24) - 2; var y = R(24) + 20; var k = R(5);
                if (k == 0) { var raised = R(4) != 0; var u = R(8); var p = (ushort)R(40); f.SetFoundation(x, y, raised, u, p); }
                else if (k == 1) { var half = R(6); var u = 2 + 2 * R(3); var p = (ushort)R(40); f.SetHalfFoundation(x, y, half, u, p); }
                else if (k == 2) { var d = R(6) - 1; f.SetSteps(x, y, d); }
                else if (k == 3) { var side = R(6) - 1; var p = (ushort)(R(3) == 0 ? 65535 : R(30)); B(f.SetSidePattern(x, y, side, p)); }
                else { A(LotFoundation.DiagonalSide(R(6))); A(LotFoundation.StepCount(R(8))); var rise = RF(); F(LotFoundation.StepFraction(rise, R(8))); var half = R(6); var fx = RF(); var fy = RF(); B(LotFoundation.InHalf(half, fx, fy)); var other = R(6); B(LotFoundation.HalfTouches(other, R(4))); B(f.RaisedAtEdge(x, y, R(4))); F(f.TileTopLift(x, y)); }
            }
            All(f); All(f.Clone()); All(f.WithOverhangs(null)); All(f.WithOverhangs(map)); All(f.WithOverhangs(map, (x, y) => (x * 3 + y) % 4 != 0));
            All(LotFoundation.Read(f.WriteTo(lot)));
            Done("foundation");
        });
        Try("wallpaper", () =>
        {
            Init(); var walls = LotWalls.Read(lot, 1); var budget = new Budget();
            var tool = new WallpaperTool(walls, wallpaper, budget, LotTiles.Read(lot));
            void S(bool r) { B(r); A(tool.Pending); B(tool.InsufficientFunds); A(tool.Error); }
            for (var i = 0; i < 6000; i++)
            {
                var x = R(66) - 1; var y = R(66) - 1; var bit = 1 << R(6); var side = bit < 16 ? 0 : bit == 16 ? (R(2) == 0 ? 2 : 4) : (R(2) == 0 ? 1 : 3); if (R(9) == 0) side = 0;
                var pattern = R(30); var erase = R(4) == 0;
                budget.Funds = R(10) == 0 ? R(20) : 100000;
                if (R(20) == 0) A(tool.Commit());
                try { S(tool.Dot(x, y, bit, side, pattern, erase)); } catch (ArgumentException) { A(-1); }
            }
            for (var i = 0; i < 150 && map is not null; i++)
            {
                var x = R(64); var y = R(64); var pattern = R(30); var erase = R(5) == 0; var side = R(5);
                budget.Funds = R(5) == 0 ? R(200) : 1000000;
                try { A(tool.Fill(map, x, y, pattern, erase, side)); } catch (ArgumentException) { A(-1); }
                A(tool.Pending); B(tool.InsufficientFunds); A(tool.Error);
            }
            A(tool.Commit()); A(budget.Total);
            Lot(walls.WriteTo(lot)); Done("wallpaper");
        });
        Try("roof", () =>
        {
            Init(); var roof = LotRoof.Read(lot); F(roof.Pitch); foreach (var c in roof.Style) A(c); B(roof.Present);
            Lot(roof.WriteTo(lot));
            B(roof.SetPitch(R(300) / 100f - .2f)); B(roof.SetStyle("style" + R(5))); Lot(roof.WriteTo(lot));
            var plan = LotRoofPlan.Read(lot);
            A((int)plan.Auto); A((int)plan.Trim); A((int)plan.TrimColor); A(plan.Roofs.Count); foreach (var r in plan.Roofs) RoofValue(r);
            for (var i = 0; i < 60; i++)
            {
                var k = R(5);
                if (k < 3) B(plan.Add(RandomRoof(50)));
                else if (k == 3) { var level = 1 + R(3); var x = R(50); var y = R(50); var w = 1 + R(9); var d = 1 + R(9); A(plan.Erase(level, x, y, w, d)); }
                else { var level = 1 + R(3); var x = R(50); var y = R(50); RoofValue(plan.DormerAt(level, x, y)); foreach (var r in plan.Overlapping(level, x, y, 5, 5)) RoofValue(r); }
            }
            foreach (var r in plan.Roofs) RoofValue(r);
            var written = plan.WriteTo(lot); Lot(written);
            var again = LotRoofPlan.Read(written); foreach (var r in again.Roofs) RoofValue(r);
            if (again.Roofs.Count > 0)
            {
                var first = again.Roofs[0];
                var selected = LotRoofPlan.WithSelection(written, first); Lot(selected); RoofValue(LotRoofPlan.Selection(selected));
                var ghost = LotRoofPlan.WithGhost(written, first); Lot(ghost); RoofValue(LotRoofPlan.Ghost(ghost));
                var erasing = LotRoofPlan.WithErasing(written, [first]); Lot(erasing); foreach (var r in LotRoofPlan.Erasing(erasing)) RoofValue(r);
                A(again.Bake([RandomRoof(50), first]));
            }
            Done("roof");
        });
    }

    // Roof coverage over every house, as built and again with gable roofs chosen and a few drawn.
    public static void Coverage(StreamWriter output, string game)
    {
        O = output;
        var options = new EnumerationOptions { RecurseSubdirectories = true, MatchCasing = MatchCasing.CaseInsensitive };
        var houses = Directory.EnumerateFiles(game, "House*.iff", options).OrderBy(p => p, StringComparer.Ordinal).ToArray();
        seed = 21;
        for (var n = 0; n < 600; n++)
        {
            Init();
            var size = 6 + R(20); var density = 1 + R(9);
            var mask = new bool[size * size]; var blocked = new bool[size * size];
            for (var i = 0; i < mask.Length; i++) { mask[i] = R(10) < density; blocked[i] = R(12) == 0; }
            foreach (var r in RoofFootprint.Cover(mask, size, n % 2 == 0 ? null : blocked)) { A(r.X); A(r.Y); A(r.Width); A(r.Depth); A(r.Facing); }
            Done($"cover{n}");
        }
        foreach (var path in houses)
        {
            O.WriteLine("HOUSE " + path.Substring(game.Length));
            seed = 31;
            IffFile lot = null!;
            Try("open", () => lot = IffFile.Open(path));
            if (lot is null) continue;
            Try("plain", () => Covered(lot, "plain"));
            Try("gable", () =>
            {
                var plan = LotRoofPlan.Read(lot); plan.SetAuto(AutoRoofStyle.Gable);
                for (var i = 0; i < 6; i++) plan.Add(RandomRoof(50));
                Covered(plan.WriteTo(lot), "gable");
            });
        }
    }

    private static void Covered(IffFile lot, string name)
    {
        var levels = LotRoofCoverage.Build(lot, Math.Max(2, LotTiles.BuiltStories(lot)), []);
        foreach (var (level, coverage) in levels)
        {
            Init();
            B(coverage.Classic is not null); A(coverage.Size);
            for (var row = 0; row < coverage.Size; row++) for (var column = 0; column < coverage.Size; column++) { B(coverage.Has(row, column)); B(coverage.HasShaped(row, column)); }
            for (var x = 0; x < 64; x++) for (var y = 0; y < 64; y++) B(coverage.UnderUpperFloor(x, y));
            A(coverage.Roofs.Count);
            foreach (var roof in coverage.Roofs.Take(40))
            {
                RoofValue(roof);
                foreach (var cut in coverage.Cuts(roof)) { F(cut.A); F(cut.B); F(cut.C); }
                var dormerBase = roof.Shape == RoofShape.Dormer ? coverage.DormerBase(roof, .5f) : 0;
                F(dormerBase);
                Geometry(coverage.Shape(roof, .5f, dormerBase, .15f));
                if (roof.Shape == RoofShape.Dormer) { A(coverage.DormerFrontWall(roof, .5f)); F(coverage.DormerRiseForWindow(roof, .5f, 64, 90) ?? -1); }
                F(coverage.SurfaceHeight(roof, roof.X + roof.Width / 2f, roof.Y + roof.Depth / 2f, .5f) ?? -99);
            }
            for (var i = 0; i < 60; i++)
            {
                var x = 2 + R(58); var y = 2 + R(58);
                F(coverage.HostHeight(x + .5f, y + .25f, .5f));
                RoofValue(coverage.PlaceDormer(level, x, y, .5f));
            }
            Done($"{name}{level}");
        }
    }

    private static void Rooms(RoomMap m)
    {
        A(m.RoomCount); B(m.HasAuthoritativeOutsideRooms); foreach (var id in m.RoomIds) { A(id); B(m.IsOutside(id)); B(m.LightControlFlag75(id)); foreach (var (x, y) in m.TilesInRoom(id)) { A(x); A(y); } Try("area", () => { A(m.RoomHalfArea(id, false)); A(m.RoomHalfArea(id, true)); }); }
        for (var y = -1; y <= 64; y++) for (var x = -1; x <= 64; x++)
        {
            foreach (var (sx, sy) in new[] { (8, 8), (4, 4), (12, 12), (12, 4), (4, 12) }) A(m.RoomAtPosition(x * 16 + sx, y * 16 + sy));
            A(m.RouteBlockingMaskAt(x, y)); for (var d = 0; d < 8; d++) B(m.BlocksRouteDirectionAt(x, y, d));
            A(m.RoomKeyWallAdjacencyAt(x, y)); A(m.RoomKeyWallAdjacencyGridByteAt(x, y)); A(m.DiagonalKind(x, y));
            B(m.HasDiagonalWall(x, y)); B(m.HasRoomDividingDiagonal(x, y)); A(m.WaterGridByteAt(x, y)); A(m.FloorGridWordOrZeroAt(x, y));
            var adjacent = m.AdjacentRoomsAtTile(x, y); A(adjacent is { } a ? a.First * 65536L + a.Second : -1);
            var wall = m.ExpandedWallAt(x, y); B(wall is not null); if (wall is { } w) Bytes(w.Bytes);
            if (m.StatisticsInputAt(x, y) is { } input)
                foreach (var branch in new[] { false, true }) { var c = RoomTileStatistics.AccumulateKnown(input, branch); A(c.Counter38); A(c.Counter3C); A(c.Counter54); A(c.Counter60); A(c.Counter64); }
        }
    }

    private static void Catalogs(string game)
    {
        O.WriteLine("CATALOGS");
        for (byte lang = 0; lang <= 21; lang++)
        {
            var l = lang;
            Try($"cat{l}", () =>
            {
                Init();
                var f = FloorCatalog.Open(game, l); A(f.TerrainPrice()); A(f.WaterPrice());
                foreach (var p in f.Patterns) { A(p); A(f.Price(p)); }
                var wp = WallpaperCatalog.Open(game, l); for (var p = 0; p < 1200; p++) { B(wp.Contains(p)); A(wp.Price(p)); }
                var w = WallCatalog.Open(game, l); foreach (var p in w.Styles) { A(p); A(w.Price(p)); }
                Done($"cat{l}");
            });
        }
        foreach (var (kind, list) in new[] { ("floor", FloorCatalog.DynamicEntries(game)), ("wall", WallpaperCatalog.DynamicEntries(game)) })
        {
            foreach (var e in list)
            {
                Init();
                Try("entry", () => Bytes(e.Open().Bytes.Span));
                IffFile? iff;
                var found = kind == "floor" ? FloorCatalog.TryOpenFloorIffByName(game, e.FileName.ToUpperInvariant(), out iff) : WallpaperCatalog.TryOpenWallpaperIffByName(game, e.FileName.ToUpperInvariant(), out iff);
                B(found); if (found) Bytes(iff!.Bytes.Span);
                Done($"{kind} {e.PatternId} {e.FileName}");
            }
        }
        var gameData = ObjectRegistry.Resolve(game, "GameData")!;
        foreach (var (p, f) in FloorCatalog.DynamicFiles(gameData)) O.WriteLine($"ff {p} {f}");
        foreach (var (p, f) in WallpaperCatalog.DynamicFiles(gameData)) O.WriteLine($"wf {p} {f}");
        foreach (var name in new[] { "Build.iff", "BUILD.IFF", "walls.iff", "floors.iff", "Sprites.iff", "nothing.iff" })
        {
            Init(); var core = FloorCatalog.TryOpenCoreIff(gameData, name); B(core is not null); if (core is not null) Bytes(core.Bytes.Span); Done("core " + name);
        }
    }

    private static void Roofs()
    {
        O.WriteLine("ROOFS");
        seed = 11;
        for (var n = 0; n < 1500; n++)
        {
            Try($"shape{n}", () =>
            {
                Init();
                var roof = RandomRoof(20);
                var pitch = R(200) / 100f; var dormerBase = R(100) / 40f; var depth = R(3) * .1f;
                var cuts = new List<RoofCut>();
                for (var i = R(4) - 1; i > 0; i--) { var a = R(3) - 1; var b = R(3) - 1; var c = R(30) - 10; cuts.Add(new RoofCut(a, b, c)); }
                Func<float, float, float, bool> hiddenPoint = (x, height, y) => ((int)x + (int)y) % 4 == 0;
                var g = RoofShapeMesh.Build(roof, pitch, dormerBase, depth, R(2) == 0 ? null : hiddenPoint, cuts);
                Geometry(g);
                F(RoofShapeMesh.DormerRidge(roof, pitch, dormerBase));
                var ww = R(400); var wh = R(400); F(RoofShapeMesh.DormerRiseForWindow(ww, wh, pitch) ?? -1);
                var mod = 2 + R(5);
                Func<int, int, bool> hidden = (x, y) => (x * 3 + y) % mod == 0;
                Func<int, int, bool> solid = (x, y) => (x + y * 5) % mod == 1;
                Geometry(RoofShapeMesh.Without(g, hidden));
                Geometry(RoofShapeMesh.Without(g, hidden, solid, (face, x, y) => (face.Line + x + y) % 3 == 0));
                V(RoofShapeMesh.ExposedCutTrim(g.Surface, hidden, solid, .15f));
                V(RoofShapeMesh.CutCaps(g.Surface, hidden));
                V(RoofShapeMesh.Clip(g.Surface, hidden));
                V(RoofShapeMesh.EaveTrim(g.Surface, .08f));
                var other = RoofShapeMesh.Build(RandomRoof(20), R(150) / 100f);
                var clip = R(2) == 0;
                V(RoofShapeMesh.Above(g.Surface, other.Surface, clip));
                for (var i = 0; i < 30; i++) { var x = R(2000) / 64f; var y = R(2000) / 64f; F(RoofShapeMesh.HeightAt(g.Surface, x, y) ?? -99); }
                var shade = new RoofShade(32); shade.AddSurface(other.Surface); var bx = R(32); var by = R(32); shade.AddBlock(bx, by, R(50) / 10f);
                if (n % 10 == 0) V(shade.Film(g.Surface));
                Done($"shape{n}");
            });
        }
        for (var n = 0; n < 400; n++)
        {
            Try($"grid{n}", () =>
            {
                Init();
                var size = 8 + R(20); var density = 1 + R(9);
                var upper = new RoofGrid(size); var grid = new RoofGrid(size);
                foreach (var target in new[] { upper, grid })
                    for (var row = 0; row < size; row++) for (var column = 0; column < size; column++) { var roofed = R(10) < density; var blocked = R(10) == 0; target.Seed(row, column, roofed, blocked); }
                upper.Plan();
                var grow = R(2) == 0; grid.Plan(grow, R(2) == 0 ? upper : null);
                for (var row = 0; row < size; row++) for (var column = 0; column < size; column++)
                {
                    A(grid.Flags(row, column)); A(grid.Height(row, column));
                    if (!grid.Has(row, column)) continue;
                    Try("cell", () => { var (id, turns) = grid.MeshResource(row, column); A(id); A(turns); V(RoofCellMesh.Build(grid, row, column, .5f)); });
                }
                Done($"grid{n}");
            });
        }
        for (var resource = -1; resource <= 17; resource++) { var id = resource; Try($"resource{id}", () => { Init(); V(RoofCellMesh.Build(id, .75f)); Done($"resource{id}"); }); }
    }

    private static void Maths()
    {
        O.WriteLine("MATH");
        seed = 99;
        Init();
        for (var i = 0; i < 100000; i++)
        {
            var a = RF(); var b = RF(); var c = R(400) / 128f;
            var direction = (short)R(20000);
            F(AvatarDirection.Angle(direction)); F(AvatarDirection.Angle(a)); F(AvatarDirection.LotFacingAngle(a));
            F(AvatarDirection.Approach(a, b, c, out var clamped)); B(clamped); F(AvatarDirection.Toward(a, b)); A(AvatarDirection.ToObjectDirection(a * 3.7f));
            float? animator = R(3) == 0 ? null : a; var od = (short)R(8); float? inherited = R(3) == 0 ? c : null;
            F(AvatarDirection.ShortestDelta(a, b)); F(AvatarDirection.RootDirection(animator, od, b, inherited));
            var px = R(1000); var py = R(1000); var sd = (short)(R(32) - 8);
            var p = LotGeometry.SlotPosition(new ObjectPosition(px, py, 1), sd, a, b); A(p.X); A(p.Y);
            F(Pose.AdvanceHeadAdjustment(a / 8, b, c, R(4) != 0, out var limited)); B(limited);
            var ty = RF(); F(Pose.HeadDirection(new Vector2(a, b), new Vector2(c, ty), 1.5f));
            var fade = Pose.LocomotionFade(c, a, c / 4, .6f, .2f, b * 100, c); B(fade is not null); if (fade is { } q) { F(q.TargetWeight); A(q.DurationMilliseconds); }
        }
        Done("math");
        Init();
        for (var level = -3; level < 20; level++) { A(LotGeometry.Elevation(level)); A(LotGeometry.LevelAtElevation(level)); for (var o = -18; o < 19; o++) { A(LotGeometry.OffsetLevel(level, o)); A(LotGeometry.ElevationDelta(level, o)); } }
        Done("levels");
    }

    private static void Poses(string game)
    {
        O.WriteLine("POSES");
        var anim = CharacterSearchPath.Animation(game);
        var skeletons = new List<Skeleton>();
        var animations = new List<(Animation, string)>();
        foreach (var file in anim.Files.OrderBy(f => f.Name, StringComparer.OrdinalIgnoreCase))
        {
            var ext = file.Extension.ToLowerInvariant();
            if (ext is not (".cmx" or ".bcf")) continue;
            try
            {
                var data = ext == ".cmx" ? CharacterData.ReadText(file.Read(), file.Name) : CharacterData.ReadBinary(file.Read(), file.Name);
                skeletons.AddRange(data.Skeletons);
                foreach (var a in data.Animations) animations.Add((a, file.Name));
            }
            catch (Exception) { O.WriteLine($"{file.Name} ERR"); }
        }
        O.WriteLine($"skeletons {skeletons.Count} animations {animations.Count}");
        var unique = skeletons.GroupBy(s => s.Name).Select(g => g.First()).ToArray();
        void P(IReadOnlyList<BonePose> pose)
        {
            foreach (var b in pose) { B(b.Animated); foreach (var v in new[] { b.LocalTranslation, b.WorldTranslation }) { F(v.X); F(v.Y); F(v.Z); } foreach (var r in new[] { b.LocalRotation, b.WorldRotation }) { F(r.X); F(r.Y); F(r.Z); F(r.W); } }
        }
        foreach (var s in unique)
        {
            Try("bind " + s.Name, () => { Init(); P(Pose.BindPose(s)); foreach (var b in Pose.BindPose(s)) { var v = Pose.RegistrationTranslation(b, "HeadFake"); F(v.X); F(v.Y); F(v.Z); } Done("bind " + s.Name); });
        }
        seed = 5;
        var n = 0;
        IReadOnlyList<BonePose>? previous = null; Skeleton? previousSkeleton = null;
        foreach (var (a, source) in animations)
        {
            var curveFile = anim.Find(a.CurveName + ".cfp");
            if (curveFile is null) continue;
            try
            {
                var curves = AnimationCurveFile.Read(curveFile.Read(), curveFile.Name, a.TranslationCount, a.RotationCount);
                var want = a.Name.StartsWith("a2", StringComparison.Ordinal) ? "adult" : a.Name.StartsWith("c2", StringComparison.Ordinal) ? "child" : null;
                var s = want is not null && unique.FirstOrDefault(k => k.Name == want) is { } found ? found : unique[n % unique.Length];
                n++;
                Init();
                var length = a.PlaybackFrameCount;
                for (var i = 0; i < 6; i++)
                {
                    double frame = i == 0 ? 0 : i == 1 ? length - 0.5 : R(length * 100 + 200) / 100.0 - 1;
                    var weight = R(3) == 0 ? R(100) / 100f : 1f; var loop = R(2) == 0; var interpolate = R(5) != 0; var unblended = R(4) != 0;
                    var basis = previousSkeleton == s && R(2) == 0 ? previous : null;
                    var pose = Pose.Sample(s, a, curves, frame, basis, weight, loop, interpolate, unblended);
                    P(pose);
                    P(Pose.ApplyHeadAdjustment(s, pose, (R(600) - 300) / 100f));
                    previous = pose; previousSkeleton = s;
                }
                if (s.Bones.Any(b => b.Name == "ROOT") && s.Bones.Any(b => b.Name == "PELVIS"))
                { var st = Pose.LocomotionStrides(s, a, curves, 0, "ROOT", length / 2f, "PELVIS"); F(st.MarkerOneStride); F(st.MarkerTwoStride); }
                Done($"anim {source} {a.Name} {s.Name}");
            }
            catch (Exception) { O.WriteLine($"anim {source} {a.Name} ERR"); }
        }
    }

    private sealed class Budget : IFamilyBudget
    {
        public int Funds; public long Total;
        public int ReadFamilyBudget() => Funds;
        public void AlterFamilyBudget(int type, int amount) => Total += type * 1000003L + amount;
        public void AdvanceBudgetDay() { }
    }
}
