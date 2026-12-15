using System.Reflection;
using SimsEngine.Formats;
using SimsEngine.World;
using SimsSimulation;

// ReadDgrpPart, GetPartRgbaBytes, GetPartDepthBytes, SoftenBakedRim and the architecture depth textures.
static class SpritePartsDump
{
    static ulong state = 0xA24BAED4963EE407UL;
    static uint Next()
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return (uint)(state >> 16);
    }
    static int I(int range) => (int)(Next() % (uint)range);
    static string Digest(byte[]? bytes)
    {
        if (bytes is null) return "null";
        var hash = 14695981039346656037UL;
        foreach (var b in bytes) hash = unchecked((hash ^ b) * 1099511628211UL);
        return $"{bytes.Length}:{hash:x16}";
    }
    static MethodInfo M(string name) => typeof(SceneExporter).GetMethod(name, BindingFlags.NonPublic | BindingFlags.Static | BindingFlags.Public)!;

    public static void Run(StreamWriter o, string game)
    {
        var read = M("ReadDgrpPart");
        var rgba = M("GetPartRgbaBytes");
        var depth = M("GetPartDepthBytes");
        var fars = Directory.EnumerateFiles(game, "*.far", new EnumerationOptions { RecurseSubdirectories = true })
            .Select(p => Path.GetRelativePath(game, p).Replace('\\', '/')).OrderBy(p => p, StringComparer.Ordinal).ToArray();
        var seen = 0;
        foreach (var relative in fars)
        {
            FarArchive archive;
            try { archive = FarArchive.Open(Path.Combine(game, relative)); } catch (Exception) { continue; }
            foreach (var entry in archive.Entries)
            {
                if (!entry.Name.EndsWith(".iff", StringComparison.OrdinalIgnoreCase)) continue;
                IffFile iff;
                try { iff = archive.ReadIff(entry, relative); } catch (Exception) { continue; }
                var groups = iff.OfType(ResourceType.Dgrp).Take(3).ToList();
                if (groups.Count == 0) continue;
                if (seen++ >= 160) goto done;
                o.WriteLine($"IFF {relative}:{entry.Name}");
                foreach (var chunk in groups)
                {
                    DrawGroup group;
                    try { group = DrawGroup.Read(iff, chunk); } catch (Exception) { o.WriteLine("group-error"); continue; }
                    foreach (var image in group.Images.Take(2))
                    foreach (var part in image.Sprites.Take(3))
                    {
                        var missing = new HashSet<string>(StringComparer.Ordinal);
                        var result = read.Invoke(null, [iff, part, (short)I(100), missing])!;
                        var type = result.GetType();
                        var frame = (DepthFrame?)type.GetField("Item1")!.GetValue(result);
                        var legacy = (IndexedFrame?)type.GetField("Item2")!.GetValue(result);
                        var width = (int)type.GetField("Item3")!.GetValue(result)!;
                        var height = (int)type.GetField("Item4")!.GetValue(result)!;
                        var palette = (int)type.GetField("Item5")!.GetValue(result)!;
                        o.WriteLine($"part {part.SpriteId} {part.Frame} {part.Flags} {width} {height} {palette} {(frame is null ? "-" : "d")}{(legacy is null ? "-" : "l")} [{string.Join(",", missing.OrderBy(m => m, StringComparer.Ordinal))}]");
                        if (width <= 0 || height <= 0) continue;
                        o.WriteLine($" rgba {Digest((byte[]?)rgba.Invoke(null, [iff, part, frame, legacy, width, height, palette]))}");
                        if (frame is not null) o.WriteLine($" depth {Digest((byte[])depth.Invoke(null, [iff, part, frame])!)}");
                    }
                }
            }
        }
    done:
        var soften = M("SoftenBakedRim");
        for (var round = 0; round < 60; round++)
        {
            int w = 3 + I(40), h = 3 + I(40);
            var pixels = new byte[w * h * 4];
            for (var i = 0; i < w * h; i++)
            {
                var solid = I(10) < 7;
                pixels[i * 4] = (byte)I(256); pixels[i * 4 + 1] = (byte)I(256); pixels[i * 4 + 2] = (byte)I(256);
                pixels[i * 4 + 3] = (byte)(solid ? 1 + I(255) : 0);
            }
            soften.Invoke(null, [pixels, w, h]);
            o.WriteLine($"soften {w} {h} {Digest(pixels)}");
        }
        var wallAo = M("ApplyWallSpriteAo");
        var propAo = M("ApplyPropRootAo");
        for (var round = 0; round < 40; round++)
        {
            int w = 2 + I(70), h = 2 + I(90);
            var pixels = new byte[w * h * 4];
            for (var i = 0; i < w * h; i++)
            {
                var solid = I(10) < 8;
                pixels[i * 4] = (byte)I(256); pixels[i * 4 + 1] = (byte)I(256); pixels[i * 4 + 2] = (byte)I(256);
                pixels[i * 4 + 3] = (byte)(solid ? I(256) : 0);
            }
            var left = I(2) == 0; var right = I(2) == 0;
            o.WriteLine($"ao {w} {h} {Digest((byte[])wallAo.Invoke(null, [pixels, w, h, left, right])!)} {Digest((byte[])propAo.Invoke(null, [pixels, w, h])!)}");
        }
        var walls = FloorCatalog.TryOpenCoreIff(game, "walls.iff");
        var dynamicWalls = new Dictionary<int, DynamicMaterialEntry>();
        foreach (var entry in WallpaperCatalog.DynamicEntries(game)) dynamicWalls.TryAdd(entry.PatternId, entry);
        var dynamicPatterns = dynamicWalls.Keys.OrderBy(k => k).Take(30).ToArray();
        o.WriteLine($"walls {(walls is null ? "none" : "open")} dynamic {dynamicWalls.Count}");
        {
            var resolve = M("ResolveWallTexture");
            var wallTextures = new List<SceneExporter.Texture>();
            var wallFiles = new Dictionary<string, byte[]>();
            var wallCache = new Dictionary<(ushort Pattern, IffFile? File, ushort SpriteBase, ushort BaseStyle, int Frame, bool Down, int Zoom, bool SealTop), int>();
            var missing = new HashSet<string>(StringComparer.Ordinal);
            for (var round = 0; round < 400; round++)
            {
                var pattern = (ushort)(I(4) == 0 && dynamicPatterns.Length > 0 ? dynamicPatterns[I(dynamicPatterns.Length)] : I(40));
                var style = SceneExporter.WallStyleArt.Base((ushort)(1 + I(21)));
                int frame = I(5), zoom = I(3);
                bool down = I(2) == 0, seal = I(2) == 0;
                var id = (int)resolve.Invoke(null, [walls, game, new Dictionary<ushort, string>(), dynamicWalls, pattern, style, frame, down, zoom, wallTextures, wallFiles, wallCache, missing, seal])!;
                o.WriteLine($"wall {pattern} {style.BaseStyle} {frame} {down} {zoom} {seal} -> {id} {wallTextures.Count}");
            }
            foreach (var m in missing.OrderBy(m => m, StringComparer.Ordinal)) o.WriteLine($"missing {m}");
            foreach (var pair in wallFiles.OrderBy(p => p.Key, StringComparer.Ordinal)) o.WriteLine($"wallfile {pair.Key} {Digest(pair.Value)}");
        }
        var arch = M("ResolveArchitectureDepthTexture");
        var textures = new List<SceneExporter.Texture>();
        var files = new Dictionary<string, byte[]>();
        var cache = new Dictionary<(int Configuration, int Width, int Height), int>();
        for (var round = 0; round < 80; round++)
        {
            int cfg = I(21), w = 2 + I(70), h = 2 + I(70);
            var id = (int)arch.Invoke(null, [cfg, w, h, textures, files, cache])!;
            o.WriteLine($"arch {cfg} {w} {h} {id} {textures.Count}");
        }
        foreach (var pair in files.OrderBy(p => p.Key, StringComparer.Ordinal)) o.WriteLine($"file {pair.Key} {Digest(pair.Value)}");
    }
}
