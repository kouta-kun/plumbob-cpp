// WorldBootstrap.Load on every house, then some ticks. Mirrors bootstrap_dump.cpp.
using SimsEngine.Simulation;
using SimsSimulation;

internal static class BootstrapDump
{
    public static void Run(StreamWriter o, string game)
    {
        var userData = Path.Combine(game, "UserData");
        foreach (var path in Directory.EnumerateFiles(Path.Combine(userData, "Houses"), "House*.iff").OrderBy(p => p, StringComparer.Ordinal))
        {
            var name = Path.GetFileName(path);
            WorldBootstrap boot;
            try { boot = WorldBootstrap.Load(game, path, userDataPath: userData); }
            catch (Exception) { o.WriteLine($"{name} load-error"); continue; }
            var world = boot.World;
            o.WriteLine($"{name} family {boot.ActiveFamilyChunkId} {boot.ActiveFamily?.FamilyNumber} budget {boot.ActiveFamily?.Budget} " +
                        $"selected {world[SimulationGlobal.SelectedPersonID]} simless {world[SimulationGlobal.SimlessBuildMode]} " +
                        $"data {string.Join(",", world.NeighborhoodData)} slot {world.StoredSlotPersonId} upkeep {world.LotUpkeepManagerPresent} " +
                        $"keys {string.Join(",", world.NeighborInteractionManagerTypeKeys)} states {world.StateClasses.Count} " +
                        $"spells {string.Join(",", world.MagicMasterSpellItemIds)}");
            var valuations = new List<string>();
            for (short family = 0; family < 30; family++)
                if (world.TryLookupFamilyValuation!(family, out var house, out var budget, out var value)) valuations.Add($"{family}:{house}:{budget}:{value}");
            o.WriteLine($"{name} valuations {string.Join(" ", valuations)} occupied {string.Join(",", world.OccupiedVacationHousesProvider!().Order())}");
            SimDump.State(o, name + " loaded", world);
            var control = new SimulationClockControl(1, 1, 1);
            try
            {
                for (var t = 1; t <= 600; t++)
                {
                    world.AdvanceSimulationTick(control, 0, world.Clock.Ticks);
                    if (t % 200 == 0) SimDump.State(o, $"{name} t{t}", world);
                }
            }
            catch (Exception) { o.WriteLine($"{name} tick-error"); }
        }
    }
}
