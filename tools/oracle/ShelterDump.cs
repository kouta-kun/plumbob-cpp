using System.Reflection;
using SimsEngine.Content;
using SimsEngine.Formats;
using SimsEngine.Simulation;
using System.Numerics;
using SimsNative.Plugins;
using SimsSimulation;

// Shelter cache, roof footprint queries, lot material maps and PackVertices, per saved house.
// Records what the sprite-modifier hook is given and answers for every second part.
sealed class RecordingModifier(StreamWriter o, string name) : IPluginObjectSpriteModifier
{
    static ulong Fnv(ulong h, ulong v) => (h ^ v) * 1099511628211UL;
    static string Digest(byte[]? bytes)
    {
        if (bytes is null) return "null";
        var h = 14695981039346656037UL;
        foreach (var b in bytes) h = Fnv(h, b);
        return $"{bytes.Length}:{h:x16}";
    }
    public int SpriteVariant => 3;
    public bool SelectsObject(PluginObjectSpriteMember c) => c.Guid % 2 == 0;
    public IReadOnlyList<PluginObjectSpriteOverride?>? TransformObjectGroup(int cameraOrientation,
        IReadOnlyList<PluginObjectSpriteMember> members, IReadOnlyList<PluginObjectSpritePart> parts)
    {
        o.WriteLine($"{name} group cam {cameraOrientation} members {members.Count} parts {parts.Count}");
        foreach (var m in members)
            o.WriteLine($"{name}  member {m.ObjectId} {m.LeadObjectId} {m.Guid} {m.Name} {m.IsBuildFoliage} {m.Outside} {m.Sheltered} " +
                        $"{BitConverter.SingleToUInt32Bits(m.Origin.X):x8} {BitConverter.SingleToUInt32Bits(m.Origin.Y):x8} " +
                        $"{BitConverter.SingleToUInt32Bits(m.Origin.Z):x8} {m.Direction} {m.Graphic}");
        var result = new List<PluginObjectSpriteOverride?>();
        for (var i = 0; i < parts.Count; i++)
        {
            var p = parts[i];
            o.WriteLine($"{name}  part {p.MemberIndex} {p.SpriteIndex} {p.NearX} {p.NearY} {p.NearW} {p.NearH} {p.Flip} " +
                        $"{BitConverter.SingleToUInt32Bits(p.DepthNear):x8} {BitConverter.SingleToUInt32Bits(p.DepthFar):x8} " +
                        $"{Digest(p.NearRgba)} {Digest(p.NearDepth)} {p.MedW} {p.MedH} {p.FarW} {p.FarH} {p.HasNear} {p.HasFar}");
            result.Add(i % 2 == 0 ? new PluginObjectSpriteOverride([(byte)i, 1, 2, 3], null, null, null, null, null) : null);
        }
        return result;
    }
}

static class ShelterDump
{
    static ulong Fnv(ulong h, ulong v) => (h ^ v) * 1099511628211UL;

    public static void Run(StreamWriter o, string game)
    {
        var library = GlobalLibrary.Open(game);
        var userData = Path.Combine(game, "UserData");
        var registry = ObjectRegistry.Scan(game, Path.Combine(userData, "Characters"));
        var neighborhood = IffFile.Open(Path.Combine(userData, "Neighborhood.iff"));
        var getCache = typeof(SceneExporter).GetMethod("GetShelterCache", BindingFlags.NonPublic | BindingFlags.Static)!;
        var footprint = typeof(SceneExporter).GetMethod("IsRoofFootprintAt", BindingFlags.NonPublic | BindingFlags.Static)!;
        var fingerprint = typeof(SceneExporter).GetMethod("ArchitectureFingerprint", BindingFlags.NonPublic | BindingFlags.Static)!;
        var hash = typeof(SceneExporter).GetMethod("HashLotArchitecture", BindingFlags.NonPublic | BindingFlags.Static)!;
        var pack = typeof(SceneExporter).GetMethod("PackVertices", BindingFlags.NonPublic | BindingFlags.Static)!;
        foreach (var path in Directory.EnumerateFiles(Path.Combine(userData, "Houses"), "House*.iff").OrderBy(p => p, StringComparer.Ordinal))
        {
            var name = Path.GetFileName(path);
            var lot = IffFile.Open(path);
            SimulationWorld world;
            try { world = SavedLotObjectLoader.Load(lot, registry, library, 1, neighborhood); }
            catch (Exception) { o.WriteLine($"{name} load-error"); continue; }
            o.WriteLine($"{name} hash {(ulong)hash.Invoke(null, [lot])!:x16} fp {(ulong)fingerprint.Invoke(null, [lot, world])!:x16}");
            var stories = SceneExporter.Stories(lot, world);
            var digest = 14695981039346656037UL;
            var count = 0;
            for (var level = 0; level <= stories + 1; level++)
                for (var y = 0; y < 64 * 16; y += 5)
                    for (var x = 0; x < 64 * 16; x += 7)
                    {
                        var sheltered = SceneExporter.IsShelteredAt(lot, world, 64, new ObjectPosition(x, y, level));
                        digest = Fnv(digest, sheltered ? 1UL : 0UL);
                        if (sheltered) count++;
                    }
            o.WriteLine($"{name} stories {stories} sheltered {count} {digest:x16}");
            var cache = getCache.Invoke(null, [lot, world])!;
            var foot = 14695981039346656037UL;
            var footCount = 0;
            for (var level = 0; level <= stories + 1; level++)
                for (var y = 0; y < 64 * 4; y += 1)
                    for (var x = 0; x < 64 * 4; x += 1)
                    {
                        var hit = (bool)footprint.Invoke(null, [cache, level, x / 4f + 0.125f, y / 4f + 0.125f])!;
                        foot = Fnv(foot, hit ? 1UL : 0UL);
                        if (hit) footCount++;
                    }
            o.WriteLine($"{name} footprint {footCount} {foot:x16}");
            var buildOverrides = typeof(SceneExporter).GetMethod("BuildPluginSpriteOverrides", BindingFlags.NonPublic | BindingFlags.Static | BindingFlags.Public)!;
            for (var orientation = 0; orientation < 4; orientation++)
            {
                var overrides = (Dictionary<(short ObjectId, int SpriteIndex), PluginObjectSpriteOverride>?)buildOverrides.Invoke(null,
                    [lot, world, registry, new LotCamera(orientation, 64, 64), 64, new RecordingModifier(o, $"{name} mod{orientation}"),
                     (Func<XObject, Vector3>)(obj => new Vector3(obj.Position.X / 16f, obj.Position.Y / 16f, obj.Position.Height * 0.25f)),
                     (Func<XObject?, bool>)(_ => false)]);
                o.WriteLine($"{name} overrides {orientation} " + (overrides is null ? "null" : string.Join(",", overrides.Select(p => $"{p.Key.ObjectId}/{p.Key.SpriteIndex}={p.Value.MediumRgba[0]}"))));
            }
            foreach (var type in new[] { "FLRm", "WALm" })
            {
                var chunkType = ResourceType.Parse(type);
                var map = SceneExporter.ReadLotMaterialMap(lot, chunkType);
                o.WriteLine($"{name} {type} {map.Count} " + string.Join(",", map.Select(p => $"{p.Key}={p.Value}")));
                var rewritten = SceneExporter.WriteLotMaterialMap(lot, chunkType, type == "FLRm" ? "mRLF" : "mLAW", map);
                var chunk = rewritten.Find(chunkType, 1);
                var bytes = chunk is null ? null : chunk.Data.ToArray();
                var d = 14695981039346656037UL;
                if (bytes is not null) foreach (var b in bytes) d = Fnv(d, b);
                o.WriteLine($"{name} {type} rewritten {(bytes is null ? -1 : bytes.Length)} {d:x16}");
                var back = SceneExporter.ReadLotMaterialMap(rewritten, chunkType);
                o.WriteLine($"{name} {type} roundtrip {back.Count} " + string.Join(",", back.OrderBy(p => p.Key).Select(p => $"{p.Key}={p.Value}")));
            }
        }
        var vertices = new SceneExporter.Vertex[5];
        for (var i = 0; i < vertices.Length; i++) vertices[i] = new SceneExporter.Vertex(i * 1.5f, i * -2.25f, i / 3f, i * 0.1f, 1 - i * 0.1f, 0, 1, 0);
        var packed = (byte[])pack.Invoke(null, [vertices, 0.375f, -4.5f])!;
        var ph = 14695981039346656037UL;
        foreach (var b in packed) ph = Fnv(ph, b);
        o.WriteLine($"pack {packed.Length} {ph:x16}");
    }
}
