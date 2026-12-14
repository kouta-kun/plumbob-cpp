// Lot, character, career and sequence formats. Mirrors DumpLots in sims_dump.cpp.
using System.Text;
using SimsEngine.Formats;

internal static class LotDump
{
    private static string Hex(string? text) => Convert.ToHexString(Encoding.UTF8.GetBytes(text ?? ""));
    private static string F(float value) => BitConverter.SingleToInt32Bits(value).ToString();
    private static string J<T>(IEnumerable<T> values, string separator = ",") => string.Join(separator, values);
    private static string Fs(IEnumerable<float> values) => string.Join(",", values.Select(F));

    private static ulong Digest(ReadOnlySpan<byte> bytes)
    {
        var hash = 14695981039346656037UL;
        foreach (var value in bytes) hash = unchecked((hash ^ value) * 1099511628211UL);
        return hash;
    }

    private static void Guard(StreamWriter output, Action action)
    {
        try { action(); }
        catch (ResourceFormatException error) { output.WriteLine($"format-error {Hex(error.Chunk)} {error.Offset}"); }
        catch (Exception) { output.WriteLine("error"); }
    }

    private static bool Ends(string name, string end) => name.EndsWith(end, StringComparison.OrdinalIgnoreCase);

    public static void Run(StreamWriter output, string root, Func<string, IffFile> openLazy)
    {
        var sources = new List<(string Name, Func<IffFile>? Iff, Func<ReadOnlyMemory<byte>> Bytes)>();
        var files = Directory.EnumerateFiles(root, "*", new EnumerationOptions { RecurseSubdirectories = true })
            .Select(path => Path.GetRelativePath(root, path).Replace('\\', '/'))
            .OrderBy(path => path, StringComparer.Ordinal);
        foreach (var relative in files)
        {
            var path = Path.Combine(root, relative);
            if (Ends(relative, ".far"))
            {
                Guard(output, () =>
                {
                    var archive = FarArchive.Open(path);
                    foreach (var entry in archive.Entries)
                        sources.Add(($"{relative}:{entry.Name}", Ends(entry.Name, ".iff") ? () => archive.ReadIff(entry, relative) : null,
                            () => archive.Read(entry)));
                });
            }
            else
            {
                sources.Add((relative, Ends(relative, ".iff") ? () => openLazy(path) : null, () => File.ReadAllBytes(path)));
            }
        }

        var definitions = new Dictionary<uint, Objd>();
        var curves = new Dictionary<string, Func<ReadOnlyMemory<byte>>>(StringComparer.OrdinalIgnoreCase);
        foreach (var source in sources)
        {
            if (Ends(source.Name, ".cfp")) curves.TryAdd(source.Name[(source.Name.LastIndexOfAny(['/', '\\', ':']) + 1)..], source.Bytes);
            if (source.Iff is null) continue;
            try
            {
                var file = source.Iff();
                foreach (var chunk in file.OfType(ResourceType.Objd))
                {
                    try
                    {
                        var definition = Objd.Read(file, chunk);
                        definitions.TryAdd(definition.Guid, definition);
                    }
                    catch (ResourceFormatException) { }
                }
            }
            catch (Exception) { }
        }
        output.WriteLine($"definitions {definitions.Count} curves {curves.Count}");

        foreach (var source in sources)
        {
            if (source.Iff is not null)
                Guard(output, () => Iff(output, source.Name, source.Iff(), definitions));
            else if (Ends(source.Name, ".cmx") || Ends(source.Name, ".bcf"))
                Guard(output, () => Character(output, source.Name, source.Bytes(), curves));
            else if (Ends(source.Name, ".fsc"))
                Guard(output, () =>
                {
                    var sequence = FscSequence.Read(source.Bytes().ToArray(), source.Name);
                    var text = new StringBuilder($"{Hex(sequence.VersionCode)},{sequence.MasterVolume},{sequence.Priority},{sequence.Min},{sequence.Max},{sequence.Rows},{sequence.Columns},{sequence.Tempo},{sequence.BeatsPerBar},{sequence.SelX},{sequence.SelY},{sequence.QuanX},{sequence.QuanY},{sequence.DiffX},{sequence.DiffY}|{J(sequence.RandomJumpPoints)}");
                    foreach (var n in sequence.Notes)
                        text.Append($";{n.Volume},{n.Rand},{n.LrPan},{n.FbPan},{n.Rand2},{n.Fin},{n.Fout},{n.Delay},{n.Rand3},{n.Loop},{n.Loop2},{n.Quant},{n.Prob},{n.PitchL},{n.PitchR},{n.Fast},{n.GroupId},{n.Stereo},{Hex(n.Filename)}");
                    output.WriteLine($"fsc {Hex(source.Name)} {text}");
                });
        }
    }

    private static void Character(StreamWriter output, string name, ReadOnlyMemory<byte> bytes,
        Dictionary<string, Func<ReadOnlyMemory<byte>>> curves)
    {
        var data = Ends(name, ".cmx") ? CharacterData.ReadText(bytes, name) : CharacterData.ReadBinary(bytes, name);
        static string P(IEnumerable<PropertyPair> pairs) => string.Join("/", pairs.Select(p => $"{Hex(p.Name)}={Hex(p.Value)}"));
        var text = new StringBuilder();
        foreach (var s in data.Skeletons)
        {
            text.Append($"S{Hex(s.Name)}");
            foreach (var b in s.Bones)
                text.Append($";{Hex(b.Name)},{Hex(b.Parent)},{P(b.Properties)},{F(b.Translation.X)},{F(b.Translation.Y)},{F(b.Translation.Z)},{F(b.Rotation.X)},{F(b.Rotation.Y)},{F(b.Rotation.Z)},{F(b.Rotation.W)},{J(b.Integers)},{Fs(b.Floats)},{b.WiggleLengthBits}");
        }
        foreach (var a in data.Appearances)
        {
            text.Append($"A{Hex(a.Name)},{J(a.Integers)}");
            foreach (var b in a.Bindings) text.Append($";{Hex(b.Bone)},{Hex(b.Mesh)},{J(b.Integers)}");
        }
        foreach (var a in data.Animations)
        {
            text.Append($"M{Hex(a.Name)},{Hex(a.CurveName)},{Fs(a.Floats)},{a.Integer},{a.TranslationCount},{a.RotationCount},{a.PlaybackFrameCount}");
            foreach (var m in a.Motions)
                text.Append($";{Hex(m.Name)},{m.FrameCount},{F(m.Float)},{J(m.Integers)},{P(m.Properties)},{J(m.Events.Select(e => $"{e.Time}:{P(e.Properties)}"), "|")}");
        }
        output.WriteLine($"character {Hex(name)} {Digest(Encoding.UTF8.GetBytes(text.ToString())):X16}");
        foreach (var a in data.Animations)
        {
            if (!curves.TryGetValue(a.CurveName + ".cfp", out var read)) continue;
            Guard(output, () =>
            {
                var curve = AnimationCurveFile.Read(read(), a.CurveName, a.TranslationCount, a.RotationCount);
                var values = new StringBuilder($"{Fs(curve.Translations)}|{Fs(curve.Rotations)}");
                output.WriteLine($"curve {Hex(a.CurveName)} {Digest(Encoding.UTF8.GetBytes(values.ToString())):X16}");
            });
        }
    }

    private static void Iff(StreamWriter output, string name, IffFile file, Dictionary<uint, Objd> definitions)
    {
        var careers = file.OfType(ResourceType.Parse("CARR")).Any();
        foreach (var chunk in file.Chunks)
        {
            var type = chunk.Type.ToString();
            if (type == "SIMI")
            {
                Guard(output, () =>
                {
                    var s = SimulationState.Read(file, chunk);
                    var text = $"{s.Version},{s.Swap},{J(s.Globals)},{s.StoredGlobal16},{s.Field0x98},{s.Field0x1A8},{s.Field0x90},{s.Field0xAC},{s.StoredTime},{s.Field0x94},{s.Field0x9C},{s.Field0xA0},{s.Field0xA4}";
                    foreach (var day in s.BudgetDays) text += $";{day.Valid}:{J(day.Values)}";
                    output.WriteLine($"simi {Hex(name)} {Digest(Encoding.UTF8.GetBytes(text)):X16} w{Digest(s.WriteChunkData()):X16}");
                });
            }
            else if (type == "ObjM")
            {
                var tableChunk = file.OfType(ResourceType.Parse("objt")).FirstOrDefault();
                ObjectTypeTable? types = null;
                if (tableChunk is not null) Guard(output, () => types = ObjectTypeTable.Read(file, tableChunk));
                foreach (var probe in new[] { false, true })
                    Guard(output, () => Lot(output, name, file, chunk, types, definitions, probe));
            }
        }
        if (careers) Guard(output, () => Careers(output, name, file));
    }

    private static string State(ObjectState? state)
    {
        if (state is null) return "-";
        var text = new StringBuilder($"{J(state.Values0x108)},{state.Value0x110},{state.Value0x114},{J(state.Attributes)},{J(state.Temps)},{J(state.Data)},{state.StackSize}");
        foreach (var f in state.Stack)
            text.Append($";f{f.StackObject},{f.Tree},{f.Node},{J(f.Parameters)},{J(f.Locals)},{f.Value0x08},{f.CodeOwner}");
        foreach (var r in state.Relationships) text.Append(r is null ? ";r-" : $";r{r.Value0x0C}:{J(r.Values)}");
        text.Append($";{J(state.Slots)};{J(state.Values0x34)};{state.ManagerFlags}");
        if (state.Person is { } p)
        {
            var c = p.Character;
            text.Append($";P{c.Value0xA4},{c.Value0xA0},{J(c.Parts.Select(x => $"{Hex(x.Item1)}={Hex(x.Item2)}"))},{J(c.ExtraParts.Select(x => $"{Hex(x.Item1)}={Hex(x.Item2)}"))},{J(c.Names.Select(Hex))},{c.Value0x190},{Fs(c.Values)}");
            text.Append($";{Fs(p.Values0x78C)};{Fs(p.Values0x7CC)};{J(p.PersonData)};{p.Count0xAF0}");
            foreach (var a in new[] { p.First, p.Second }.Concat(p.Actions))
                text.Append($";a{a.Value0x00},{a.Id},{a.Person},{a.Object0x08},{a.Object0x0C},{a.Value0x10},{J(a.Values0x14)},{a.Value0x1C},{a.Value0x20},{F(a.Value0x24)},{a.Flags}");
            foreach (var o in p.Objects) text.Append($";o{o.Object},{o.Value},{o.Flag}");
            foreach (var v in p.Values) text.Append($";v{v.Value},{F(v.First)},{F(v.Second)}");
        }
        if (state.MultiTile is { } m)
            text.Append($";T{m.Value0x1A0},{m.Value0x1A4},{m.Value0x1A8},{m.Value0x194},{m.Value0x198},{m.Value0x19C},{m.LeadObject},{(m.PortalValues is null ? "" : Fs(m.PortalValues))}");
        return text.ToString();
    }

    private static void Lot(StreamWriter output, string name, IffFile file, IffChunk chunk, ObjectTypeTable? types,
        Dictionary<uint, Objd> definitions, bool probe)
    {
        Func<uint, Objd?> find = guid => definitions.GetValueOrDefault(guid);
        var lot = LotObjects.Read(file, chunk, types, find, probe);
        output.WriteLine($"objm {Hex(name)} {probe} {lot.Version},{lot.FieldCoded},{lot.Object0xA8},{J(lot.ObjectList0x38)},{Hex(lot.Name)},{lot.UnreadBytes},{lot.Objects.Count}");
        foreach (var item in lot.Objects)
        {
            var head = item.Head is null ? "-" : $"{J(item.Head.Values0x108)},{item.Head.Value0x110},{item.Head.Value0x114},{J(item.Head.Attributes)},{J(item.Head.Temps)},{J(item.Head.Data)}";
            output.WriteLine($" o {item.ObjectId},{item.TypeIndex},{item.StateOffset},{item.BlockEnd},{Digest(item.State):X},{Digest(item.StateBytes):X},{Digest(Encoding.UTF8.GetBytes(head)):X},{Digest(Encoding.UTF8.GetBytes(State(item.Decoded))):X},{item.Decoded is null}");
        }
        if (probe || types is null) return;
        var classes = new Dictionary<short, (ObjectClass, bool)>();
        foreach (var entry in types.Entries)
            if (find(entry.Guid) is { } definition && LotObjects.ClassOf(definition) is { } objectClass)
                classes[entry.TypeIndex] = (objectClass, LotObjects.IsPlaceholder(entry.Guid));
        foreach (var swap in new[] { false, true })
            output.WriteLine($" w {Digest(LotObjects.Write(lot, swap, "Mjbo", index => classes[index])):X}");
        output.WriteLine($" m {Digest(LotObjects.WriteManagerFlags(lot.Objects, chunk, lot.Objects.ToDictionary(o => o.ObjectId, o => 5u))):X}");
    }

    private static void Careers(StreamWriter output, string name, IffFile file)
    {
        var catalog = CareerCatalog.Read(file);
        var text = new StringBuilder(J(catalog.CareerTable()));
        foreach (var id in catalog.CareerTable())
        {
            var career = (short)id;
            text.Append($";{Hex(catalog.TrackName(career))}");
            for (short level = -1; level <= 11; level++)
            {
                text.Append($"|{Hex(catalog.JobTitle(career, level))},{Hex(catalog.JobOffer(career, level))},{Hex(catalog.JobString(career, level, 1))}");
                for (short field = 0; field <= 22; field++) text.Append($",{catalog.JobData(career, level, field)}");
                foreach (var female in new[] { false, true })
                {
                    var found = catalog.TryGetCareerUniform(career, level, female, out var mesh, out var skin);
                    text.Append($",{found},{Hex(mesh)},{Hex(skin)}");
                    foreach (var kind in new[] { JobTextKind.Title, JobTextKind.Description, JobTextKind.Offer })
                        foreach (var language in new byte[] { 1, 2 })
                            text.Append($",{Hex(catalog.JobText(career, level, kind, female, language))}");
                }
            }
        }
        for (var grade = -1; grade < 8; grade++) text.Append($";{Hex(catalog.GradeString(grade, 1))}");
        output.WriteLine($"careers {Hex(name)} {Digest(Encoding.UTF8.GetBytes(text.ToString())):X16} {catalog.CareerTable().Count}");
    }
}
