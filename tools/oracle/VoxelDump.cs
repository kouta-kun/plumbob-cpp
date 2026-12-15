using SimsEngine.Formats;
using SimsSimulation;

// BuildOrthoDepthMap on stamps made from real objects of the game.
static class VoxelDump
{
    static ulong state = 0x3C6EF372FE94F82BUL;
    static uint Next()
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return (uint)(state >> 16);
    }
    static int I(int range) => (int)(Next() % (uint)range);

    public static void Run(StreamWriter o, string game)
    {
        var fars = Directory.EnumerateFiles(game, "*.far", new EnumerationOptions { RecurseSubdirectories = true })
            .Select(p => Path.GetRelativePath(game, p).Replace('\\', '/')).OrderBy(p => p, StringComparer.Ordinal).ToArray();
        var objects = new List<(IffFile File, Objd Definition, ushort Group)>();
        foreach (var relative in fars)
        {
            if (objects.Count >= 400) break;
            FarArchive archive;
            try { archive = FarArchive.Open(Path.Combine(game, relative)); } catch (Exception) { continue; }
            foreach (var entry in archive.Entries)
            {
                if (!entry.Name.EndsWith(".iff", StringComparison.OrdinalIgnoreCase)) continue;
                IffFile iff;
                try { iff = archive.ReadIff(entry, relative); } catch (Exception) { continue; }
                foreach (var chunk in iff.OfType(ResourceType.Objd).Take(2))
                {
                    try
                    {
                        var definition = Objd.Read(iff, chunk);
                        var group = (ushort)definition[ObjdField.BaseGraphic];
                        if (iff.Find(ResourceType.Dgrp, group) is null) continue;
                        objects.Add((iff, definition, group));
                    }
                    catch (Exception) { }
                }
            }
        }
        o.WriteLine($"objects {objects.Count}");
        for (var round = 0; round < 6; round++)
        {
            var lotSize = 12 + round * 3;
            var stamps = new List<SceneExporter.VoxelStamp>();
            var count = 20 + I(60);
            for (var k = 0; k < count; k++)
            {
                var (file, definition, group) = objects[I(objects.Count)];
                short[]? flags = I(3) == 0 ? new short[] { (short)I(2), (short)I(2), 1, 0 } : null;
                var scale = new[] { 1f, 0.9f, 0.65f, 0f }[I(4)];
                var x = 2f + I(lotSize - 4) + I(16) / 16f;
                var y = 2f + I(lotSize - 4) + I(16) / 16f;
                var z = I(3) * 2.95f + I(4) * 0.25f;
                var direction = I(4) * 2;
                var level = 1 + I(round + 1);
                stamps.Add(new SceneExporter.VoxelStamp(file, group, definition, direction, flags, x, y, z, level, scale, I(4) == 0));
            }
            Func<float, float, float>? elevation = round % 2 == 0 ? null : (x, y) => (x * 0.5f + y * 0.25f) * 0.8f;
            Func<float, float, float>? lift = round % 3 == 0 ? null : (x, y) => x > 6 && y > 4 ? 8f : 0f;
            var map = (OverheadMapRecordProxy)SceneExporterAccess.Voxel(lotSize, round % 4, stamps, elevation, lift);
            o.WriteLine($"round {round} {lotSize} {map.Width} {map.Height} {map.Samples} {map.Digest}");
        }
    }
}

readonly record struct OverheadMapRecordProxy(int Width, int Height, int Samples, string Digest);

static class SceneExporterAccess
{
    public static object Voxel(int lotSize, int orientation, List<SceneExporter.VoxelStamp> stamps, Func<float, float, float>? elevation, Func<float, float, float>? lift)
    {
        var method = typeof(SceneExporter).GetMethod("BuildOrthoDepthMap", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Static)!;
        var record = method.Invoke(null, [lotSize, orientation, stamps, elevation, lift])!;
        var type = record.GetType();
        var pixels = (byte[])type.GetProperty("Pixels")!.GetValue(record)!;
        var hash = 14695981039346656037UL;
        foreach (var b in pixels) hash = unchecked((hash ^ b) * 1099511628211UL);
        return new OverheadMapRecordProxy((int)type.GetProperty("Width")!.GetValue(record)!, (int)type.GetProperty("Height")!.GetValue(record)!,
            (int)type.GetProperty("SamplesPerTile")!.GetValue(record)!, $"{pixels.Length}:{hash:x16}");
    }
}
