// Every buy and build catalog page, with the names of the pictures they write. Mirrors catalog_pages_dump.cpp.
using System.Text.Json;
using SimsEngine.Content;
using SimsSimulation;

internal static class CatalogPagesDump
{
    public static void Run(StreamWriter o, string game, string session)
    {
        var registry = ObjectRegistry.Scan(game, Path.Combine(game, "UserData", "Characters"));
        void Out(string key, Func<object> page)
        {
            string text;
            try { text = JsonSerializer.Serialize(page()); }
            catch (ArgumentException) { text = "argument-error"; }
            catch (InvalidDataException) { text = "data-error"; }
            o.WriteLine($"{key} {text}");
        }

        Out("objects", () => ObjectCatalog.All(registry, 1));
        Out("walls", () => WallCatalogPage.All(game, 1));
        Out("floors", () => FloorCatalogPage.All(game, 1));
        foreach (CatalogLotType lot in Enum.GetValues<CatalogLotType>())
        {
            Out($"plugin {(int)lot}", () => ObjectCatalog.BuildPluginCatalogObjects(registry, 1, lot, game)
                .Select(p => new object[] { p.Guid, p.Name, p.SourcePath, p.Price, p.CategoryMask, p.RoomMask, p.IsCustomContent }).ToArray());
            var residential = lot == CatalogLotType.Residential;
            // Walk every page on the home lot (so every object is drawn) and the first page elsewhere.
            void Walk(string key, int category, int? room, int? subsort)
            {
                for (var offset = 0; offset < 2000; offset += 64)
                {
                    var page = ObjectCatalog.Page(registry, 1, category, offset, 64, session, room, subsort, game, lot);
                    var json = JsonSerializer.Serialize(page);
                    o.WriteLine($"{key} {offset} {json}");
                    using var document = JsonDocument.Parse(json);
                    if (!residential || room is not null || subsort is not null || offset + 64 >= document.RootElement.GetProperty("total").GetInt32()) break;
                }
            }
            for (var category = 0; category <= 12; category++) Walk($"page {(int)lot} {category}", category, null, null);
            for (var room = 0; room < 8; room++) Walk($"room {(int)lot} {room}", -1 + (residential ? 0 : 0), room, null);
            for (var subsort = 0; subsort < 8; subsort++) Walk($"sub {(int)lot} {subsort}", residential ? 2 : -1, null, subsort);
        }
        Out("bad1", () => ObjectCatalog.Page(registry, 1, -1, 0, 64, session));
        Out("bad2", () => ObjectCatalog.Page(registry, 1, 2, 0, 65, session));
        var hidden = registry.ByGuid.Values.Select(e => e.Guid).OrderBy(g => g).Where((_, i) => i % 3 == 0).ToHashSet();
        Out("hidden", () => ObjectCatalog.Page(registry, 1, 1, 0, 64, session, game: game, hiddenGuids: hidden));
        var guids = registry.ByGuid.Values.Select(e => e.Guid).OrderBy(g => g).Where((_, i) => i % 41 == 0).ToList();
        for (var offset = 0; offset < 128; offset += 64)
            Out($"guids {offset}", () => ObjectCatalog.PageByGuids(registry, 1, guids, offset, 64, session, game));
        for (var offset = 0; offset < 640; offset += 64)
        {
            Out($"wall {offset}", () => WallCatalogPage.Page(game, 1, offset, 64, session));
            Out($"foundation {offset}", () => WallCatalogPage.Page(game, 1, offset, 64, session, foundation: true));
            Out($"floor {offset}", () => FloorCatalogPage.Page(game, 1, offset, 64, session));
        }
        for (var offset = 0; offset < 128; offset += 64)
        {
            Out($"water {offset}", () => FloorCatalogPage.WaterPage(game, registry, 1, offset, 64, session));
            Out($"wallstyle {offset}", () => SpecialBuildCatalogPage.WallStyles(game, registry, 1, offset, 64, session));
            Out($"roof {offset}", () => SpecialBuildCatalogPage.Roofs(game, offset, 64, session));
        }
        foreach (var mode in SpecialBuildCatalogPage.FoundationModes) o.WriteLine($"mode {mode.Name}|{mode.Description}|{mode.Price}");
        foreach (var height in SpecialBuildCatalogPage.FoundationHeights) o.WriteLine($"height {height.Name}|{height.Description}");
        foreach (var file in Directory.EnumerateFiles(session).Select(Path.GetFileName).Order(StringComparer.Ordinal))
            o.WriteLine($"file {file} {new FileInfo(Path.Combine(session, file!)).Length}");
    }
}
