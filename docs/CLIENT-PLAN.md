# SimsSDL port plan (phase 3)

Planned 2026-12-16, not started. Line counts are C# source and approximate. Until the C++ client can do a job,
`tools/play.sh` (C# client, C++ server) is the way to play.

## Ground rules

- `PORTING.md` applies. New code in `SimsSDL/`, same file and member names.
- The client links `SimsSimulation` and uses it in process: `DirectAnimationSink`, `LineChannel` input and
  `InMemorySessionAssets` already exist in the C++ server. No JSON between client and server for animation, so no
  message size limit and no child process.
- SDL3 headers are used directly (`Interop/Sdl3Native.cs` is not ported). Shaders are the existing `.spv` files.
  `SpirvReflection.cs` is ported: `GPU.cs` uses it when loading shaders. stb_image / stb_image_write replace the
  NuGet packages.
- Each stage ends with a build the user can run, compared against the C# client under `xvfb-run`.
- One stage (or part of one) per session, committing as files land; `PROGRESS.md` records where to resume.

## Stages

| # | What | Main sources | Lines | You can then |
|---|---|---|---|---|
| 1 | Still picture of a lot | `GPU`, shader loading, `Core/LotScene`, `Core/SceneModels`, `LotRenderer` + lot pass, geometry, sprite atlas, the `--scene --png` part of `Program` | 10k | render an exported lot to PNG |
| 2 | Window and full lot drawing | SDL window and input, environment passes, roofs, surroundings, upscaling, weather, cursors | 9k | open a lot, pan, zoom, rotate |
| 3 | Live lot | in-process `SimulationBridge`/`Host`, `LiveController` (core, camera, pointer, events), picking, `InputScript` | 18k | watch Sims move, script tests |
| 4 | Playing | fonts and bitmaps, `LiveUI`, gameplay panel, pie menu, dialogs, audio | 20k | play with the original panel and sound |
| 5 | Buy and build | buy/build overlays, catalog, brushes, placement, roofs tool | 12k | furnish and build |
| 6 | Everything else | neighborhood screen, families and outfits, saves, options, camera, album, install locator | 22k | the whole game |

About 90k lines in all. `InputScript` comes in stage 3, ahead of its place in the code, because every later stage is
tested with it.

## Left out (about 12k lines)

- Updater, shader hot reload, video recorder, web export, frame profiler.
- Mods screen, pack tool, plugin host and plugin panels. Content mounting code that the game needs to load at all
  stays; separating it from `ModManager` is part of stage 1.

## Dropped (about 7k lines)

HD vector interface and sharp text (`SvgIconRenderer`, `SimsVectorUiKit*`, `VectorBannerRenderer`): the user decided
(2026-12-16) to leave it out, because the target platforms have neither the resolution nor the compute for it. The
original bitmaps are used.

## To check at the start of the stage concerned

- Stage 1: that the C# `--scene` mode works on a lot exported by the current server (it is the reference picture).
- Stage 4: that every screen has a bitmap path when the HD interface is off; some may draw with the vector kit
  unconditionally, and those parts then have to be ported.
- Stage 4: whether the engine's audio decoding covers MP3 (C# uses NLayer); if not, vendor a small decoder.
- Stage 6: whether `TrueTypeFont.cs` is worth porting or `stb_truetype` does the job (decide in stage 4 if text
  needs it there).
