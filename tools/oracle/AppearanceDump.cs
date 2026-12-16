// Household appearance catalogs, body strings, previews, outfit dialogs and clothes changes. Mirrors appearance_dump.cpp.
using System.Text;
using SimsEngine.Content;
using SimsEngine.Formats;
using SimsEngine.Simulation;
using SimsSimulation;

internal static class AppearanceDump
{
    private static string Hash(byte[] data)
    {
        var hash = 14695981039346656037UL;
        foreach (var b in data) hash = unchecked((hash ^ b) * 1099511628211UL);
        return $"{data.Length}:{hash:x16}";
    }

    private static string Try(Func<string> action)
    {
        try { return action(); }
        catch (ArgumentException) { return "argument-error"; }
        catch (InvalidDataException) { return "data-error"; }
        catch (InvalidOperationException) { return "operation-error"; }
    }

    private static string Parts(PersonCharacter? character) => character is null ? "-"
        : string.Join(";", character.Parts.Select(p => $"{p.Item1}|{p.Item2}")) + "+" + string.Join(";", character.ExtraParts.Select(p => $"{p.Item1}|{p.Item2}"));

    public static void Run(StreamWriter o, string game, string work)
    {
        var library = GlobalLibrary.Open(game);
        var userData = Path.Combine(game, "UserData");
        var registry = ObjectRegistry.Scan(game, Path.Combine(userData, "Characters"));
        var neighborhood = IffFile.Open(Path.Combine(userData, "Neighborhood.iff"));
        var disk = Path.Combine(work, "disk");
        var memory = Path.Combine(work, "memory");
        InMemorySessionAssets.EnableRoot(memory);

        string Preview(string session) => Hash(InMemorySessionAssets.IsInMemoryPath(Path.Combine(session, "cas-preview", "preview.json"))
            ? InMemorySessionAssets.ReadAllBytes(Path.Combine(session, "cas-preview", "preview.json"))
            : File.ReadAllBytes(Path.Combine(session, "cas-preview", "preview.json")));

        foreach (var gender in new[] { "m", "f" })
        foreach (var age in new[] { "adult", "child" })
        foreach (var skin in new[] { "lgt", "med", "drk" })
        {
            var key = $"{gender} {age} {skin}";
            AppearanceCatalog catalog;
            try { catalog = HouseholdAppearance.Catalog(game, registry, gender, age, skin); }
            catch (InvalidOperationException) { o.WriteLine($"{key} no-catalog"); continue; }
            foreach (var c in catalog.Heads) o.WriteLine($"{key} head {c.Id} {c.Texture} {c.BodyType} {c.Replacement}");
            foreach (var c in catalog.Bodies) o.WriteLine($"{key} body {c.Id} {c.Texture} {c.BodyType} {c.Replacement}");

            var heads = new[] { null, "", catalog.Heads[0].Id, catalog.Heads[^1].Id.ToUpperInvariant(), "custom|tex", "plain" };
            var bodies = new[] { null, " ", catalog.Bodies[0].Id, catalog.Bodies[^1].Id, "b001mafat_x|y", "b002fafit.apr,BODY=z" };
            for (var i = 0; i < heads.Length; i++)
                o.WriteLine($"{key} strings{i} {Hash(HouseholdAppearance.BuildCharacterBodyStrings(null, game, registry, age == "child", gender == "f", bodies[i], heads[i], i % 2 == 0 ? skin : " " + skin.ToUpperInvariant() + " "))}");

            var picks = new[] { (0, 0), (catalog.Heads.Length / 2, catalog.Bodies.Length / 2), (catalog.Heads.Length - 1, catalog.Bodies.Length - 1) };
            foreach (var (h, b) in picks)
            foreach (var session in new[] { disk, memory })
            foreach (var portrait in new[] { false, true })
                o.WriteLine($"{key} preview {h} {b} {portrait} " + Try(() =>
                {
                    HouseholdAppearancePreview.Export(session, game, registry, gender, age, skin, catalog.Heads[h].Id, catalog.Bodies[b].Id, portrait);
                    return Preview(session);
                }));
        }

        o.WriteLine("floors " + System.Text.Json.JsonSerializer.Serialize(FloorArtworkChecks.Run(game)));

        var outfits = new SimOutfits(game, registry, 1);
        foreach (var path in Directory.EnumerateFiles(Path.Combine(userData, "Houses"), "House*.iff").OrderBy(p => p, StringComparer.Ordinal))
        {
            var name = Path.GetFileName(path);
            SimulationWorld world;
            try
            {
                world = SavedLotObjectLoader.Load(IffFile.Open(path), registry, library, 1, neighborhood);
                AvatarAnimations.Populate(world, library.Global, game, userData, registry);
            }
            catch (Exception) { o.WriteLine($"{name} load-error"); continue; }
            var control = new SimulationClockControl(1, 1, 1);
            try { for (var t = 0; t < 30; t++) world.AdvanceSimulationTick(control, 0, world.Clock.Ticks); }
            catch (Exception) { o.WriteLine($"{name} tick-error"); }
            var people = world.WalkOrder.OfType<XPerson>().ToArray();

            foreach (var person in people)
            {
                var saved = person.Temporaries[0];
                for (var type = 0; type <= 8; type++)
                {
                    person.Temporaries[0] = (short)type;
                    var kind = type == 8 ? (byte)9 : (byte)6;
                    var dialog = new SimulationDialogRecord("t", person, null, kind, "", "", null, null, null);
                    var line = $"{name} p{person.Id} t{type} " + Try(() =>
                    {
                        var context = outfits.Find(world, dialog);
                        var choices = outfits.Choices(context);
                        var text = new StringBuilder($"{context.Pet} {context.OutfitType} {context.SimType} {context.Skin} {choices.Length} {outfits.StartIndex(context, choices)}");
                        foreach (var c in choices) text.Append($" {c.Appearance}/{c.BodyTexture}/{c.HandTexture}/{c.Value}");
                        if (choices.Length > 0)
                            foreach (var index in new[] { 0, choices.Length - 1 })
                                text.Append(" " + Try(() => { outfits.Preview(disk, context, index); return Preview(disk); }));
                        text.Append($" after {person[PersonData.CurrentOutfit]} {Parts(person.PresentationCharacter)}");
                        return text.ToString();
                    });
                    o.WriteLine(line);
                }
                person.Temporaries[0] = saved;
            }

            var service = new SimAppearanceTransitionService(game, registry);
            var suits = new Dictionary<short, string?>();
            foreach (var person in people)
            {
                var suit = service.ResolveCategorySuit(person, 'f', 15) ?? service.ResolveCategorySuit(person, 's', 9);
                if (suit is null && person.SavedCharacter is { Parts.Count: 5 } c) suit = $"{c.Parts[0].Item1},{c.Parts[0].Item2}X";
                suits[person.Id] = suit;
                o.WriteLine($"{name} p{person.Id} suit {suit}");
            }
            var last = new Dictionary<short, string>();
            try
            {
                for (var t = 0; t < 600; t++)
                {
                    if (t == 0 || t == 450) foreach (var person in people) service.SetAppearanceOverride(person.Id, suits[person.Id], true);
                    if (t == 200) foreach (var person in people) service.SetAppearanceOverride(person.Id, null, true);
                    if (t == 350) foreach (var person in people) service.SetAppearanceOverride(person.Id, suits[person.Id], false);
                    if (t == 400) foreach (var person in people) service.SetAppearanceOverride(person.Id, " ", false);
                    if (t == 460) service.Reset(world);
                    world.AdvanceSimulationTick(control, 0, world.Clock.Ticks);
                    service.Tick(world);
                    foreach (var person in world.WalkOrder.OfType<XPerson>())
                    {
                        var state = $"{service.HasOverride(person)} {Parts(person.PresentationCharacter)} {person.AnimationPlayback?.Clip.Name} {person.NativeOutfitTransitionActive}";
                        if (!last.TryGetValue(person.Id, out var old) || old != state) o.WriteLine($"{name} p{person.Id} @{t} {state}");
                        last[person.Id] = state;
                    }
                }
            }
            catch (Exception) { o.WriteLine($"{name} transition-tick-error"); }
        }
        InMemorySessionAssets.DisableAndClearRoot(memory);
    }
}
