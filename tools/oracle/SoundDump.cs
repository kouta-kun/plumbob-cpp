// The sound bank and HIT VM over every name in the game. Mirrors sound_dump.cpp.
// Writes the names it found to names.txt, which the C++ side reads.
using System.Reflection;
using SimsEngine.Formats;

internal static class SoundDump
{
    private static ulong h;
    private static StreamWriter O = null!;
    private static string session = "";
    private static void Init() => h = 14695981039346656037;
    private static void Byte(byte v) => h = unchecked((h ^ v) * 1099511628211);
    private static void A(long v) { for (var i = 0; i < 8; i++) Byte((byte)(v >> (8 * i))); }
    private static void F(float f) => A(float.IsNaN(f) ? 0x7fc00000 : BitConverter.SingleToInt32Bits(f));
    private static void S(string? s) { if (s is null) { A(-1); return; } var b = System.Text.Encoding.UTF8.GetBytes(s); A(b.Length); foreach (var v in b) Byte(v); }
    private static readonly Dictionary<string, ulong> Files = new(StringComparer.Ordinal);

    // Decoded audio is large, so each file is digested once and removed at once.
    private static string Audio(string relative)
    {
        var path = Path.Combine(session, Path.GetFileName(relative));
        if (File.Exists(path))
        {
            var d = 14695981039346656037UL;
            foreach (var v in File.ReadAllBytes(path)) d = unchecked((d ^ v) * 1099511628211);
            Files[relative] = d;
            File.Delete(path);
        }
        return Files.TryGetValue(relative, out var found) ? found.ToString("X16") : "-";
    }

    private static string R(SoundResolution? r)
    {
        if (r is null) return "null";
        var relative = r.RelativePath.StartsWith(session, StringComparison.Ordinal) ? r.RelativePath[session.Length..] : r.RelativePath;
        return $"{relative} {r.Group} {BitConverter.SingleToInt32Bits(r.Duration)} {(r.IsLoop ? 1 : 0)}{(r.IsPositionalObjectTrack ? 1 : 0)}{(r.IsPlaylist ? 1 : 0)} " +
               $"{BitConverter.SingleToInt32Bits(r.PitchScale)} {BitConverter.SingleToInt32Bits(r.VolumeScale)} {r.TrackId ?? -1} {BitConverter.SingleToInt32Bits(r.SourceRateScale)} {Audio(r.RelativePath)}";
    }

    private static void Try(string name, Action a) { try { a(); } catch (Exception) { O.WriteLine($"{name} ERR"); } }

    private static object Field(object o, string name) => o.GetType().GetField(name, BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(o)!;

    public static void Run(StreamWriter output, string game, string sessionDirectory, string namesPath)
    {
        O = output;
        session = Path.GetFullPath(sessionDirectory) + Path.DirectorySeparatorChar;
        var bank = new SoundBank(game, session.TrimEnd(Path.DirectorySeparatorChar));
        typeof(SoundBank).GetField("random", BindingFlags.Instance | BindingFlags.NonPublic)!.SetValue(bank, new Random(1234));

        var names = new SortedSet<string>(StringComparer.Ordinal);
        foreach (var field in new[] { "eventMappings", "fullEventMappings", "patchesBySymbol" })
            foreach (var key in ((System.Collections.IDictionary)Field(bank, field)).Keys) names.Add((string)key);
        foreach (var t in ((Dictionary<int, HotTrackDef>)Field(bank, "hotTracks")).Values) names.Add(t.Symbol);
        foreach (var extra in new[] { "buy", "build", "nhood", "live", "load", "credits", "setambience_beach", "setambience_park", "setambience_downtown", "setambience_magictown", "setambience_outdoors", "station_country", "station_rock", "station_classical", "station_latin", "piano", "nothing_at_all" })
            names.Add(extra);
        names.RemoveWhere(n => string.IsNullOrWhiteSpace(n) || n.Contains('\n') || n.Contains('\r'));
        File.WriteAllLines(namesPath, names);
        O.WriteLine($"names {names.Count}");

        foreach (var name in names)
        {
            Try(name, () =>
            {
                var mapping = bank.GetEventMapping(name);
                var track = bank.GetTrackForEvent(name);
                O.WriteLine($"N {name} vox={(bank.IsDemographicVoxEvent(name) ? 1 : 0)} killed={bank.GetKilledTrackSymbol(name)} mode={bank.GetMusicMode(name) ?? -1} " +
                            $"map={(mapping is null ? "-" : $"{(int)mapping.Action},{mapping.TrackId ?? -1},{mapping.MusicMode ?? -1}")} track={(track is null ? "-" : $"{track.TrackId},{track.Symbol},{track.Group},{track.InitialVol},{track.DuckPriority},{track.InitialPatchId},{track.EntryOffset ?? -1}")}");
            });
            Try(name, () => { O.WriteLine($"R {R(bank.Resolve(name))}"); O.WriteLine($"R {R(bank.Resolve(name))}"); });
            if (bank.IsDemographicVoxEvent(name))
                foreach (var code in "kfm")
                    Try(name, () => O.WriteLine($"V {R(bank.ResolveVoice(name, code))} | {R(bank.ResolveVoice(name, code, 1))}"));
        }
        for (var skill = 0; skill <= 10; skill++)
        {
            var s = skill;
            Try("piano", () => O.WriteLine($"P {R(bank.Resolve("piano", s))}"));
        }

        var shared = bank.CreateVm((a, b) => a * 31 + b, new Random(99));
        long voice = 1;
        var count = 0;
        foreach (var name in names)
        {
            var track = bank.GetTrackForEvent(name);
            if (track is null) continue;
            Try("vm " + name, () =>
            {
                var vm = bank.CreateVm((a, b) => a * 31 + b, new Random(7));
                Init(); Drive(vm, track, name, 30, ref voice); O.WriteLine($"T {name} {h:X16}");
            });
            Try("shared " + name, () => { Init(); Drive(shared, track, name, 3, ref voice); if (++count % 40 == 0) shared.Reset(); O.WriteLine($"S {h:X16}"); });
        }
        bank.Dispose();
    }

    private static void Drive(HitVm vm, HotTrackDef track, string name, int steps, ref long voice)
    {
        var thread = vm.StartTrack(track, 5, 2, 3, 4, name);
        A(thread is null ? -1 : thread.InstanceId);
        var live = new Queue<(int Thread, long Voice)>();
        for (var i = 0; i < steps; i++)
        {
            foreach (var command in vm.DrainCommands())
            {
                switch (command)
                {
                    case HitStartVoiceCommand c:
                        A(1); A(c.ThreadId); A(c.TrackId); A(c.PatchId); S(c.Group); A(c.IsLoop ? 1 : 0); F(c.Gain); F(c.Pan); F(c.PitchScale); A(c.SourceObjectId); A(c.IsPositionalObjectTrack ? 1 : 0); S(c.EventName); S(c.Bank?.Name);
                        vm.BindVoice(c.ThreadId, voice); live.Enqueue((c.ThreadId, voice)); voice++;
                        break;
                    case HitUpdateVoiceCommand c: A(2); A(c.ThreadId); A(c.VoiceId); F(c.Gain); F(c.Pan); F(c.PitchScale); break;
                    case HitStopVoiceCommand c: A(3); A(c.ThreadId); A(c.VoiceId); break;
                    case HitChainPatchCommand c: A(4); A(c.ThreadId); A(c.VoiceId); A(c.PatchId); S(c.Bank?.Name); break;
                    default: A(5); break;
                }
            }
            vm.StepTicks(1 + i * 3);
            if (i % 4 == 3 && live.Count > 0) A(vm.OnVoiceEnded(live.Dequeue().Voice) ? 1 : 0);
            if (i == 11) vm.SetSimulationPaused(_ => true, true);
            if (i == 13) vm.SetSimulationPaused(_ => true, false);
            if (i == 17) vm.SetGlobalRegister(0x7c, 700);
            A(vm.ActiveThreadCount); A(vm.MainDuckPriority); A(vm.CurrentTick);
            if (thread is not null && vm.GetThread(thread.InstanceId) is { } t)
            {
                A(t.Pc); A(t.LoopPoint); A(t.WaitUntilTick); A(t.WaitingForSample ? 1 : 0); A(t.Killed ? 1 : 0);
                foreach (var r in t.Registers) A(r);
            }
        }
    }
}
