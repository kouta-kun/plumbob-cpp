// Loads saved houses into the simulation, ticks them, and prints state digests. Mirrors sim_dump.cpp.
using System.Text;
using SimsEngine.Content;
using SimsEngine.Formats;
using SimsEngine.Simulation;

internal static class SimDump
{
    private static ulong Fnv(ulong hash, ulong value)
    {
        for (var i = 0; i < 8; i++) hash = unchecked((hash ^ ((value >> (8 * i)) & 0xFF)) * 1099511628211UL);
        return hash;
    }

    private static ulong Shorts(IEnumerable<short> values)
    {
        var hash = 14695981039346656037UL;
        foreach (var value in values) hash = Fnv(hash, unchecked((ushort)value));
        return hash;
    }

    private static ulong Floats(IEnumerable<float> values)
    {
        var hash = 14695981039346656037UL;
        foreach (var value in values) hash = Fnv(hash, unchecked((uint)BitConverter.SingleToInt32Bits(value)));
        return hash;
    }

    private static ulong Text(string value)
    {
        var hash = 14695981039346656037UL;
        foreach (var b in Encoding.UTF8.GetBytes(value)) hash = unchecked((hash ^ b) * 1099511628211UL);
        return hash;
    }

    internal static void State(StreamWriter o, string stage, SimulationWorld world)
    {
        var all = 14695981039346656037UL;
        var lines = new List<string>();
        foreach (var item in world.WalkOrder)
        {
            var line = $"o {item.Id} {item.TypeRecord?.Key ?? 0} {item.Position.X} {item.Position.Y} {item.Position.Height} " +
                       $"{item[ObjectData.Direction]} {item[ObjectData.Hidden]} {Shorts(item.Attributes):x} {Shorts(item.Data):x} {Shorts(item.Temporaries):x}";
            if (item is XPerson person)
                line += $" p {Shorts(person.PersonData):x} {Floats(person.Motives):x}";
            if (Environment.GetEnvironmentVariable("SIM_FULL") == "1")
                line += $" | A {string.Join(",", item.Attributes)} | D {string.Join(",", item.Data)} | T {string.Join(",", item.Temporaries)}" +
                        (item is XPerson full ? $" | P {string.Join(",", full.PersonData)} | M {string.Join(",", full.Motives.Select(m => BitConverter.SingleToInt32Bits(m)))}" : "");
            lines.Add(line);
            all = Fnv(all, Text(line));
        }
        var errors = 14695981039346656037UL;
        foreach (var error in world.ThreadErrors) errors = Fnv(Fnv(errors, unchecked((ushort)error.ObjectId)), Text(error.Message));
        o.WriteLine($"{stage} objects {world.WalkOrder.Count} all {all:x} globals {Shorts(world.Globals):x} " +
                    $"clock {world.Clock.Ticks} {world.Clock.Hour} {world.Clock.Minute} {world.Clock.Second} " +
                    $"random {world.RandomState} {world.ObjectManagerRandomState} errors {world.ThreadErrors.Count} {errors:x}");
        foreach (var line in lines) o.WriteLine($"{stage} {line}");
    }

    private static void Probe(StreamWriter o, SimulationWorld world)
    {
        if (Environment.GetEnvironmentVariable("SIM_PROBE") is { Length: > 0 } probe && world.ObjectById(short.Parse(probe)) is XPerson who)
                foreach (var item in world.WalkOrder.ToArray())
                {
                    if (item.Id == who.Id || item.Position.Height != who.Position.Height) continue;
                    var tree = SimulationWorld.FunctionTreeId(item, 5);
                    string result = "-";
                    if (item.TypeRecord?.ObjectType != 2 && tree != 0 && item.TypeRecord?.BehaviorScope is { } scope)
                        result = TreeRunner.RunWithParameters(world, item, scope, tree, who.StackObjectKey, []).ToString();
                    o.WriteLine($"probe {item.Id} {item.TypeRecord?.Key} type {item.TypeRecord?.ObjectType} pen {item[ObjectData.RoutePenalty]} flags {item[ObjectData.Flags]} tree {tree} {result}");
                }
    }

    public static void Run(StreamWriter o, string game)
    {
        var library = GlobalLibrary.Open(game);
        var userData = Path.Combine(game, "UserData");
        var registry = ObjectRegistry.Scan(game, Path.Combine(userData, "Characters"));
        var neighborhood = IffFile.Open(Path.Combine(userData, "Neighborhood.iff"));
        var houses = Directory.EnumerateFiles(Path.Combine(userData, "Houses"), "House*.iff")
            .OrderBy(path => path, StringComparer.Ordinal);
        foreach (var path in houses)
        {
            var name = Path.GetFileName(path);
            if (Environment.GetEnvironmentVariable("SIM_HOUSE") is { Length: > 0 } only && name != only) continue;
            SimulationWorld world;
            try
            {
                world = SavedLotObjectLoader.Load(IffFile.Open(path), registry, library, 1, neighborhood);
            }
            catch (Exception)
            {
                o.WriteLine($"{name} load-error");
                continue;
            }
            if (Environment.GetEnvironmentVariable("SIM_TRACE") is { Length: > 0 }) world.CaptureExecutionTrace = true;
            if (Environment.GetEnvironmentVariable("SIM_TRACE") is { Length: > 0 })
            {
                foreach (var (level, map) in world.LotRoomMaps)
                {
                    int walls = 0; ulong h = 14695981039346656037UL;
                    for (var y = 0; y < map.Height; y++)
                        for (var x = 0; x < map.Width; x++)
                            if (map.ExpandedWallAt(x, y) is { } w) { walls++; h = Fnv(h, w.UInt32At(0)); h = Fnv(h, (ulong)(y * 1000 + x)); }
                    o.WriteLine($"map {level} {map.Width}x{map.Height} walls {walls} {h:x} foundation {world.LotFoundation?.Any}");
                }
            }
            State(o, $"{name} t0", world);
            var control = new SimulationClockControl(1, 1, 1);
            var done = 0;
            var ticks = int.TryParse(Environment.GetEnvironmentVariable("SIM_TICKS"), out var parsedTicks) ? parsedTicks : 200;
            foreach (var target in new[] { 30, ticks })
            {
                try
                {
                    for (; done < target; done++)
                    {
                        if (done == 29) Probe(o, world);
                        world.AdvanceSimulationTick(control, 0, world.Clock.Ticks);
                        if (Environment.GetEnvironmentVariable("SIM_TRACE") is { Length: > 0 } id &&
                            world.ObjectById(short.Parse(id)) is XPerson traced)
                            o.WriteLine($"trace {done} {traced.Position.X} {traced.Position.Y} {traced.Position.Height} " +
                                        $"{string.Join(",", traced.PersonData.Take(70))} {string.Join(",", traced.Temporaries)}");
                    }
                }
                catch (Exception)
                {
                    o.WriteLine($"{name} tick-error {done}");
                    break;
                }
                State(o, $"{name} t{target}", world);
                if (Environment.GetEnvironmentVariable("SIM_TRACE") is { Length: > 0 } actor)
                    foreach (var search in world.RouteSearchTrace.Where(r => r.ActorId == short.Parse(actor)))
                        o.WriteLine($"search {search.StartTile} {search.EndTile} {search.VisitedTiles} {search.RejectedPlacements} {search.RejectedEdges} {search.VisitedRooms}");
                if (Environment.GetEnvironmentVariable("SIM_TRACE") is { Length: > 0 } actor2)
                    foreach (var route in world.NativeRouteTrace.Where(r => r.ActorId == short.Parse(actor2)))
                        o.WriteLine($"route {route.AnchorId} {route.Destination.X} {route.Destination.Y} {route.Destination.Height} {route.Phase} {route.Failure}");
            }
        }
    }
}
