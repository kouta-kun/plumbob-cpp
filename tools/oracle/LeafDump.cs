using System.Numerics;
using SimsSimulation;

// C# half of mode `leaf`: drives the SimsSimulation leaf classes with generated input and prints digests.
static class LeafDump
{
    static ulong hash = 14695981039346656037UL;
    static void Mix(ulong value) { hash = (hash ^ value) * 1099511628211UL; }
    static void MixBytes(ReadOnlySpan<byte> bytes) { Mix((ulong)bytes.Length); foreach (var b in bytes) Mix(b); }
    static bool raw; static StreamWriter? rawOut;
    static void MixFloat(float value) { Mix(BitConverter.SingleToUInt32Bits(value)); if (raw) rawOut!.Write($"{BitConverter.SingleToUInt32Bits(value):x8}\n"); }
    static void Line(StreamWriter output, string name) { output.Write($"{name} {hash:x16}\n"); hash = 14695981039346656037UL; }

    public static void Run(StreamWriter output)
    {
        ulong state = 0x9E3779B97F4A7C15;
        int Next(int bound)
        {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            return (int)(state % (ulong)bound);
        }

        for (var round = 0; round < 40; round++)
        {
            var frames = new List<SpriteArt.Frame>();
            var colors = Enumerable.Range(0, 3 + Next(200)).Select(_ => (Next(256), Next(256), Next(256))).ToArray();
            var frameCount = 1 + Next(3);
            for (var f = 0; f < frameCount; f++)
            {
                int w = 1 + Next(24), h = 1 + Next(24);
                var frame = new SpriteArt.Frame { Width = w, Height = h, X = (short)(Next(100) - 50), Y = (short)(Next(100) - 50), Rgba = new byte[w * h * 4], Depth = new byte[w * h] };
                for (var i = 0; i < w * h; i++)
                {
                    var kind = Next(10);
                    var c = colors[Next(colors.Length)];
                    frame.Rgba[i * 4] = (byte)c.Item1; frame.Rgba[i * 4 + 1] = (byte)c.Item2; frame.Rgba[i * 4 + 2] = (byte)c.Item3;
                    frame.Rgba[i * 4 + 3] = kind < 3 ? (byte)0 : kind < 5 ? (byte)(1 + Next(254)) : (byte)255;
                    frame.Depth[i] = kind < 3 ? (byte)255 : (byte)Next(255);
                }
                frames.Add(frame);
            }
            var palette = SpriteArt.Quantize(frames);
            MixBytes(palette);
            var encoded = SpriteArt.EncodeSprite(frames, 7, palette);
            MixBytes(encoded);
            var (defaultPalette, decoded) = SpriteArt.DecodeSprite(encoded, id => id == 7 ? palette : null);
            Mix(defaultPalette);
            foreach (var frame in decoded) { Mix((ulong)frame.Width); Mix((ulong)frame.Height); Mix((ulong)(ushort)frame.X); Mix((ulong)(ushort)frame.Y); MixBytes(frame.Rgba); MixBytes(frame.Depth); }
            var fill = new SpriteArt.Frame { Width = frames[0].Width, Height = frames[0].Height, Rgba = frames[0].Rgba, Depth = new byte[frames[0].Depth.Length] };
            SpriteArt.FillDepth(fill, frames[0].Depth, frames[0].Rgba);
            MixBytes(fill.Depth);
            var png = SpriteArt.WritePng(frames[0].Width, frames[0].Height, frames[0].Rgba, false);
            var (pw, ph, prgba) = SpriteArt.ReadPng(png, "test");
            Mix((ulong)pw); Mix((ulong)ph); MixBytes(prgba);
            var gray = SpriteArt.WritePng(frames[0].Width, frames[0].Height, frames[0].Depth, true);
            MixBytes(SpriteArt.ReadPng(gray, "gray").Rgba);
            var bmp = BitmapCodec.Write(frames[0].Width, frames[0].Height, frames[0].Rgba);
            MixBytes(bmp);
            var (bw, bh, brgba) = BitmapCodec.Read(bmp);
            Mix((ulong)bw); Mix((ulong)bh); MixBytes(brgba);
            Line(output, $"sprite{round}");
        }

        for (var orientation = -1; orientation < 6; orientation++)
        {
            var camera = new LotCamera(orientation, 64, 48);
            Mix((ulong)camera.Orientation);
            for (var i = 0; i < 50; i++)
            {
                float x = Next(6400) / 100f, y = Next(4800) / 100f, z = Next(500) / 100f;
                var p = camera.CameraPoint(x, y); MixFloat(p.X); MixFloat(p.Y);
                p = camera.SourcePoint(x, y); MixFloat(p.X); MixFloat(p.Y);
                p = camera.SourceVector(x, y); MixFloat(p.X); MixFloat(p.Y);
                p = camera.Project(x, y, z); MixFloat(p.X); MixFloat(p.Y);
                p = camera.TexturePoint(x / 64, y / 48); MixFloat(p.X); MixFloat(p.Y);
                var n = camera.CameraNormal(new Vector3(x, y, z)); MixFloat(n.X); MixFloat(n.Y); MixFloat(n.Z);
                MixFloat(camera.DepthOrder(x, y)); MixFloat(camera.Depth(x, y, z));
                var (near, far) = camera.SpriteDepth(x, y, z); MixFloat(near); MixFloat(far);
                var (tx, ty) = camera.SourceTile((int)x, (int)y); Mix((ulong)tx); Mix((ulong)ty);
                Mix((ulong)camera.SourceWallDirection(i % 4));
                var flags = Next(256);
                Mix((ulong)camera.RotateJunction(flags)); Mix((ulong)camera.UnrotateJunction(flags)); Mix((ulong)camera.CameraJunction(flags));
            }
            Line(output, $"camera{orientation}");
        }

        for (var i = 0; i < 200; i++)
        {
            var a = new TerrainColor((byte)Next(256), (byte)Next(256), (byte)Next(256));
            var b = new TerrainColor((byte)Next(256), (byte)Next(256), (byte)Next(256));
            var t = Next(1400) / 1000f - 0.2f;
            var c = TerrainColor.Lerp(a, b, t);
            Mix(c.R); Mix(c.G); Mix(c.B);
            MixFloat(SceneDepth.Project(Next(300), Next(300), Next(10)));
        }
        Line(output, "terrain");

        raw = Environment.GetEnvironmentVariable("NUM_RAW") == "1"; rawOut = output;
        float F() => (Next(200001) - 100000) / 7919f;
        void V3(Vector3 v) { MixFloat(v.X); MixFloat(v.Y); MixFloat(v.Z); }
        void V2(Vector2 v) { MixFloat(v.X); MixFloat(v.Y); }
        void Q(Quaternion q) { MixFloat(q.X); MixFloat(q.Y); MixFloat(q.Z); MixFloat(q.W); }
        void M(Matrix4x4 m)
        {
            foreach (var v in new[] { m.M11, m.M12, m.M13, m.M14, m.M21, m.M22, m.M23, m.M24, m.M31, m.M32, m.M33, m.M34, m.M41, m.M42, m.M43, m.M44 }) MixFloat(v);
        }
        for (var i = 0; i < 400; i++)
        {
            Vector3 a = new(F(), F(), F()), b = new(F(), F(), F());
            Vector2 a2 = new(F(), F()), b2 = new(F(), F());
            var t = Next(1001) / 1000f;
            V3(a + b); V3(a - b); V3(-a); V3(a * t); V3(a / (t + 0.5f)); MixFloat(Vector3.Dot(a, b)); MixFloat(a.LengthSquared()); MixFloat(a.Length());
            MixFloat(Vector3.Distance(a, b)); MixFloat(Vector3.DistanceSquared(a, b)); V3(Vector3.Normalize(a)); V3(Vector3.Cross(a, b)); V3(Vector3.Lerp(a, b, t));
            V2(a2 + b2); V2(a2 - b2); V2(a2 * t); MixFloat(Vector2.Dot(a2, b2)); MixFloat(Vector2.Distance(a2, b2)); MixFloat(Vector2.DistanceSquared(a2, b2)); V2(Vector2.Normalize(a2));
            Quaternion qa = new(F(), F(), F(), F()), qb = new(F(), F(), F(), F());
            Q(qa * qb); Q(Quaternion.Conjugate(qa)); Q(Quaternion.Normalize(qa)); MixFloat(qa.Length());
            var qn = Quaternion.Normalize(qb);
            var rot = Matrix4x4.CreateFromQuaternion(qn);
            M(rot);
            var angle = F() / 50f;
            var m1 = Matrix4x4.CreateRotationX(angle) * Matrix4x4.CreateRotationY(F() / 50f) * Matrix4x4.CreateRotationZ(F() / 50f);
            M(m1);
            var m2 = Matrix4x4.CreateScale(new Vector3(F(), F(), F())) * Matrix4x4.CreateTranslation(a) * rot;
            M(m2); M(Matrix4x4.Transpose(m2)); M(Matrix4x4.CreateScale(t));
            V3(Vector3.Transform(a, m2)); V3(Vector3.TransformNormal(b, m1));
        }
        Line(output, "numerics");
    }
}
