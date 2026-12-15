using SimsEngine.Content;
using SimsEngine.Formats;
using SimsEngine.Simulation;
using SimsSimulation;


// Runs SceneExporter.Export over every house in several views and prints the scene JSON and a digest of every written file.
static class LotSceneDump
{
    static string Digest(byte[] bytes)
    {
        var h = 14695981039346656037UL;
        foreach (var b in bytes) h = (h ^ b) * 1099511628211UL;
        return $"{bytes.Length}:{h:x16}";
    }

    public static void Run(StreamWriter o, string game, string work)
    {
        var library = GlobalLibrary.Open(game);
        var userData = Path.Combine(game, "UserData");
        var registry = ObjectRegistry.Scan(game, Path.Combine(userData, "Characters"));
        var neighborhood = IffFile.Open(Path.Combine(userData, "Neighborhood.iff"));
        foreach (var path in Directory.EnumerateFiles(Path.Combine(userData, "Houses"), "House*.iff").OrderBy(p => p, StringComparer.Ordinal))
        {
            var name = Path.GetFileName(path);
            var house = short.Parse(new string(name.Where(char.IsDigit).ToArray()));
            var lot = IffFile.Open(path);
            SimulationWorld world;
            try { world = SavedLotObjectLoader.Load(lot, registry, library, 1, neighborhood); }
            catch (Exception) { o.WriteLine($"{name} load-error"); continue; }
            var directory = Path.Combine(work, "scene-" + house);
            if (Directory.Exists(directory)) Directory.Delete(directory, true);
            Directory.CreateDirectory(directory);
            var state = new SceneExporter.AnimationState();
            var cases = new (string Label, int View, string Mode, int Camera, (int, int)? Tile, bool Roofs, bool Thumb)[]
            {
                ("down", 1, "down", 0, null, false, false),
                ("down-again", 1, "down", 0, null, false, false),
                ("cutaway", 1, "cutaway", 1, (20, 20), true, false),
                ("up", 2, "up", 2, null, true, false),
                ("walls", 1, "walls", 3, null, true, false),
                ("thumb", 1, "down", 0, null, true, true),
            };
            var revision = 1;
            foreach (var c in cases)
            {
                string result;
                try
                {
                    result = SceneExporter.Export(lot, world, registry, game, directory, house, revision, c.View, c.Mode, c.Camera, c.Tile, c.Roofs,
                        c.Thumb ? null : state, null, null, 2, lotThumbnail: c.Thumb);
                }
                catch (Exception e) { o.WriteLine($"{name} {c.Label} error {e.GetType().Name}"); revision++; continue; }
                o.WriteLine($"{name} {c.Label} {Path.GetFileName(result)}");
                var text = File.ReadAllText(result);
                if (Environment.GetEnvironmentVariable("SIMS_LOTSCENE_FULL") == house.ToString()) o.WriteLine(text);
                else o.WriteLine($"{name} {c.Label} json {Digest(System.Text.Encoding.UTF8.GetBytes(text))}");
                foreach (var f in Directory.EnumerateFiles(directory).OrderBy(p => p, StringComparer.Ordinal))
                    if (!Path.GetFileName(f).StartsWith("scene-")) o.WriteLine($"{name} {c.Label} file {Path.GetFileName(f)} {Digest(File.ReadAllBytes(f))}");
                revision++;
            }
            Directory.Delete(directory, true);
        }
    }
}
