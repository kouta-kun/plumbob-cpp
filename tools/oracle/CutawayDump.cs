using System.Reflection;
using SimsEngine.Formats;
using SimsEngine.World;
using SimsSimulation;

// The cutaway masks, probe rooms and lot array readers of the scene exporter, on every house of the game.
static class CutawayDump
{
    static ulong state = 0x9E3779B97F4A7C15UL;
    static uint Next()
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return (uint)(state >> 16);
    }
    static int I(int range) => (int)(Next() % (uint)range);

    static ulong Fnv(ulong hash, ulong value) => unchecked((hash ^ value) * 1099511628211UL);
    static ulong HashBytes(IEnumerable<byte> bytes) { var h = 14695981039346656037UL; foreach (var b in bytes) h = Fnv(h, b); return h; }

    static object? Call(string name, params object?[] args) =>
        typeof(SceneExporter).GetMethod(name, BindingFlags.NonPublic | BindingFlags.Static | BindingFlags.Public)!.Invoke(null, args);

    public static void Run(StreamWriter o, string game)
    {
        var options = new EnumerationOptions { RecurseSubdirectories = true, MatchCasing = MatchCasing.CaseInsensitive };
        var houses = Directory.EnumerateFiles(game, "House*.iff", options).OrderBy(p => p, StringComparer.Ordinal).ToArray();
        foreach (var path in houses)
        {
            o.WriteLine("HOUSE " + path[game.Length..]);
            IffFile lot;
            try { lot = IffFile.Open(path); } catch (Exception) { o.WriteLine("open-error"); continue; }
            state = 0x9E3779B97F4A7C15UL;
            var heights = (float[])Call("ReadHeights", lot)!;
            o.WriteLine($"heights {HashBytes(heights.SelectMany(BitConverter.GetBytes))}");
            o.WriteLine($"grass {HashBytes((byte[])Call("ReadGrass", lot)!)}");
            o.WriteLine($"terrain {HashBytes(((short[])Call("TerrainHeights", lot, 64)!).SelectMany(BitConverter.GetBytes))}");
            for (var level = 1; level <= 3; level++)
            {
                o.WriteLine($"floors{level} {HashBytes(((ushort[])Call("ReadFloors", lot, level)!).SelectMany(BitConverter.GetBytes))}");
                var walls = (LotArray?)Call("ReadWalls", lot, level);
                o.WriteLine($"walls{level} {(walls is null ? "null" : $"{walls.Rows} {walls.Width} {walls.ElementSize} {HashBytes(walls.Data)}")}");
            }
            for (var level = 1; level <= 2; level++)
            {
                if (level > 1 && !RoomMap.HasLevel(lot, level)) continue;
                RoomMap rooms;
                try { rooms = RoomMap.Build(lot, level, 64, 64, level == 1 || level % 2 == 0); } catch (Exception) { o.WriteLine("rooms-error"); continue; }
                var walls = (LotArray?)Call("ReadWalls", lot, level);
                var roomIds = rooms.RoomIds.Where(r => r != RoomMap.NoRoom).Distinct().ToList();
                for (var round = 0; round < 40; round++)
                {
                    var orientation = round % 4;
                    var camera = new LotCamera(orientation, 64, 64);
                    var tile = I(5) == 0 ? ((int, int)?)null : (I(70) - 3, I(70) - 3);
                    var sim = I(3) == 0 ? ((int, int)?)null : (I(64), I(64));
                    var picked = new List<ushort>();
                    for (var k = I(3); k > 0 && roomIds.Count > 0; k--) picked.Add(roomIds[I(roomIds.Count)]);
                    var zoom = 1 + I(3);
                    var raise = I(2) == 0;
                    var baseHeight = I(3) * 4f;
                    var mask = SceneExporter.ComputeCutawayMask(rooms, camera, 64, "cutaway", tile, picked, sim, zoom, heights, baseHeight, raise, walls, null);
                    var count = mask?.Count(m => m) ?? -1;
                    o.WriteLine($"mask L{level} r{round} {count} {(mask is null ? 0 : HashBytes(mask.Select(m => (byte)(m ? 1 : 0))))}");
                    var px = I(64); var py = I(64);
                    o.WriteLine($"probe {SceneExporter.CutawayProbeRoom(rooms, camera, 64, px, py, zoom)}");
                    var edge = SceneExporter.EdgeOwner(px, py, px + I(3) - 1, py + I(3) - 1);
                    o.WriteLine($"edge {edge.X} {edge.Y} {edge.Side}");
                }
                var off = SceneExporter.ComputeCutawayMask(rooms, new LotCamera(0, 64, 64), 64, "down", null, null, null, 2, heights, 0f);
                o.WriteLine($"off {(off is null ? "null" : "mask")}");
            }
        }
        for (short house = 0; house < 110; house++) o.WriteLine($"terrainType {house} {SceneExporter.TerrainType(house)}");
        for (var x = -2; x < 68; x += 3)
        for (var y = -2; y < 68; y += 5)
        {
            var hs = new float[64 * 64];
            for (var i = 0; i < hs.Length; i++) hs[i] = (i * 37 % 91) * 0.5f;
            o.WriteLine($"elev {x} {y} {BitConverter.SingleToUInt32Bits((float)Call("ElevationAt", hs, 3f, x * 0.37f, y * 0.61f)!):x8}");
        }
    }
}
