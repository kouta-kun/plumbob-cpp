// The C# half of the differential check: prints what the C# engine parses from a game folder.
// sims_dump.cpp prints the same from the C++ port; compare.sh diffs them.
using System.Text;
using System.Reflection;
using SimsEngine.Formats;
using TypeAttributes = SimsEngine.Formats.TypeAttributes;

// Internal to the engine, so reached by reflection.
var openLazy = typeof(IffFile).GetMethod("OpenLazyReadOnly", BindingFlags.NonPublic | BindingFlags.Static)!
    .CreateDelegate<Func<string, IffFile>>();

var output = new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { NewLine = "\n" };

if (args[0] == "text") DumpText(output);
else if (args[0] == "sound") SoundDump.Run(output, args[1], args[2], args[3]);
else if (args[0] == "roofs") WorldDump.Coverage(output, args[1]);
else if (args[0] == "world") WorldDump.Run(output, args[1]);
else if (args[0] == "leaf") LeafDump.Run(output);
else if (args[0] == "sort") MiscDump.Sort(output);
else if (args[0] == "roofs-images") RoofDump.Run(output);
else if (args[0] == "foundations") FoundationDump.Run(output);
else if (args[0] == "cutaway") CutawayDump.Run(output, args[1]);
else if (args[0] == "spriteparts") SpritePartsDump.Run(output, args[1]);
else if (args[0] == "voxel") VoxelDump.Run(output, args[1]);
else if (args[0] == "lotscene") LotSceneDump.Run(output, args[1], args[2]);
else if (args[0] == "shelter") ShelterDump.Run(output, args[1]);
else if (args[0] == "scene") SceneDump.Run(output);
else if (args[0] == "anim") AnimDump.Run(output, args[1]);
else if (args[0] == "avatar") AvatarDump.Run(output, args[1]);
else if (args[0] == "audio") AudioDump.Run(output, args[1], args[2], args[3]);
else if (args[0] == "profiles") ProfilesDump.Run(output, args[1], args[2]);
else if (args[0] == "bootstrap") BootstrapDump.Run(output, args[1]);
else if (args[0] == "neighborhood") NeighborhoodDump.Run(output, args[1], args[2]);
else if (args[0] == "panels") PanelsDump.Run(output, args[1], args[2]);
else if (args[0] == "appearance") AppearanceDump.Run(output, args[1], args[2]);
else if (args[0] == "catalogpages") CatalogPagesDump.Run(output, args[1], args[2]);
else if (args[0] == "catalogart") CatalogArtDump.Run(output, args[1]);
else if (args[0] == "sim") SimDump.Run(output, args[1]);
else if (args[0] == "content") ContentDump.Run(output, args[1]);
else if (args[0] == "lots") LotDump.Run(output, args[1], openLazy);
else DumpGame(output, args[1], openLazy);
output.Flush();

static string Hex(string text) => Convert.ToHexString(Encoding.UTF8.GetBytes(text));

static void DumpText(StreamWriter output)
{
    // The same generator in both programs.
    ulong state = 0x2545F4914F6CDD1D;
    int Next(int bound)
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return (int)(state % (ulong)bound);
    }

    foreach (var language in new byte[] { 1, 12, 13, 15, 16, 17, 18, 19, 20 })
    {
        var encoding = ResourceReader.EncodingForLanguage(language);
        for (var round = 0; round < 20000; round++)
        {
            var bytes = new byte[Next(12)];
            for (var i = 0; i < bytes.Length; i++) bytes[i] = (byte)Next(256);
            output.WriteLine($"d {language} {Convert.ToHexString(bytes)} {Hex(encoding.GetString(bytes))}");
        }
        for (var code = 0; code <= 0xFFFF; code++)
        {
            if (code is >= 0xD800 and <= 0xDFFF) continue;
            output.WriteLine($"e {language} {code:X} {Convert.ToHexString(encoding.GetBytes(new string((char)code, 1)))}");
        }
        output.WriteLine($"astral {language} {Convert.ToHexString(encoding.GetBytes("a\U0001F600b"))}");
    }
    for (var round = 0; round < 50000; round++)
    {
        var bytes = new byte[Next(10)];
        for (var i = 0; i < bytes.Length; i++) bytes[i] = (byte)(Next(2) == 0 ? Next(256) : 0x80 + Next(128));
        output.WriteLine($"u {Convert.ToHexString(bytes)} {Hex(Encoding.UTF8.GetString(bytes))}");
    }
    output.WriteLine($"l1 {Convert.ToHexString(Encoding.Latin1.GetBytes("aÿĀ\U0001F600b"))}");
}

static void DumpGame(StreamWriter output, string root, Func<string, IffFile> openLazy)
{
    var files = Directory.EnumerateFiles(root, "*", new EnumerationOptions { RecurseSubdirectories = true })
        .Where(path => new[] { ".iff", ".far", ".skn", ".bmf" }.Any(end => path.EndsWith(end, StringComparison.OrdinalIgnoreCase)))
        .Select(path => Path.GetRelativePath(root, path).Replace('\\', '/'))
        .OrderBy(path => path, StringComparer.Ordinal);
    foreach (var relative in files)
    {
        output.WriteLine($"file {Hex(relative)}");
        var path = Path.Combine(root, relative);
        Guard(output, () =>
        {
            if (relative.EndsWith(".iff", StringComparison.OrdinalIgnoreCase))
            {
                DumpIff(output, openLazy(path), relative);
                return;
            }
            if (!relative.EndsWith(".far", StringComparison.OrdinalIgnoreCase))
            {
                DumpMesh(output, File.ReadAllBytes(path), relative);
                return;
            }
            var archive = FarArchive.Open(path);
            foreach (var entry in archive.Entries)
            {
                output.WriteLine($"entry {Hex(entry.Name)} {entry.Offset} {entry.Size} {Digest(archive.Read(entry).Span):X16}");
                if (entry.Name.EndsWith(".iff", StringComparison.OrdinalIgnoreCase))
                    Guard(output, () => DumpIff(output, archive.ReadIff(entry, relative), relative));
                else if (entry.Name.EndsWith(".skn", StringComparison.OrdinalIgnoreCase) || entry.Name.EndsWith(".bmf", StringComparison.OrdinalIgnoreCase))
                    Guard(output, () => DumpMesh(output, archive.Read(entry), entry.Name));
            }
        });
    }
}

static string F(float value) => BitConverter.SingleToInt32Bits(value).ToString();

static void DumpMesh(StreamWriter output, ReadOnlyMemory<byte> bytes, string name)
{
    var mesh = name.EndsWith(".skn", StringComparison.OrdinalIgnoreCase) ? Mesh.ReadText(bytes, name) : Mesh.ReadBinary(bytes, name);
    var text = new StringBuilder($"{Hex(mesh.Name)},{Hex(mesh.Texture)},{string.Join(",", mesh.Bones.Select(Hex))}");
    foreach (var f in mesh.Faces) text.Append($";{f.A},{f.B},{f.C}");
    foreach (var b in mesh.Bindings) text.Append($";{b.Bone},{b.FirstVertex},{b.VertexCount},{b.FirstBlend},{b.BlendCount}");
    foreach (var c in mesh.TextureCoordinates) text.Append($";{F(c.X)},{F(c.Y)}");
    foreach (var b in mesh.Blends) text.Append($";{b.Vertex},{b.Weight}");
    foreach (var v in mesh.Vertices) text.Append($";{F(v.Position.X)},{F(v.Position.Y)},{F(v.Position.Z)},{F(v.Normal.X)},{F(v.Normal.Y)},{F(v.Normal.Z)}");
    output.WriteLine($"mesh {Digest(Encoding.UTF8.GetBytes(text.ToString())):X16}");
}

static void Guard(StreamWriter output, Action action)
{
    try { action(); }
    catch (ResourceFormatException error) { output.WriteLine($"format-error {Hex(error.Chunk ?? "")} {error.Offset}"); }
    catch (Exception) { output.WriteLine("error"); }
}

static ulong Digest(ReadOnlySpan<byte> bytes)
{
    var hash = 14695981039346656037UL;
    foreach (var value in bytes) hash = unchecked((hash ^ value) * 1099511628211UL);
    return hash;
}

static void DumpIff(StreamWriter output, IffFile file, string source)
{
    foreach (var chunk in file.Chunks)
    {
        var type = chunk.Type.ToString();
        output.WriteLine($"chunk {Hex(type)} {chunk.Id} {chunk.Flags} {Hex(chunk.Label)} {chunk.Offset} {chunk.Data.Length} {Digest(chunk.Data.Span):X16}");
        Guard(output, () =>
        {
            var text = new StringBuilder();
            switch (type)
            {
                case "PALT":
                    var palette = Palette.Read(file, chunk);
                    text.Append($"v{palette.Version}");
                    foreach (var color in palette.Colors) text.Append($",{color.Red}.{color.Green}.{color.Blue}");
                    break;
                case "SPR#":
                    var sprite = Sprite.Read(file, chunk);
                    text.Append($"v{sprite.Version} {sprite.BigEndian} {sprite.PaletteId} {sprite.Sets}");
                    foreach (var frame in sprite.Frames)
                        text.Append($";{frame.BoundsLeft},{frame.BoundsTop},{frame.Width},{frame.Height},{frame.WritesOutside},{Digest(frame.Indices):X},{Digest(Array.ConvertAll(frame.Opaque, o => o ? (byte)1 : (byte)0)):X}");
                    break;
                case "SPR2":
                    var depth = DepthSprite.Read(file, chunk);
                    text.Append($"v{depth.Version} {depth.PaletteId}");
                    foreach (var frame in depth.Frames)
                        text.Append($";{frame.Width},{frame.Height},{frame.Flags},{frame.PaletteId},{frame.TransparentIndex},{frame.X},{frame.Y},{frame.WritesOutside},{Digest(frame.Indices):X},{Digest(frame.Depth):X},{Digest(frame.Alpha):X}");
                    break;
                case "DGRP":
                    var group = DrawGroup.Read(file, chunk);
                    text.Append($"v{group.Version} {group.DroppedSprites}");
                    foreach (var image in group.Images)
                    {
                        text.Append($";{image.Direction},{image.Zoom}");
                        foreach (var s in image.Sprites)
                            text.Append($"/{s.SpriteId},{s.Frame},{s.X},{s.Y},{s.Flags},{BitConverter.SingleToInt32Bits(s.Offset1)},{BitConverter.SingleToInt32Bits(s.Offset2)},{BitConverter.SingleToInt32Bits(s.Offset3)}");
                    }
                    break;
                case "STR#" or "CTSS" or "TTAs" or "CATS" or "FAMs":
                    var table = StringTable.Read(file, chunk);
                    text.Append($"f{table.Format} {table.Truncated}");
                    foreach (var e in table.Entries) text.Append($";{e.Language},{Hex(e.Value)},{Hex(e.Comment)}");
                    for (byte language = 1; language <= 20; language++)
                        text.Append($"|{string.Join(",", table.ForLanguage(language).Select(Hex))}");
                    text.Append($" w{Digest(table.WriteLanguageValues(table.ForLanguage(1), 1)):X}");
                    break;
                case "rsmp":
                    foreach (var g in ResourceMap.Read(chunk))
                    {
                        text.Append($";{g.Type}");
                        foreach (var e in g.Entries) text.Append($"/{e.Id},{e.Flags},{e.Offset},{Hex(e.Label)}");
                    }
                    break;
                case "BHAV":
                    var bhav = Bhav.Read(file, chunk);
                    text.Append($"{bhav.Signature},{bhav.Type},{bhav.ArgumentCount},{bhav.LocalCount},{bhav.TreeVersion},{bhav.TrailingBytes}");
                    foreach (var i in bhav.Instructions)
                        text.Append($";{i.Opcode},{i.TrueTarget},{i.FalseTarget},{i.Breakpoint},{Convert.ToHexString(i.Operand)}");
                    break;
                case "BCON":
                    var bcon = Bcon.Read(file, chunk);
                    text.Append($"{bcon.TuningOverride},{string.Join(",", bcon.Constants)}");
                    break;
                case "OBJD":
                    var objd = Objd.Read(file, chunk);
                    text.Append($"{objd.Guid},{objd.Version},{objd.TypeAttributesGuid},{objd.ThumbnailGraphicIndex},{objd.ThumbnailDirectionIndex},{string.Join(",", objd.Fields)}");
                    text.Append($" {string.Join(",", Objf.ActionFunctions(file, chunk, objd))}");
                    break;
                case "OBJf":
                    foreach (var (guard, action) in Objf.Read(file, chunk).Functions) text.Append($";{guard},{action}");
                    break;
                case "GLOB":
                    text.Append(Hex(Glob.Read(file, chunk).Name));
                    break;
                case "SLOT":
                    var slots = SlotTable.Read(file, chunk);
                    text.Append($"v{slots.Version}");
                    foreach (var x in slots.Slots)
                        text.Append($";{x.Type},{F(x.X)},{F(x.Y)},{F(x.Z)},{x.Standing},{x.Sitting},{x.Ground},{x.Flags},{x.SnapTargetSlot},{x.MinProximity},{x.MaxProximity},{x.OptimalProximity},{x.MaxSize},{x.Reserved14},{F(x.Gradient)},{x.Height},{x.Facing},{x.Resolution}");
                    break;
                case "TPRP":
                    var tprp = TreeParameterNames.Read(file, chunk);
                    text.Append($"v{tprp.Version},{tprp.Flag},{tprp.Value1fc},{tprp.Value08},{Convert.ToHexString(tprp.ParameterFlags.ToArray())}");
                    text.Append($"|{string.Join(",", tprp.ParameterNames.Select(Hex))}|{string.Join(",", tprp.LocalNames.Select(Hex))}");
                    break;
                case "TRCN":
                    var trcn = ConstantLabels.Read(file, chunk);
                    text.Append($"v{trcn.Version}");
                    foreach (var x in trcn.Entries)
                        text.Append($";{x.Flags},{x.Value},{Hex(x.Label)},{Hex(x.Comment)},{x.RangeEnabled},{x.Low},{x.High}");
                    break;
                case "TTAB":
                    var ttab = InteractionTable.Read(file, chunk);
                    text.Append($"v{ttab.Version},{ttab.FieldEncoded}");
                    foreach (var x in ttab.Interactions)
                        text.Append($";{x.ActionTree},{x.GuardTree},{x.Flags},{x.TtaIndex},{x.AttenuationCode},{F(x.AttenuationValue)},{x.AutonomyThreshold},{x.JoiningIndex}:{string.Join("/", x.Motives.Select(m => $"{m.Minimum},{m.Delta},{m.Personality}"))}");
                    break;
                case "Arry":
                    var array = LotArray.Read(file, chunk);
                    text.Append($"{array.OldLayout},{array.Field0},{array.Field1},{array.Rows},{array.Width},{array.ElementSize},{array.RunLengthCoded},{Digest(array.Data):X}");
                    if (!array.OldLayout && array.ElementSize > 0) text.Append($",{Digest(array.ToChunkData(array.Data)):X}");
                    break;
                case "objt":
                    var types = ObjectTypeTable.Read(file, chunk);
                    text.Append($"v{types.Version}");
                    foreach (var x in types.Entries)
                        text.Append($";{x.Guid},{x.TreeValue0},{x.TreeValue1},{x.TypeIndex},{x.ObjectType},{Hex(x.Name)},{x.Field0x8C}");
                    text.Append($" w{Digest(types.Write(false, "tjbo")):X}");
                    break;
                case "FCNS":
                    foreach (var x in SimulatorConstants.Read(file, chunk).Entries)
                        text.Append($";{Hex(x.Name)},{F(x.Value)},{Hex(x.Description)}");
                    break;
                case "HOUS" when chunk.Id != 1 || chunk.Data.Length < 1:
                    return;
                case "HOUS":
                    var house = House.Read(file, chunk);
                    text.Append($"{house.Version},{house.StoredFlags},{house.Global6F0088},{house.Global6F0080},{house.Global6F0084},{house.CameraRotation},{house.Field0x18},{house.Flag0x51},{(house.RoofPitch is { } pitch ? F(pitch) : "")},{Hex(house.RoofName ?? "")},{house.RoofOffset}");
                    text.Append($" s{HouseLayoutHistory.Read(file, 7)?.Score}");
                    break;
                case "TATT":
                    var attributes = TypeAttributes.Read(file, chunk);
                    text.Append($"v{attributes.Version}");
                    foreach (var (guid, values) in attributes.AttributesByGuid) text.Append($";{guid}:{string.Join(",", values)}");
                    text.Append($" w{Digest(attributes.Write()):X},{Digest(attributes.Write(false, true)):X}");
                    break;
                case "NBRS":
                    var neighbors = Neighbors.ReadRecoveringSupportedPrefix(file, chunk);
                    text.Append($"v{neighbors.Version},{neighbors.SlotCount},{neighbors.IsComplete},{neighbors.CompleteSlotPrefix}");
                    foreach (var n in neighbors.Entries)
                    {
                        text.Append($";{n.Slot},{n.RecordVersion},{Hex(n.Name ?? "")},{n.Field0x1C},{n.NeighborId},{n.Guid},{n.StoredFormat},{n.PersonDataTrailingWord}");
                        text.Append($":{(n.PersonData is null ? "" : string.Join(",", n.PersonData))}");
                        foreach (var (other, values) in n.Relationships) text.Append($"/{other}={string.Join(",", values)}");
                    }
                    text.Append($" w{Digest(neighbors.WriteChunkData(false)):X},{Digest(neighbors.WriteChunkData(true)):X}");
                    break;
                case "NGBH":
                    var data = NeighborhoodData.Read(file, chunk);
                    text.Append($"v{data.Version},{string.Join(",", data.Data)},{Convert.ToHexString(data.TrailingBytes.Span)}");
                    foreach (var (id, items) in data.Inventories)
                        text.Append($";{id}:{string.Join("/", items.Select(x => $"{x.Type},{x.GUID},{x.Count}"))}");
                    text.Append($" w{Digest(data.Write()):X}");
                    break;
                case "FAMI":
                    var family = Family.Read(file, chunk);
                    text.Append($"{family.Version},{family.HouseNumber},{Hex(family.Name ?? "")},{family.FamilyNumber},{family.Budget},{family.Value},{family.Field0x120},{family.Flags},{family.Field0x13C}");
                    text.Append($"|{string.Join(",", family.Members)}|{string.Join(",", family.Field0x14E)}");
                    text.Append($" w{Digest(family.Write(chunk.Id)):X},{Digest(family.WithMember(5).WithBudget(7).Write(1, true)):X}");
                    break;
                case "FAMh":
                    var history = FamilyHistory.Read(file, chunk);
                    text.Append($"v{history.Version}");
                    foreach (var x in history.Entries)
                        text.Append($";{string.Join(",", x.Values0x00)}|{string.Join(",", x.Values0x10)}|{string.Join(",", x.Values0x18)}|{string.Join(",", x.Values0x28)}|{string.Join(",", x.Values0x40)}|{string.Join(",", x.Values0x48)}");
                    break;
                default:
                    return;
            }
            var all = text.ToString();
            output.WriteLine($"  parsed {all.Length} {Digest(Encoding.UTF8.GetBytes(all)):X16}");
        });
    }
    // Rewriting the file exercises the chunk writer and the resource map.
    Guard(output, () => output.WriteLine($"rebuilt {Digest(file.WithoutChunk(ResourceType.Parse("????"), 0).Bytes.Span):X16}"));
}
