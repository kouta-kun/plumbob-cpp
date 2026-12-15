using System.Reflection;
using System.Text.Json;
using SimsSimulation;
using Vertex = SimsSimulation.SceneExporter.Vertex;

// Serialises generated scene records exactly as the exporter does, for the same records built in scene_dump.cpp.
static class SceneDump
{
    static ulong state = 0x9E3779B97F4A7C15UL;

    static uint Next()
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return (uint)(state >> 16);
    }

    static int I(int range) => (int)(Next() % (uint)range);
    static bool B() => (Next() & 1) == 1;
    // Values with and without exact binary fractions, large and small, to exercise the number formatting.
    static float F()
    {
        var kind = I(4);
        var value = (int)(Next() % 200001) - 100000;
        return kind switch { 0 => value / 64f, 1 => value / 1000f, 2 => value * 1e-7f, _ => value };
    }
    static string S() => new[] { "a", "tex_01.png", "Q\"uote", "line\nbreak", "é<>&'", "" }[I(6)];
    static T? Maybe<T>(Func<T> make) where T : class => B() ? make() : null;
    static int? MaybeInt() => B() ? I(1000) - 100 : null;
    static float[] Floats() => Enumerable.Range(0, I(5)).Select(_ => F()).ToArray();

    static Vertex V() => new(F(), F(), F(), F(), F(), F(), F(), F());
    static SceneExporter.ZoomImage Zoom() => new(I(500), F(), F(), F(), F(), MaybeInt());
    static SceneExporter.WallSide Wall() => new(I(64), I(64), I(5), I(4), I(3), MaybeInt(), MaybeInt());

    public static void Run(StreamWriter o)
    {
        var options = (JsonSerializerOptions)typeof(SceneExporter)
            .GetField("Json", BindingFlags.NonPublic | BindingFlags.Static)!.GetValue(null)!;
        void Print(object value) => o.WriteLine(JsonSerializer.Serialize(value, value.GetType(), options));
        for (var i = 0; i < 300; i++)
        {
            Print(V());
            Print(new SceneExporter.Texture(S(), I(512), I(512), S()));
            Print(Wall());
            Print(new SceneExporter.WallDepth(I(64), I(64), I(5), I(30)));
            Print(new SceneExporter.WallJunction(I(64), I(64), I(5), I(256), I(50), B(), B()));
            Print(Zoom());
            Print(new SceneExporter.RoofSurface(S(), (uint)Next(), F(), S()));
            Print(new SceneExporter.TerrainVertex(F(), F(), I(256), I(256), I(256), I(40) - 20, I(40) - 20, I(40) - 20, I(5)));
            Print(new SceneExporter.CensorRect(F(), F(), F(), F(), F()));
            Print(new SceneExporter.SoundSourceRecord((short)(I(65536) - 32768), I(5), F(), F(), F()));
            Print(new SceneExporter.SkillMeterRecord((short)(I(65536) - 32768), I(9000), I(1000), F(), F(), I(5)));
            Print(new SceneExporter.OverheadFeedbackRecord((short)(I(65536) - 32768), S(), S(), Next(), Next(), I(200) - 100, F(), F(), I(5), I(4), I(300)));
            Print(new SceneExporter.SceneryType(Next(), S()));
            var pixels = new byte[I(9)];
            for (var p = 0; p < pixels.Length; p++) pixels[p] = (byte)Next();
            Print(new SceneExporter.OverheadMapRecord(I(100), I(100), I(5), pixels));
            var water = Maybe(() => new SceneExporter.WaterSurface(I(16), (ushort)I(65536), [(ushort)I(300), (ushort)I(300), (ushort)I(300), (ushort)I(300)]));
            var floor = Maybe(() => new SceneExporter.FloorSurface(I(64), I(64), (ushort)I(300), I(3), I(5), water));
            Print(new SceneExporter.Mesh(I(300), I(1000) - 5, F(), Enumerable.Range(0, I(4)).Select(_ => V()).ToArray(), I(5),
                MaybeInt(), B(), floor, MaybeInt(), MaybeInt(), MaybeInt(),
                Maybe(() => new SceneExporter.RoofSurface(S(), (uint)Next(), F(), S())), MaybeInt(), MaybeInt(),
                Maybe(Zoom), Maybe(Zoom), Maybe(Zoom), B() ? Floats() : null, B() ? B() : null, B() ? B() : null,
                B() ? [I(9), I(9)] : null, B() ? [I(9)] : null));
            Print(new SceneExporter.SceneSprite(I(400), F(), F(), I(300), I(300), B(), (short)(I(65536) - 32768), F(), I(40),
                MaybeInt(), B() ? F() : null, B() ? F() : null, Maybe(Wall), I(5), MaybeInt(),
                Maybe(() => new SceneExporter.WallJunction(I(64), I(64), I(5), I(256), I(50), B(), B())),
                Maybe(() => new SceneExporter.WallDepth(I(64), I(64), I(5), I(30))), Maybe(Zoom), Maybe(Zoom),
                MaybeInt(), MaybeInt(), Maybe(Zoom), Maybe(Zoom), Maybe(Zoom), B() ? B() : null, B() ? B() : null));
            var lights = B() ? new[] { new SceneLighting.Light(F(), F(), F(), I(100), I(5), B()) } : null;
            var windows = B() ? new[] { new SceneLighting.Window(I(64), I(64), I(5), I(5) - 1) } : null;
            Print(new SceneLighting.State(new SceneLighting.RGB((byte)I(256), (byte)I(256), (byte)I(256)),
                [new SceneLighting.Room(I(300), B(), I(255), I(255), (byte)I(256), (byte)I(256), (byte)I(256))],
                new SceneLighting.RGB((byte)I(256), (byte)I(256), (byte)I(256)), I(1440), I(4), lights, windows));
        }
        // Pure helpers.
        for (var mask = 0; mask < 300; mask++)
            o.WriteLine($"shadow {mask} {SceneExporter.ShadowMaskIsValid(mask)} {string.Join(",", SceneExporter.ShadowLookupValues(mask))} " +
                        $"{SceneExporter.RotateShadowId(mask, mask % 7 - 2)}");
        for (var type = 0; type < 9; type++)
            for (var k = 0; k <= 16; k++)
                o.WriteLine($"lookup {type} {k} {BitConverter.SingleToUInt32Bits(SceneExporter.ShadowLookup(type, k / 16f)):x8}");
        for (var k = 0; k < 400; k++)
        {
            var types = new[] { I(8), I(8), I(8), I(8) };
            o.WriteLine($"shade {BitConverter.SingleToUInt32Bits(SceneExporter.EvaluateFloorShadowShade(types, F() % 1f, F() % 1f)):x8}");
        }
        for (var style = 0; style < 300; style += 7)
            for (var zoom = 0; zoom < 3; zoom++)
                o.WriteLine($"wall {style} {zoom} {SceneExporter.WallMaskId((ushort)style, false, zoom)} {SceneExporter.WallMaskId((ushort)style, true, zoom)} " +
                            $"{SceneExporter.NormalizedWallStyle((ushort)style)} {SceneExporter.IsSolidWallStyle(style)} {SceneExporter.WallPatternId((ushort)style, zoom)}");
        for (var diag = 0; diag < 2; diag++)
            for (var camera = -2; camera < 6; camera++)
                o.WriteLine($"diag {diag} {camera} {SceneExporter.DiagonalFacingSlotAndSide(diag == 0 ? 0x10 : 0x20, camera)}");
        for (var k = 0; k < 200; k++)
        {
            var slot = SceneExporter.RuntimeSlotSpeechImagePosition(F(), F(), F(), I(200), I(200), B() ? 2 : 1);
            var sprite = SceneExporter.RuntimeSlotSpritePosition(F(), F(), F(), I(200), (short)I(100), (short)I(100), B() ? 2 : 1);
            o.WriteLine($"slot {slot} {sprite}");
        }
        foreach (var zoom in new[] { -1, 0, 1, 2, 3, 4 }) o.WriteLine($"story {zoom} {SceneExporter.CutawayStoryPixels(zoom)}");
        for (var k = 0; k < 40; k++)
        {
            var lotSize = 8 + I(40);
            var junctions = new int[SceneExporter.Size * SceneExporter.Size];
            var cut = B() ? Enumerable.Range(0, lotSize * lotSize).Select(_ => B()).ToArray() : null;
            for (var step = 0; step < 60; step++)
                SceneExporter.PopulateTileJunctionFlags(junctions, lotSize, I(lotSize), I(lotSize), (byte)I(64), (byte)I(16), (byte)I(16),
                    B() ? (byte)I(16) : null, SceneExporter.Size, cut);
            var hash = 14695981039346656037UL;
            foreach (var j in junctions) hash = (hash ^ (uint)j) * 1099511628211UL;
            o.WriteLine($"junction {lotSize} {hash:x16}");
        }
        for (var k = 0; k < 40; k++)
        {
            var camera = new LotCamera(I(4), 20 + I(30), 20 + I(30));
            var tiles = SceneExporter.CutawayRectangle(camera, I(20), I(20), 20 + I(30));
            o.WriteLine($"cutaway {string.Join(" ", tiles.Select(t => $"{t.X},{t.Y}"))}");
        }
        // Records that Build produces; every member is written, nulls as null.
        SceneExporter.SceneSprite Spr() => new(I(400), F(), F(), I(300), I(300), B(), (short)(I(65536) - 32768), F(), I(40));
        SceneExporter.Mesh Msh() => new(I(300), I(1000) - 5, F(), Enumerable.Range(0, I(3)).Select(_ => V()).ToArray(), I(5));
        SceneExporter.OverheadMapRecord Ovr() { var px = new byte[I(6)]; for (var p = 0; p < px.Length; p++) px[p] = (byte)Next(); return new(I(100), I(100), I(5), px); }
        SceneExporter.OverheadFeedbackRecord[]? Feedback() => B() ? [new((short)(I(65536) - 32768), S(), S(), Next(), Next(), I(200) - 100, F(), F(), I(5), I(4), I(300))] : null;
        SceneExporter.SkillMeterRecord[]? Meters() => B() ? [new((short)(I(65536) - 32768), I(9000), I(1000), F(), F(), I(5))] : null;
        SceneLighting.State? Light() => B() ? new SceneLighting.State(new SceneLighting.RGB((byte)I(256), (byte)I(256), (byte)I(256)),
            [new SceneLighting.Room(I(300), B(), I(255), I(255), (byte)I(256), (byte)I(256), (byte)I(256))],
            new SceneLighting.RGB((byte)I(256), (byte)I(256), (byte)I(256)), I(1440), I(4), null, null) : null;
        for (var k = 0; k < 60; k++)
        {
            var delta = B() ? new SceneExporter.CutawaySceneDelta(I(1000), I(50), I(50), I(5),
                Enumerable.Range(0, I(3)).Select(_ => new SceneExporter.Texture(S(), I(512), I(512), S())).ToArray(),
                Enumerable.Range(0, I(3)).Select(_ => Spr()).ToArray()) : null;
            Print(new SceneExporter.ExportedLotScene((short)I(100), F(), F(), I(64), [I(3), I(4)], [(short)I(300), (short)I(300)], I(4), F(), F(),
                S(), B(), I(5), I(4), Light(),
                Enumerable.Range(0, I(3)).Select(_ => new SceneExporter.Texture(S(), I(512), I(512), S())).ToArray(),
                Enumerable.Range(0, I(3)).Select(_ => Spr()).ToArray(),
                Enumerable.Range(0, I(2)).Select(_ => new SceneExporter.SoundSourceRecord((short)I(300), I(5), F(), F(), F())).ToArray(),
                Enumerable.Range(0, I(2)).Select(_ => new SceneExporter.TerrainVertex(F(), F(), I(256), I(256), I(256), I(40) - 20, I(40) - 20, I(40) - 20, I(5))).ToArray(),
                F(), Enumerable.Range(0, I(2)).Select(_ => Msh()).ToArray(),
                Enumerable.Range(0, I(2)).Select(_ => new SceneExporter.CensorRect(F(), F(), F(), F(), F())).ToArray(),
                [S(), S()], [S()],
                B() ? Ovr() : null, Feedback(), Meters(), B() ? Ovr() : null,
                B() ? [Enumerable.Range(0, I(3)).Select(_ => Spr()).ToArray(), []] : null,
                B() ? [I(9), I(9)] : null,
                B() ? [new SceneExporter.SceneryType(Next(), S())] : null,
                B(), B() ? F() : null, B() ? F() : null, B() ? F() : null,
                B() ? [(byte)I(256), (byte)I(256), (byte)I(256)] : null, B() ? Floats() : null, B() ? [I(9), I(9)] : null, B() ? Floats() : null, delta));
            Print(new SceneExporter.DirectAnimationFrame(I(1000), I(1000), I(1000), I(50), Light(),
                Enumerable.Range(0, I(3)).Select(_ => new SceneExporter.Texture(S(), I(512), I(512), S())).ToArray(),
                Enumerable.Range(0, I(3)).Select(_ => Spr()).ToArray(),
                Enumerable.Range(0, I(3)).Select(_ => new SceneExporter.DirectAnimationMesh(I(300), I(300), F(), I(5), MaybeInt(),
                    Maybe(Zoom), Maybe(Zoom), Maybe(Zoom), Enumerable.Range(0, I(3)).Select(_ => V()).ToArray(), F(), F(),
                    B() ? Floats() : null, B() ? B() : null)).ToArray(),
                Enumerable.Range(0, I(2)).Select(_ => new SceneExporter.CensorRect(F(), F(), F(), F(), F())).ToArray(),
                Feedback(), Meters(), B() ? Ovr() : null, B(), B() ? [I(9), I(9)] : null));
        }
        // PlacementGhost / WallPaintGhost over generated scene files.
        SimsSimulation.InMemorySessionAssets.EnableRoot("/oracle-mem");
        string Zoom2(string name) => B() ? $",\"{name}\":{{\"texture\":{I(12)},\"x\":1.5,\"y\":2,\"width\":3,\"height\":4{(B() ? $",\"depthTexture\":{I(12)}" : "")}}}" : "";
        string SceneText(bool vertices)
        {
            var sb = new System.Text.StringBuilder();
            sb.Append("{\"cameraOrientation\":" + I(4));
            if (B()) sb.Append(",\"lotWidth\":" + (20 + I(40)) + ",\"lotHeight\":" + (20 + I(40)) + ",\"viewLevel\":" + (1 + I(3)) + ",\"stories\":" + (1 + I(3)));
            if (vertices) sb.Append(",\"terrainVertices\":[{\"x\":1.5,\"y\":2.5}]");
            sb.Append(",\"textures\":[");
            for (var t = 0; t < 12; t++) sb.Append((t > 0 ? "," : "") + $"{{\"file\":\"t{t}.rgba\",\"width\":8,\"height\":{8 + t},\"encoding\":\"rgba\"}}");
            sb.Append("],\"sprites\":[");
            var count = 4 + I(6);
            for (var s = 0; s < count; s++)
            {
                sb.Append(s > 0 ? "," : "");
                sb.Append($"{{\"texture\":{I(12)},\"x\":{I(200) - 100}{(B() ? ".25" : "")},\"y\":{I(200) - 100},\"width\":{1 + I(50)},\"height\":{1 + I(50)},\"objectID\":{I(4)},\"depth\":{I(100)}.5");
                if (B()) sb.Append($",\"depthTexture\":{I(12)}");
                sb.Append(Zoom2("near") + Zoom2("far"));
                if (I(3) == 0) sb.Append($",\"wall\":{{\"x\":{I(3)},\"y\":{I(3)},\"level\":{1 + I(2)},\"direction\":{I(4)}}}");
                sb.Append("}");
            }
            sb.Append("]}");
            return sb.ToString();
        }
        string Run(Func<object?> action)
        {
            try { return action() is System.Text.Json.Nodes.JsonNode node ? node.ToJsonString() : "null"; }
            catch (Exception) { return "throws"; }
        }
        SimsSimulation.InMemorySessionAssets.StoreFile("/oracle-mem/ref.json", System.Text.Encoding.UTF8.GetBytes("{\"terrainVertices\":[{\"x\":4,\"y\":6.25}]}"));
        for (var k = 0; k < 120; k++)
        {
            SimsSimulation.InMemorySessionAssets.StoreFile("/oracle-mem/scene.json", System.Text.Encoding.UTF8.GetBytes(SceneText(B())));
            var reference = B() ? "/oracle-mem/ref.json" : null;
            var ids = new HashSet<short> { (short)I(4), (short)I(4) };
            o.WriteLine("placement " + Run(() => SceneExporter.PlacementGhost("/oracle-mem/scene.json", ids, reference)));
            var changed = new HashSet<(int X, int Y, int Level, int Direction)> { (I(3), I(3), 1 + I(2), I(4)), (I(3), I(3), 1 + I(2), I(4)), (I(3), I(3), 1 + I(2), I(4)) };
            o.WriteLine("wallpaint " + Run(() => SceneExporter.WallPaintGhost("/oracle-mem/scene.json", changed, reference)));
        }
        o.WriteLine($"frames {Convert.ToHexString(SceneExporter.JunctionFrames.ToArray())}");
    }
}
