// The profile folders ProfileBootstrap builds from the installation. Mirrors profiles_dump.cpp.
using System.Text.Json;
using SimsSimulation;

internal static class ProfilesDump
{
    public static void Run(StreamWriter o, string game, string work)
    {
        void Tree(string label, string root)
        {
            o.WriteLine($"--- {label}");
            foreach (var path in Directory.EnumerateFileSystemEntries(root, "*", new EnumerationOptions { RecurseSubdirectories = true, AttributesToSkip = 0 })
                         .OrderBy(p => p, StringComparer.Ordinal))
            {
                var relative = Path.GetRelativePath(root, path);
                if (Directory.Exists(path)) { o.WriteLine($"d {relative}"); continue; }
                var data = File.ReadAllBytes(path);
                var hash = 14695981039346656037UL;
                foreach (var b in data) hash = unchecked((hash ^ b) * 1099511628211UL);
                o.WriteLine($"f {relative} {data.Length}:{hash:x16}");
            }
        }

        var profile = Path.Combine(work, "profile");
        o.WriteLine($"neighborhood2 {ProfileBootstrap.EnsureNeighborhoodImported(game, profile, 2)}");
        o.WriteLine($"import {ProfileBootstrap.EnsureImported(game, profile)}");
        o.WriteLine($"again {ProfileBootstrap.EnsureImported(game, profile)}");
        o.WriteLine($"missing {ProfileBootstrap.EnsureNeighborhoodImported(game, profile, 98)}");
        Tree("imported", profile);

        var fresh = Path.Combine(work, "fresh");
        ProfileBootstrap.CreateFreshProfile(game, fresh);
        Tree("fresh", fresh);
        Directory.CreateDirectory(Path.Combine(fresh, "Saves"));
        foreach (var name in new[] { "slot.json", "neighborhood3-slot.json", "neighborhood12-slot.json" })
            File.WriteAllText(Path.Combine(fresh, "Saves", name), name);
        File.WriteAllText(Path.Combine(fresh, "UserData", "Town.json"), "town");
        ProfileBootstrap.ResetNeighborhoodToFactory(game, fresh, 1);
        ProfileBootstrap.ResetNeighborhoodToFactory(game, fresh, 3);
        ProfileBootstrap.ResetNeighborhoodToFactory(game, fresh, 2, true);
        Tree("reset", fresh);

        var clone = Path.Combine(work, "clone");
        ProfileBootstrap.CloneDirectoryContents(fresh, clone, name => name != "Saves");
        Tree("clone", clone);

        o.WriteLine(JsonSerializer.Serialize(ProfileBootstrap.ImportOriginalUserData(game, work, profile, "copied")));
        Tree("original", Path.Combine(work, "runtime"));
        foreach (var id in new[] { "copied", "../escape", "", "a b" })
        {
            try { ProfileBootstrap.ImportOriginalUserData(game, work, profile, id); o.WriteLine($"{id} imported"); }
            catch (IOException) { o.WriteLine($"{id} io-error"); }
            catch (ArgumentException) { o.WriteLine($"{id} argument-error"); }
        }
        ProfileBootstrap.DeleteProfileDirectory(clone);
        o.WriteLine($"deleted {!Directory.Exists(clone)}");
    }
}
