// Panel and dialog pictures. Mirrors panels_dump.cpp.
using System.Reflection;
using System.Text.Json;
using SimsEngine.Content;
using SimsEngine.Formats;
using SimsEngine.Simulation;
using SimsSimulation;

internal static class PanelsDump
{
    public static void Run(StreamWriter o, string game, string work)
    {
        var library = GlobalLibrary.Open(game);
        var userData = Path.Combine(game, "UserData");
        var registry = ObjectRegistry.Scan(game, Path.Combine(userData, "Characters"));
        var neighborhood = IffFile.Open(Path.Combine(userData, "Neighborhood.iff"));
        var images = new PanelImages(work, registry);

        var createSpec = typeof(IffFile).Assembly.GetTypes()
            .Select(t => t.GetMethod("CreateSpecIff", BindingFlags.Static | BindingFlags.NonPublic))
            .First(m => m is not null)!;
        IffFile Spec(string source) => (IffFile)createSpec.Invoke(null, [source])!;
        string J(object? value) => JsonSerializer.Serialize(value);
        string Image(XObject? icon, IffFile? file, ushort id = 0)
        {
            var record = new SimulationDialogRecord("t", null!, icon, 6, "", "", null, null, null) { ImageFile = file, ImageBitmapId = id };
            try { return J(images.DialogImage(record)); }
            catch (Exception) { return "error"; }
        }

        foreach (var entry in registry.Entries.GroupBy(e => e.Guid).Select(g => g.First()))
        {
            var g = entry.Guid;
            o.WriteLine($"{g:X8} p {J(images.Portrait(g))} n {J(images.NeighborPortrait(g))} i {J(images.ItemIcon(g))} {images.ItemName(g, 1)}|{images.ItemDescription(g, 1).Length}");
            o.WriteLine($"{g:X8} thumb {Image(null, Spec($"dialog-spec:guid {(int)g}"))}");
        }
        o.WriteLine($"unknown {images.ItemName(0xFFFFFFF1, 1)} {J(images.Portrait(0xFFFFFFF1u))}");

        foreach (var spec in new[] { "gz 4500", "GZ 0x1194", "gzi 9005", "gzi 107", "gzi 70000", "guid 0", "guid nothing", "job 1", "job 11", "job 40", "job 0", "rel 0", "other 3", "" })
            o.WriteLine($"spec {spec} {Image(null, Spec("dialog-spec:" + spec))}");
        foreach (var person in registry.Entries.Where(e => e.Scan == ObjectScan.People).Take(12))
        {
            var name = Path.GetFileNameWithoutExtension(person.Source.Split('#')[0]);
            o.WriteLine($"neighbor {person.Guid:X8} {Image(null, Spec($"dialog-neighbor:{person.Guid:X8}:{name}"))}");
            o.WriteLine($"neighbor-name {Image(null, Spec($"dialog-neighbor:00000000:{name.ToUpperInvariant()}"))}");
            o.WriteLine($"rel {Image(null, Spec($"dialog-spec:rel 0x{person.Guid:X8}"))}");
        }

        foreach (var file in registry.Entries.Select(e => e.File).Distinct().Take(400))
            foreach (var type in new[] { ResourceType.Spr2, ResourceType.Spr1, ResourceType.Parse("BMP_") })
                foreach (var chunk in file.OfType(type).Take(2))
                    o.WriteLine($"art {type} {chunk.Id} {Image(null, file, chunk.Id)}");

        foreach (var path in Directory.EnumerateFiles(Path.Combine(userData, "Houses"), "House*.iff").OrderBy(p => p, StringComparer.Ordinal))
        {
            var name = Path.GetFileName(path);
            SimulationWorld world;
            try { world = SavedLotObjectLoader.Load(IffFile.Open(path), registry, library, 1, neighborhood); }
            catch (Exception) { o.WriteLine($"{name} load-error"); continue; }
            o.WriteLine($"{name} tutorial {J(images.TutorialIcon(world))}");
            foreach (var item in world.WalkOrder)
            {
                o.WriteLine($"{name} {item.Id} icon {J(images.Icon(world, item))} dialog {Image(item, null)} rel {Image(item, Spec("dialog-spec:rel 0"))}");
                if (item is XPerson person) o.WriteLine($"{name} {item.Id} portrait {J(images.Portrait(world, person))}");
            }
        }

        foreach (var path in Directory.EnumerateFiles(work).OrderBy(p => p, StringComparer.Ordinal))
        {
            var hash = 14695981039346656037UL;
            var data = File.ReadAllBytes(path);
            foreach (var b in data) hash = unchecked((hash ^ b) * 1099511628211UL);
            o.WriteLine($"file {Path.GetFileName(path)} {data.Length}:{hash:x16}");
        }
    }
}
