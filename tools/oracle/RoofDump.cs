using System.Reflection;
using SimsEngine.World;
using SimsSimulation;

// The image helpers of SceneExporter.Roofs on random pictures; each result is printed as dimensions and a hash.
static class RoofDump
{
    static ulong state = 0x2545F4914F6CDD1DUL;
    static uint Next()
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return (uint)(state >> 16);
    }
    static int I(int range) => (int)(Next() % (uint)range);

    static string H(IEnumerable<byte> bytes)
    {
        var hash = 14695981039346656037UL;
        var count = 0;
        foreach (var b in bytes) { hash = (hash ^ b) * 1099511628211UL; count++; }
        return $"{count}:{hash:x16}";
    }

    static string Hi(IEnumerable<int> values)
    {
        var hash = 14695981039346656037UL;
        foreach (var v in values) hash = (hash ^ (uint)v) * 1099511628211UL;
        return hash.ToString("x16");
    }

    static string Bits(float v) => BitConverter.SingleToUInt32Bits(v).ToString("x8");

    static byte[] Picture(int width, int height, int style)
    {
        var rgba = new byte[width * height * 4];
        var slope = I(3) - 1;
        var thickness = 3 + I(Math.Max(1, height - 3));
        for (var x = 0; x < width; x++)
        {
            var bottom = Math.Clamp(height - 1 - (slope < 0 ? x / 2 : 0) - (slope > 0 ? (width - x) / 2 : 0), 0, height - 1);
            for (var y = 0; y < height; y++)
            {
                var inside = style == 0 ? y <= bottom && y > bottom - thickness : I(4) != 0;
                var at = (y * width + x) * 4;
                rgba[at] = (byte)Next();
                rgba[at + 1] = (byte)Next();
                rgba[at + 2] = (byte)Next();
                rgba[at + 3] = inside ? (byte)(I(3) == 0 ? 20 + I(30) : 255) : (byte)0;
            }
        }
        return rgba;
    }

    static T Private<T>(string name, params object?[] args) =>
        (T)typeof(SceneExporter).GetMethod(name, BindingFlags.NonPublic | BindingFlags.Static)!.Invoke(null, args)!;

    public static void Run(StreamWriter o)
    {
        for (var k = 0; k < 120; k++)
        {
            var width = 2 + I(40);
            var height = 2 + I(50);
            var picture = Picture(width, height, k % 3 == 2 ? 1 : 0);
            bool? wanted = I(3) switch { 0 => null, 1 => true, _ => false };
            var face = SceneExporter.FlattenWallFace(picture, width, height, wanted);
            if (face is null) o.WriteLine($"face {k} null");
            else
            {
                var f = face.Value;
                o.WriteLine($"face {k} {f.Width} {f.Height} {H(f.Bytes)} {Bits(f.StoryFraction)} {Hi(f.Feet)}");
                if (f.Height >= 3)
                {
                    var slant = SceneExporter.SlantSiding(f.Bytes, f.Width, f.Height, f.Feet, k % 2 == 0);
                    o.WriteLine($"slant {slant.Width} {H(slant.Bytes)}");
                }
            }
            var board = SceneExporter.RoofBoardBand(picture, width, height);
            o.WriteLine($"board {(board is null ? "null" : H(board))}");
            var wall = SceneExporter.FlattenWallObject(picture, width, height);
            if (wall is null) o.WriteLine($"object {k} null");
            else
            {
                o.WriteLine($"object {k} {wall.Value.Width} {wall.Value.Height} {H(wall.Value.Bytes)}");
                var siding = Picture(30, 8 + I(20), 0);
                foreach (var p in Enumerable.Range(0, siding.Length / 4)) siding[p * 4 + 3] = 255;
                var sidingHeight = siding.Length / 4 / 30;
                var composed = SceneExporter.ComposeDormerFront(siding, 30, sidingHeight, wall.Value, I(10));
                o.WriteLine($"dormer {composed.Height} {H(composed.Bytes)}");
            }
        }
        for (var k = 0; k < 60; k++)
        {
            var width = 4 + I(20);
            var rows = 20 + I(100);
            var picture = Picture(width, rows, 1);
            o.WriteLine($"seamless {H(SceneExporter.SeamlessSiding(picture, width, rows))}");
        }
        for (var k = 0; k < 60; k++)
        {
            var width = 1 + I(9);
            var height = 1 + I(9);
            var bits = new[] { 8, 24, 32 }[I(3)];
            var stride = (width * bits / 8 + 3) & ~3;
            var offset = 54 + (bits == 8 ? 1024 : 0);
            var bmp = new byte[offset + stride * height];
            bmp[0] = (byte)'B';
            bmp[1] = (byte)'M';
            BitConverter.GetBytes(offset).CopyTo(bmp, 10);
            BitConverter.GetBytes(40).CopyTo(bmp, 14);
            BitConverter.GetBytes(width).CopyTo(bmp, 18);
            BitConverter.GetBytes(I(2) == 0 ? height : -height).CopyTo(bmp, 22);
            BitConverter.GetBytes((ushort)bits).CopyTo(bmp, 28);
            BitConverter.GetBytes(I(10) == 0 ? 1 : 0).CopyTo(bmp, 30);
            for (var i = 54; i < bmp.Length; i++) bmp[i] = (byte)Next();
            var average = SceneExporter.AverageBmpColor(bmp);
            o.WriteLine(average is null ? "bmp null" : $"bmp {Bits(average.Value.R)} {Bits(average.Value.G)} {Bits(average.Value.B)}");
            var band = new byte[4 * (1 + I(30))];
            for (var i = 0; i < band.Length; i++) band[i] = (byte)Next();
            SceneExporter.TintRoofBoard(band, (I(256), I(256), I(256)));
            o.WriteLine($"tint {H(band)}");
        }
        var shade = Private<byte[]>("RoofShadeBytes");
        o.WriteLine($"shade {H(shade)}");
        for (var k = 0; k <= 10; k++) o.WriteLine($"shadeV {Bits(Private<float>("RoofShadeV", k / 10f))}");
    }
}
