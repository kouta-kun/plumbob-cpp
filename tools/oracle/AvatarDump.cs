// Poses every Sim of every house in several outfits and views and prints digests of the parts. Mirrors avatar_dump.cpp.
using System.Text;
using SimsEngine.Content;
using SimsEngine.Formats;
using SimsEngine.Simulation;
using SimsSimulation;

internal static class AvatarDump
{
    private static ulong Fnv(ulong hash, ulong value)
    {
        for (var i = 0; i < 8; i++) hash = unchecked((hash ^ ((value >> (8 * i)) & 0xFF)) * 1099511628211UL);
        return hash;
    }
    private static ulong Fl(ulong hash, float value) => Fnv(hash, unchecked((uint)BitConverter.SingleToInt32Bits(value)));
    private static ulong Str(ulong hash, string text)
    {
        foreach (var b in Encoding.UTF8.GetBytes(text)) hash = unchecked((hash ^ b) * 1099511628211UL);
        return Fnv(hash, 0xFFFF);
    }
    private static ulong V(ulong hash, System.Numerics.Vector3? v) =>
        v is { } p ? Fl(Fl(Fl(Fnv(hash, 1), p.X), p.Y), p.Z) : Fnv(hash, 0);

    private static string Pair((string, string) p) => $"{p.Item1}|{p.Item2}";

    public static void Run(StreamWriter o, string game)
    {
        var library = GlobalLibrary.Open(game);
        var userData = Path.Combine(game, "UserData");
        var registry = ObjectRegistry.Scan(game, Path.Combine(userData, "Characters"));
        var neighborhood = IffFile.Open(Path.Combine(userData, "Neighborhood.iff"));
        var geometry = AvatarSceneGeometry.For(game, registry);
        var houses = Directory.EnumerateFiles(Path.Combine(userData, "Houses"), "House*.iff").OrderBy(p => p, StringComparer.Ordinal);
        float Elevation(float x, float y) => x * 2f + y * 0.5f;
        var outfits = new[] { 0, 1, 2, 3, 4, 5, 6, 8, 12, 17, 18, 19, 27, 39, 43, 55, 56, 61 };
        foreach (var path in houses)
        {
            var name = Path.GetFileName(path);
            SimulationWorld world;
            try { world = SavedLotObjectLoader.Load(IffFile.Open(path), registry, library, 1, neighborhood); }
            catch (Exception) { o.WriteLine($"{name} load-error"); continue; }
            var control = new SimulationClockControl(1, 1, 1);
            try { for (var t = 0; t < 60; t++) world.AdvanceSimulationTick(control, 0, world.Clock.Ticks); }
            catch (Exception) { o.WriteLine($"{name} tick-error"); }
            foreach (var person in world.WalkOrder.OfType<XPerson>().ToArray())
            {
                foreach (var outfit in outfits)
                {
                    var savedOutfit = person[PersonData.CurrentOutfit];
                    var savedGesture = person[PersonData.HandGestureLeft];
                    person[PersonData.CurrentOutfit] = (short)outfit;
                    if (outfit == 4) person[PersonData.HandGestureLeft] = 1;
                    var line = new StringBuilder($"{name} p{person.Id} o{outfit} ");
                    try
                    {
                        var parts = geometry.ResolveEffectivePartsForTest(person);
                        line.Append($"{Pair(parts.Body)} {Pair(parts.LeftHand)} {Pair(parts.RightHand)} {Pair(parts.Head)} ");
                        line.Append($"suit {geometry.ResolveSimCategorySuit(person, 'f', 15)} ");
                        if (outfit == 0 || outfit == 5 || outfit == 39)
                            for (var orientation = 0; orientation < 4; orientation++)
                            {
                                var camera = new LotCamera(orientation, 64, 64);
                                var built = geometry.Build(person, 1, orientation, Elevation, camera, headIndicatorKind: (orientation % 3) + 1, subTickAlpha: orientation * 0.25f, updates: 1 + orientation);
                                var hash = 14695981039346656037UL;
                                foreach (var part in built)
                                {
                                    hash = Str(Str(Str(hash, part.TextureHash), part.Encoding), $"{part.Width}x{part.Height}{part.IgnoreRoomLighting}");
                                    foreach (var vertex in part.Vertices)
                                        foreach (var f in new[] { vertex.X, vertex.Y, vertex.Z, vertex.U, vertex.V, vertex.Nx, vertex.Ny, vertex.Nz }) hash = Fl(hash, f);
                                }
                                line.Append($"b{orientation} {built.Count} {hash:x16} ");
                            }
                        var heads = geometry.BuildHeadMeshes(person, 1, 0, Elevation, new LotCamera(0, 64, 64));
                        var headHash = 14695981039346656037UL;
                        foreach (var mesh in heads)
                        {
                            foreach (var p in mesh.Positions) headHash = V(headHash, p);
                            foreach (var n in mesh.Normals) headHash = V(headHash, n);
                            foreach (var b in mesh.OnHead) headHash = Fnv(headHash, b ? 1UL : 0UL);
                            headHash = Fl(Fl(headHash, mesh.HeadHeight), mesh.HeadScale);
                            headHash = V(V(headHash, mesh.HeadPivot), mesh.HeadOrigin);
                        }
                        line.Append($"heads {heads.Count} {headHash:x16} ");
                        var st = 14695981039346656037UL;
                        st = V(V(V(V(V(st, geometry.HeadPosition(person)), geometry.HeadAttachmentPosition(person)), geometry.HandPosition(person)), geometry.LeftHandPosition(person)), geometry.PelvisPosition(person));
                        st = V(V(st, geometry.HeadSeekRegistration(person)), geometry.HeadFakeRegistration(person));
                        var censor = geometry.Censor(person);
                        st = censor is { } c ? Fl(Fl(Fl(Fl(Fl(st, c.X), c.Y), c.Width), c.Height), c.Depth) : st;
                        line.Append($"state {st:x16} dir {(geometry.RootDirection(person) is { } rd ? Fl(0, rd) : 0):x16}");
                    }
                    catch (Exception e) { line.Append($"error {e.GetType().Name}"); }
                    o.WriteLine(line.ToString());
                    person[PersonData.CurrentOutfit] = savedOutfit;
                    person[PersonData.HandGestureLeft] = savedGesture;
                }
                try
                {
                    var meshes = geometry.BuildHeadMeshes(person, 1, 0, Elevation, new LotCamera(0, 64, 64));
                    ulong Bytes(ulong hash, byte[] data) { foreach (var b in data) hash = unchecked((hash ^ b) * 1099511628211UL); return hash; }
                    var ph = Bytes(14695981039346656037UL, SimPortrait.FaceBitmap(meshes));
                    var icon = SimPortrait.SpeechIcon(meshes, 24);
                    ph = Bytes(ph, icon.Rgba);
                    ph = Bytes(ph, SimPortrait.PieHeadPreview(meshes, 10, 5, 1));
                    ph = Bytes(ph, SimPortrait.PieHeadPreview(meshes, -20, 15, 2));
                    var withPortraits = SimPortrait.WithPortraits(IffFile.Open(path), meshes);
                    foreach (var id in new ushort[] { 2002, 2003, 2004, 2005, 2006 })
                        ph = Bytes(ph, withPortraits.Find(ResourceType.Parse("BMP_"), id) is { } chunk ? chunk.Data.ToArray() : []);
                    o.WriteLine($"{name} p{person.Id} portrait {icon.Width}x{icon.Height} {ph:x16}");
                }
                catch (Exception e) { o.WriteLine($"{name} p{person.Id} portrait error {e.GetType().Name}"); }
                var anchor = geometry.ResolveAnchorBoneAvatarPosition(person, "R_HAND");
                var strides = geometry.LocomotionStrides(person, "a2o-walk");
                var plumbob = AvatarSceneGeometry.PlumbobColor(1, person[Motive.Mood] == 0 ? 0 : 50);
                o.WriteLine($"{name} p{person.Id} anchor {V(14695981039346656037UL, anchor):x16} strides {(strides is { } sv ? Fl(Fl(0, sv.MarkerOneStride), sv.MarkerTwoStride) : 0):x16} plumbob {plumbob.R},{plumbob.G},{plumbob.B}");
            }
        }
        o.WriteLine($"handprop {geometry.HasHandPropMesh(1)}");
    }
}
