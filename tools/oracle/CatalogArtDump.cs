// Renders every object's icon, dialog preview, product speech icon and wall art and prints digests. Mirrors catalog_art_dump.cpp.
using SimsEngine.Content;
using SimsSimulation;

internal static class CatalogArtDump
{
    private static ulong Bytes(ulong hash, byte[] data)
    {
        foreach (var b in data) hash = unchecked((hash ^ b) * 1099511628211UL);
        return unchecked((hash ^ (ulong)data.Length) * 1099511628211UL);
    }

    public static void Run(StreamWriter o, string game)
    {
        var userData = Path.Combine(game, "UserData");
        var registry = ObjectRegistry.Scan(game, Path.Combine(userData, "Characters"));
        foreach (var entry in registry.Entries)
        {
            var line = $"{entry.Index} {entry.Guid:x8}";
            try
            {
                var icon = ObjectCatalog.RenderedIcon(entry);
                line += icon is null ? " icon -" : $" icon {Bytes(14695981039346656037UL, icon):x16}";
                if (icon is not null)
                {
                    var (w, h, rgba) = BitmapCodec.Read(icon);
                    foreach (var size in new[] { 16, 32, 7 })
                        line += $" fit{size} {Bytes(14695981039346656037UL, ObjectCatalog.FitSpeechImage(w, h, rgba, size).Rgba):x16}";
                }
                var dialog = ObjectCatalog.RenderedDialogPreview(entry);
                line += dialog is null ? " dialog -" : $" dialog {Bytes(14695981039346656037UL, dialog):x16}";
                var speech = ObjectCatalog.GenerateProductSpeechIcon(entry, 16);
                line += speech is null ? " speech -" : $" speech {Bytes(14695981039346656037UL, speech.Value.Rgba):x16}";
                var wall = ObjectCatalog.RenderWallObject(entry);
                line += wall is null ? " wall -" : $" wall {wall.Value.Width}x{wall.Value.Height} {Bytes(14695981039346656037UL, wall.Value.Canvas):x16}";
            }
            catch (Exception e) { line += $" error {e.GetType().Name}"; }
            o.WriteLine(line);
        }
    }
}
