// Object registry, global library and character search paths. Mirrors DumpContent in sims_dump.cpp.
using System.Text;
using SimsEngine.Content;
using SimsEngine.Formats;

internal static class ContentDump
{
    private static string Hex(string? text) => text is null ? "-" : Convert.ToHexString(Encoding.UTF8.GetBytes(text));

    private static ulong Digest(ReadOnlySpan<byte> bytes)
    {
        var hash = 14695981039346656037UL;
        foreach (var value in bytes) hash = unchecked((hash ^ value) * 1099511628211UL);
        return hash;
    }

    public static void Run(StreamWriter output, string root)
    {
        var registry = ObjectRegistry.Scan(root);
        var library = GlobalLibrary.Open(root);
        var rel = (string? path) => path is null ? "-" : Hex(path.Replace(root, "$"));
        output.WriteLine($"mask {registry.GameEditionMask} entries {registry.Entries.Count} guids {registry.ByGuid.Count} global {rel(library.Folder)}");
        foreach (var (scan, folder) in registry.Folders) output.WriteLine($"folder {scan} {rel(folder)}");
        foreach (var (scan, archive) in registry.Archives) output.WriteLine($"archive {scan} {rel(archive)}");
        foreach (var (source, error) in registry.Unreadable) output.WriteLine($"unreadable {rel(source)}");
        foreach (var issue in registry.TuningIssues) output.WriteLine($"tuning {Hex(issue.Replace(root, "$"))}");
        foreach (var (guid, entry) in registry.ByGuid) output.WriteLine($"guid {guid} {entry.Index}");
        foreach (var entry in registry.Entries)
        {
            var text = new StringBuilder($"e {entry.Index} {entry.Scan} {rel(entry.Source)} {entry.Chunk.Id} {entry.Guid} {Hex(entry.SemiGlobal)} {entry.HasNoMasterInteractionTable}");
            text.Append($" {Hex(entry.CatalogString(0, 1))} {Hex(entry.CatalogString(1, 2))}");
            try { text.Append($" f {string.Join(",", entry.ActionFunctions)}"); }
            catch (ResourceFormatException) { text.Append(" f-"); }
            var master = registry.FindAlternativeType(entry);
            text.Append($" alt {master?.Guid}");
            try
            {
                var scope = library.ScopeOf(entry);
                var table = entry.FindInteractionTable(scope, 1, master);
                var names = new StringBuilder();
                if (table is not null)
                    foreach (var i in table.Interactions)
                        names.Append($";{i.ActionTree},{i.GuardTree},{Hex(i.Name)},{i.AttenuationCode},{BitConverter.SingleToInt32Bits(i.AttenuationValue)},{string.Join("/", i.Motives.Select(m => $"{m.Minimum},{m.Delta},{m.Personality}"))}");
                text.Append($" t {(table is null ? "-" : Digest(Encoding.UTF8.GetBytes(names.ToString())).ToString("X"))}");
                if (scope is not null)
                {
                    var trees = new StringBuilder();
                    foreach (short id in new short[] { 0x100, 0x101, 0x102, 0x1000, 0x1001, 0x1002, 0x2000, 0x2001 })
                    {
                        var tree = scope.Find(id);
                        var constants = scope.Constants((ushort)id, true);
                        trees.Append($";{tree?.Instructions.Count},{(constants is null ? "-" : string.Join("/", constants))}");
                    }
                    trees.Append($";{scope.FindNamedTree("main")},{scope.FindNamedTree("Init")},{scope.ObjectKey},{scope.AnimationTableId}");
                    var bytes = scope.StringTableBytes(0x1000, 301, 1, 1);
                    trees.Append($";{(bytes is null ? "-" : Convert.ToHexString(bytes))}");
                    text.Append($" s {Digest(Encoding.UTF8.GetBytes(trees.ToString())):X}");
                }
            }
            catch (ResourceFormatException) { text.Append(" t!"); }
            output.WriteLine(text.ToString());
        }
        foreach (var (name, error) in library.Missing) output.WriteLine($"missing {Hex(name)}");
        foreach (var (kind, path) in new[] { ("skins", CharacterSearchPath.Skins(root, registry)), ("textures", CharacterSearchPath.Textures(root, registry)),
                     ("animation", CharacterSearchPath.Animation(root, registry)), ("plain", CharacterSearchPath.Skins(root)) })
        {
            output.WriteLine($"{kind} folders {path.Folders.Count} files {path.Files.Count} shadowed {path.Shadowed.Count}");
            foreach (var (folder, sources) in path.Folders) output.WriteLine($" d {Hex(folder)} {string.Join(",", sources.Select(rel))}");
            foreach (var file in path.Files) output.WriteLine($" f {Hex(file.Name)} {Hex(file.Folder)} {rel(file.Source)}");
            foreach (var extension in new[] { ".cmx", ".BCF", ".bmp" })
                output.WriteLine($" x {extension} {string.Join(",", path.OfExtension(extension).Select(f => Hex(f.Name)))}");
            var total = 0UL;
            for (var index = 0; index < path.Files.Count; index += 97) total = unchecked(total * 31 + Digest(path.Files[index].Read().Span));
            output.WriteLine($" r {total:X}");
        }
    }
}
