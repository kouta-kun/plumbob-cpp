using SimsEngine.Content;
using SimsEngine.Formats;
using SimsEngine.Simulation;
using SimsSimulation;

// Dumps the animation catalog of a game and the tables Populate fills, with floats as raw bits.
static class AnimDump
{
    static string Bits(float value) => BitConverter.SingleToUInt32Bits(value).ToString("x8");

    static string Vec(System.Numerics.Vector3 v) => $"{Bits(v.X)},{Bits(v.Y)},{Bits(v.Z)}";

    static string Clip(AvatarAnimationClip? clip) => clip is null ? "-" : clip.Name;

    public static void Run(StreamWriter o, string game)
    {
        var library = GlobalLibrary.Open(game);
        var userData = Path.Combine(game, "UserData");
        var registry = ObjectRegistry.Scan(game, Path.Combine(userData, "Characters"));
        var readCatalog = typeof(AvatarAnimations).GetMethod("ReadCatalog",
            System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Static)!;
        var catalog = (Dictionary<string, AvatarAnimationClip>)readCatalog.Invoke(null, [game, registry])!;
        o.WriteLine($"catalog {catalog.Count}");
        foreach (var (name, clip) in catalog.OrderBy(pair => pair.Key, StringComparer.Ordinal))
        {
            var samples = clip.StandardRootMotionSamples;
            var sampleHash = 14695981039346656037UL;
            if (samples is not null)
                foreach (var v in samples)
                    foreach (var f in new[] { v.X, v.Y, v.Z })
                        sampleHash = (sampleHash ^ BitConverter.SingleToUInt32Bits(f)) * 1099511628211UL;
            o.WriteLine($"clip {name} {clip.Name} frames {clip.FrameCount} dist {Bits(clip.StandardDistance)} dur {Bits(clip.DurationMilliseconds)} " +
                        $"offset {Vec(clip.StandardOffset)} samples {(samples is null ? "null" : samples.Count.ToString())} {sampleHash:x16} " +
                        $"m1 {Marker(clip.LocomotionMarkerOne)} m2 {Marker(clip.LocomotionMarkerTwo)}");
            o.WriteLine("  events " + string.Join(" ", clip.Events.Select(e => $"{e.TimeMilliseconds}:{e.Value}")));
            o.WriteLine("  sounds " + (clip.SoundEvents is null ? "null" : string.Join(" ", clip.SoundEvents.Select(s =>
                $"{s.TimeMilliseconds}|{s.PackId}|{s.Resource}|{s.Cue}|{s.Loop}|{s.Stop}|{s.BoneName}"))));
        }
        var (male, female) = AvatarAnimations.FindAdultWalkClips(game, registry);
        o.WriteLine($"walks {Clip(male)} {Clip(female)}");
        var world = new SimulationWorld();
        AvatarAnimations.Populate(world, library.Global, game, userData, registry);
        o.WriteLine($"tables {world.AvatarAnimationTable.Count} {world.CustomWalkAvatarAnimationTable.Count} " +
                    $"{world.StandardWalkFallbackAnimationTable.Count} {world.ObjectAvatarAnimationTable.Count} {world.ReachAvatarAnimationTable.Count}");
        foreach (var (key, clip) in world.AvatarAnimationTable.OrderBy(p => $"{p.Key.Source:D3} {p.Key.Child} {p.Key.Index:D6}", StringComparer.Ordinal))
            o.WriteLine($"avatar {key.Source} {(key.Child ? 1 : 0)} {key.Index} {clip.Name}");
        foreach (var (key, clip) in world.CustomWalkAvatarAnimationTable.OrderBy(p => $"{p.Key.ObjectGuid:D10} {p.Key.Index:D6}", StringComparer.Ordinal))
            o.WriteLine($"custom {key.ObjectGuid} {key.Index} {clip.Name}");
        foreach (var (key, clip) in world.StandardWalkFallbackAnimationTable.OrderBy(p => $"{p.Key.TableId:D5} {p.Key.Index:D6}", StringComparer.Ordinal))
            o.WriteLine($"standard {key.TableId} {key.Index} {clip.Name}");
        foreach (var (key, clip) in world.ObjectAvatarAnimationTable.OrderBy(p => $"{(uint)p.Key.ObjectKey:D10} {p.Key.TableId:D5} {p.Key.Index:D6}", StringComparer.Ordinal))
            o.WriteLine($"object {key.ObjectKey} {key.TableId} {key.Index} {clip.Name}");
        foreach (var (key, clip) in world.ReachAvatarAnimationTable.OrderBy(p => $"{p.Key.Child} {p.Key.Index:D6}", StringComparer.Ordinal))
            o.WriteLine($"reach {(key.Child ? 1 : 0)} {key.Index} {clip.Name}");
    }

    static string Marker(AvatarAnimationMarker? marker) => marker is { } m ? $"{Bits(m.NormalizedTime)}/{m.Bone}" : "null";
}
