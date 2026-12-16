// The messages HitAudioRuntime sends for the sound events listed in names.txt. Mirrors audio_dump.cpp.
// Tick is left out: it runs on the wall clock.
using System.Reflection;
using System.Text.Json;
using SimsSimulation;

internal static class AudioDump
{
    private static object Field(object o, string name) => o.GetType().GetField(name, BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(o)!;
    private static void SetField(object o, string name, object value) => o.GetType().GetField(name, BindingFlags.Instance | BindingFlags.NonPublic)!.SetValue(o, value);

    public static void Run(StreamWriter o, string game, string work, string namesPath)
    {
        var names = File.ReadAllLines(namesPath);
        var profile = Path.Combine(work, "profile");
        Directory.CreateDirectory(profile);
        var muted = false;
        void Write(object message)
        {
            if (!muted) o.WriteLine(JsonSerializer.Serialize(message));
        }

        HitAudioRuntime Open(string? install, string session, string settings)
        {
            var audio = new HitAudioRuntime(Path.Combine(work, session), settings, Write, install);
            SetField(Field(audio, "soundBank"), "random", new Random(1234));
            if (audio.GetType().GetField("hitVm", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(audio) is { } vm)
                SetField(vm, "rng", new Random(1234));
            return audio;
        }

        foreach (var (install, label) in new[] { (game, "game"), (null, "mock") })
        {
            o.WriteLine($"--- {label}");
            var audio = Open(install, label, profile);
            for (var i = 0; i < names.Length; i += label == "game" ? 1 : 5)
            {
                var name = names[i];
                if (name.StartsWith("setambience_", StringComparison.OrdinalIgnoreCase)) continue;
                var owner = (short)(i % 9);
                audio.SuppressActiveDuplicates = label == "mock" && i % 2 == 0;
                bool result;
                switch (i % 4)
                {
                    case 0: result = audio.Play(name); break;
                    case 1: result = audio.Play(name, i % 8 == 1 ? -5 : (int?)owner); break;
                    case 2: result = audio.PlayForSimulationObject(name, owner, i % 3 != 0, i % 5 != 0); break;
                    default: result = audio.PlayForSimulationObject(name, owner, true, true, "mfkp"[i % 3], i % 7); break;
                }
                o.WriteLine($"{i} {result} {audio.ActiveVoiceCount}");
                if (i % 13 == 0) audio.SetSimulationPaused(true);
                if (i % 13 == 5) audio.SetSimulationPaused(false);
                if (i % 41 == 0) audio.SetSimulationSpeed((i / 41) % 4);
                if (i % 17 == 0) audio.End(i / 2);
                if (i % 29 == 0) audio.StopResource(owner, name);
                if (i % 53 == 0) audio.RemoveOwner(i % 9);
                if (i % 97 == 0) audio.SetVolume(new[] { "fx", "VOX", "Music", "ambience" }[(i / 97) % 4], (i % 11) / 10f);
                if (i % 101 == 0) audio.SetPaused(true);
                if (i % 101 == 3) audio.SetPaused(false);
                if (i % 211 == 0) audio.SetMusicModeActive(true);
                if (i % 211 == 100) audio.SetMusicModeActive(false);
                if (i % 307 == 0) audio.StopGroup("MUSIC");
                if (i % 401 == 0) audio.StopModeMusic();
                // Kept under the voice limit: which voice is stolen depends on how long each was paused.
                if (i % 59 == 0) audio.Reset();
            }
            // Voice stealing, with nothing paused.
            audio.Reset();
            audio.SuppressActiveDuplicates = false;
            for (var i = 0; i < names.Length && i < 2000; i += 3)
                if (!names[i].StartsWith("setambience_", StringComparison.OrdinalIgnoreCase))
                    o.WriteLine($"full {i} {audio.Play(names[i], i % 9)} {audio.ActiveVoiceCount}");
            // A blocking dialog lets short sounds that just started play on.
            audio.Reset();
            audio.SetSimulationPaused(false);
            foreach (var i in new[] { 100, 101, 102, 2000, 2001 }) audio.PlayForSimulationObject(names[i], 4, true, true);
            audio.SetSimulationPaused(true, true);
            audio.PlayResource("", 3, "object_break", false);
            o.WriteLine(JsonSerializer.Serialize(audio.State()));
            try { audio.SetVolume("none", 1); }
            catch (ArgumentException) { o.WriteLine("argument-error"); }
            audio.Enable(false);
            o.WriteLine($"disabled {audio.Play("ui_click")}");
            audio.Enable(true);
            audio.Dispose();

            // The ambience draws unseeded random numbers, so only which clips it starts is compared.
            muted = true;
            var lots = Open(install, label + "-lots", "");
            foreach (var house in new short[] { 1, 25, 28, 46, 90, 5 })
            {
                var played = lots.PlayLotAmbience(house);
                var voices = ((System.Collections.IDictionary)Field(lots, "activeVoices")).Values.Cast<HitAudioRuntime.VoiceInstance>()
                    .Select(v => $"{v.Name} {v.File} {v.Group} {v.IsLoop} {v.OwnerId}");
                o.WriteLine($"{house} {HitAudioRuntime.LotAmbienceEvent(house)} {played} {string.Join(";", voices)}");
            }
            lots.Dispose();
            muted = false;
        }
        o.WriteLine(File.ReadAllText(Path.Combine(profile, "Settings", "audio.json")));
        foreach (var d in new[] { 0f, 4f, 5f, 6f, 20f, 39.9f, 40f, 90f }) o.WriteLine(HitAudioRuntime.AttenuationGain(d).ToString(System.Globalization.CultureInfo.InvariantCulture));
    }
}
