// The C# half of the differential check: prints what the C# engine parses from a game folder.
// sims_dump.cpp prints the same from the C++ port; compare.sh diffs them.
using System.Text;
using System.Reflection;
using SimsEngine.Formats;

// Internal to the engine, so reached by reflection.
var openLazy = typeof(IffFile).GetMethod("OpenLazyReadOnly", BindingFlags.NonPublic | BindingFlags.Static)!
    .CreateDelegate<Func<string, IffFile>>();

var output = new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { NewLine = "\n" };

if (args[0] == "text") DumpText(output);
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
        .Where(path => path.EndsWith(".iff", StringComparison.OrdinalIgnoreCase) || path.EndsWith(".far", StringComparison.OrdinalIgnoreCase))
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
            var archive = FarArchive.Open(path);
            foreach (var entry in archive.Entries)
            {
                output.WriteLine($"entry {Hex(entry.Name)} {entry.Offset} {entry.Size} {Digest(archive.Read(entry).Span):X16}");
                if (entry.Name.EndsWith(".iff", StringComparison.OrdinalIgnoreCase))
                    Guard(output, () => DumpIff(output, archive.ReadIff(entry, relative), relative));
            }
        });
    }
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
