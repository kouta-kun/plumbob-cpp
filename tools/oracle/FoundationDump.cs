using SimsEngine.World;
using SimsSimulation;
using Vertex = SimsSimulation.SceneExporter.Vertex;

// EmitFoundations on random foundations with simple deterministic callbacks; the meshes are printed as JSON.
static class FoundationDump
{
    static ulong state = 0xD1B54A32D192ED03UL;
    static uint Next()
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return (uint)(state >> 16);
    }
    static int I(int range) => (int)(Next() % (uint)range);

    public static void Run(StreamWriter o)
    {
        for (var round = 0; round < 24; round++)
        {
            var foundation = LotFoundation.Empty();
            var edits = 10 + I(60);
            for (var k = 0; k < edits; k++)
            {
                var x = 4 + I(14);
                var y = 4 + I(14);
                switch (I(4))
                {
                    case 0: foundation.SetFoundation(x, y, true, LotFoundation.HeightChoices[I(3)], (ushort)(10 + I(20))); break;
                    case 1: foundation.SetHalfFoundation(x, y, 1 + I(4), LotFoundation.HeightChoices[I(3)], (ushort)(10 + I(20))); break;
                    case 2: foundation.SetSteps(x, y, I(4)); break;
                    default: foundation.SetFoundation(x, y, false); break;
                }
            }
            var orientation = round % 4;
            var camera = new LotCamera(orientation, 24, 24);
            var meshes = new List<SceneExporter.Mesh>();
            var vertices = new List<(Vertex Vertex, int TileX, int TileY)>();
            var salt = round;
            SceneExporter.EmitFoundations(foundation, camera, 24, (x, y) => (x * 0.5f + y * 0.25f) * 0.1f,
                new SceneExporter.FoundationTop(7, round % 2 == 0 ? 8 : null, 9),
                (pattern, down) => pattern % 7 == 0 ? null : new SceneExporter.FoundationSide(pattern % 5 - 1 + (down ? 1 : 0), 3 + pattern % 3),
                (x, y) => (x + y) % 3 == 0 ? null : x * y,
                (x, y) => (x + y + salt) % 4 == 0 ? null : x + y,
                (x, y) => (x + y) % 5 != 0, (x, y, d) => (x * 7 + y * 3 + d + salt) % 4 == 0, meshes, vertices);
            o.WriteLine($"round {round} meshes {meshes.Count} vertices {vertices.Count}");
            foreach (var mesh in meshes) o.WriteLine(System.Text.Json.JsonSerializer.Serialize(mesh, Json()));
            var hash = 14695981039346656037UL;
            foreach (var (v, tx, ty) in vertices)
                foreach (var f in new[] { v.X, v.Y, v.Z, v.U, v.V, v.Nx, v.Ny, v.Nz, tx, ty })
                    hash = (hash ^ BitConverter.SingleToUInt32Bits(f)) * 1099511628211UL;
            o.WriteLine($"hash {hash:x16}");
            o.WriteLine($"lift {BitConverter.SingleToUInt32Bits(SceneExporter.FoundationAreaLift(foundation, 3, 3, 18 + round % 3, 18)):x8}");
            var grid = new SimsEngine.World.RoofGrid(48);
            for (var k = 0; k < 120; k++) grid.Seed(I(48), I(48), true, false);
            var cell = SceneExporter.FoundationRoofCellLift(foundation, grid);
            var cellHash = 14695981039346656037UL;
            if (cell is not null) foreach (var f in cell) cellHash = (cellHash ^ BitConverter.SingleToUInt32Bits(f)) * 1099511628211UL;
            o.WriteLine($"cells {(cell is null ? "null" : cell.Length.ToString())} {cellHash:x16}");
        }
        foreach (var shade in new[] { 0.5f, 1f, 1.25f })
        {
            var soil = (byte[])typeof(SceneExporter).GetMethod("StairwellSoil", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Static)!.Invoke(null, [shade])!;
            var hash = 14695981039346656037UL;
            foreach (var b in soil) hash = (hash ^ b) * 1099511628211UL;
            o.WriteLine($"soil {soil.Length} {hash:x16}");
        }
    }

    static System.Text.Json.JsonSerializerOptions Json() => (System.Text.Json.JsonSerializerOptions)typeof(SceneExporter)
        .GetField("Json", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Static)!.GetValue(null)!;
}
