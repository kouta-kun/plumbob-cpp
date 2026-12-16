// Neighborhood map export and edits on a copy of the game's UserData. Mirrors neighborhood_dump.cpp.
using System.Security.Cryptography;
using System.Text;
using SimsEngine.Formats;
using SimsSimulation;

internal static class NeighborhoodDump
{
    private static string Hash(ReadOnlySpan<byte> bytes) => Convert.ToHexString(SHA1.HashData(bytes)).ToLowerInvariant();

    // Imported Sims get random GUIDs, so those are left out of the digests.
    private static void State(StreamWriter o, string profile)
    {
        var user = Path.Combine(profile, "UserData");
        foreach (var path in Directory.EnumerateFiles(user, "*", SearchOption.AllDirectories).Order(StringComparer.Ordinal))
        {
            var name = Path.GetRelativePath(user, path);
            var info = new FileInfo(path);
            if (info.LastWriteTimeUtc < DateTime.UtcNow.AddHours(-1) || name.StartsWith("Strays_")) continue;
            if (!name.EndsWith(".iff", StringComparison.OrdinalIgnoreCase)) { o.WriteLine($"file {name} {Hash(File.ReadAllBytes(path))}"); continue; }
            var iff = IffFile.Open(path);
            var character = name.StartsWith("Characters");
            foreach (var chunk in iff.Chunks)
            {
                var type = chunk.Type.ToString();
                if (type == "rsmp" || (character && type == "OBJD") || type == "Gtab") continue;
                if (name == "Neighborhood.iff" && type == "FAMI" && chunk.Id != 0)
                {
                    var f = Family.Read(iff, chunk);
                    o.WriteLine($"file {name} FAMI {chunk.Id} house {f.HouseNumber} number {f.FamilyNumber} budget {f.Budget} value {f.Value} flags {f.Flags} members {f.Members.Count}");
                }
                else if (name == "Neighborhood.iff" && type == "NBRS")
                {
                    foreach (var n in Neighbors.ReadRecoveringSupportedPrefix(iff, chunk).Entries)
                        o.WriteLine($"file {name} NBRS {n.Slot} {n.NeighborId} {n.RecordVersion} {n.Name} {n.StoredFormat} {(n.PersonData is null ? "-" : string.Join(",", n.PersonData))} rel {string.Join(";", n.Relationships.Select(r => $"{r.Key}:{string.Join(",", r.Value)}"))}");
                }
                else o.WriteLine($"file {name} {type} {chunk.Id} {chunk.Flags} {chunk.Label} {Hash(chunk.Data.Span)}");
            }
        }
    }

    private static void Copy(string from, string to)
    {
        Directory.CreateDirectory(to);
        foreach (var file in Directory.EnumerateFiles(from))
        {
            var target = Path.Combine(to, Path.GetFileName(file));
            File.Copy(file, target);
            File.SetLastWriteTimeUtc(target, DateTime.UtcNow.AddDays(-2));
        }
        foreach (var directory in Directory.EnumerateDirectories(from)) Copy(directory, Path.Combine(to, Path.GetFileName(directory)));
    }

    public static void Run(StreamWriter o, string game, string work)
    {
        work = Path.GetFullPath(work);
        var profile = Path.Combine(work, "profile");
        var session = Path.Combine(work, "session");
        Copy(Path.Combine(game, "UserData"), Path.Combine(profile, "UserData"));
        var import = Path.Combine(profile, "UserData", "Import");
        Directory.CreateDirectory(import);
        var templates = Path.Combine(game, "TemplateFamilyUnleashed");
        File.Copy(Path.Combine(templates, "Hick_10.FAM"), Path.Combine(import, "Tutorial.FAM"));
        foreach (var name in new[] { "Burb_11.FAM", "Charming_13.FAM", "Goth Sr_12.FAM", "Kat_6.FAM" })
            File.Copy(Path.Combine(templates, name), Path.Combine(import, name));

        void Export(int mode, bool render)
        {
            var lines = new StringBuilder();
            try
            {
                NeighborhoodExport.Export(session, mode, profile, gameRoot: game, includeRenderScenes: render);
                o.WriteLine($"export {mode} {render}");
                o.WriteLine(File.ReadAllText(Path.Combine(session, "neighborhood.json")).Replace(work, "$W"));
                foreach (var file in Directory.EnumerateFiles(Path.Combine(session, "neighborhood"), "*", SearchOption.AllDirectories).Order(StringComparer.Ordinal))
                {
                    var name = Path.GetRelativePath(session, file);
                    if (name.Contains("web-scenes") && name.EndsWith(".json")) o.WriteLine($"art {name}");
                    else o.WriteLine($"art {name} {Hash(File.ReadAllBytes(file))}");
                }
                Directory.Delete(Path.Combine(session, "neighborhood"), true);
            }
            catch (Exception error) { o.WriteLine($"export {mode} error {error.Message.Replace(work, "$W")}"); }
        }

        foreach (var mode in new[] { 1, 2, 3, 4, 5, 7 }) Export(mode, false);
        State(o, profile);
        Export(1, true);

        var description = Convert.ToBase64String(Encoding.UTF8.GetBytes("New name")) + ":" + Convert.ToBase64String(Encoding.UTF8.GetBytes("New \"text\"\nhere"));
        var edits = new[]
        {
            "nonsense", "rezone:1:5", "rezone:1:1", "evict:28", "evict:1", "evict:2", "evict:2", "bulldoze:3", "bulldoze:2", "rezone:2:1",
            "rezone:2:0", "description:2:" + description, "movein:2:999", "movein:2:2", "movein:1:1", "import:99", "import:0", "import:0",
            "delete:999", "delete:1", "delete:3", "delete:4", "bulldoze:90", "movein:90:4", "bulldoze:21", "bulldoze:4", "movein:4:5"
        };
        foreach (var edit in edits)
        {
            try
            {
                var result = NeighborhoodEdits.Apply(edit, game, profile);
                o.WriteLine($"edit {edit} {System.Text.Json.JsonSerializer.Serialize(result)}");
            }
            catch (Exception error) { o.WriteLine($"edit {edit} error {error.Message.Replace(work, "$W")}"); }
            State(o, profile);
        }
        Export(1, false);
        for (var house = 1; house < 100; house++)
            o.WriteLine($"bulldozed {house} {NeighborhoodEdits.IsBulldozed(Path.Combine(profile, "UserData"), house, game)}");
    }
}
