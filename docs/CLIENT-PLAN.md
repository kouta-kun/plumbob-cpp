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

## Status (2026-12-16)

Stage 1 is done. `build-release/SimsSDL --scene <dir/scene.json> --png out.png` draws the lot. Against the C#
client on one exported lot the pixels are identical at medium and near zoom, also with `--no-lighting` and
`--no-ambient`. At `--zoom far --scale 1` 99.67% of the pixels the C++ client draws match, and the neighbouring
terrain is missing.

Moved from stage 1 to stage 2: the surroundings (`Core/LotSurroundings.cs`), the sprite atlas (a single frame never
uses it), censor boxes, placement grids and ghosts. Also not ported from `GPU.cs`: shader hot reload, plugin
pipelines, pipeline pre-warming, the upload buffer pool, texture sharing by content, Direct3D and Metal. The one
scene compared has no visible roofs, basement or translucent avatar, so that drawing code is untested.

Start stage 2 with `LotSurroundings`, then the window.

## Lot enhancements

More than 2 stories and basements are not in the original game and are gated off
(`LotGeometry::LotEnhancements`). Do not port their floor selector or basement mode. Lots that already have them
still load.

## Audio

The first build has no audio: skip `SDLAudioPlayer` and MP3 in stage 4 and add them afterwards.

## Findings for later stages

From reading the C# source only; nothing here was run.

- Stage 4, HD off: most screens have a bitmap path, but these draw with the vector kit or code with no or partial
  fallback: the floor selector for more than 2 stories or a basement (not needed: gated off, see below),
  saves chooser chrome, build foundation and roof controls (`RoofShapeIconArt`), options steppers and value wells,
  neighborhood banner bar and its Mods/Neighborhoods buttons, buy mode plugin category icon. These need
  replacement bitmap or plain drawing. The reference for comparison is the C# client with sharp text off (it
  defaults to on). Many constructors build vector images even when unused; drop those calls.
- Stage 4, MP3: the C++ engine has no MP3 decoder (XA and UTK are ported). C# uses NLayer, with streaming for long
  tracks (`SDLAudioPlayer.cs`). Targets include PS2, Dreamcast and big-endian PowerPC, so put it behind a small
  decoder interface. From a web survey (2026-12-16): start with minimp3 or its wrapper dr_mp3 (float, CC0 /
  public domain, no published port to those consoles found) and time it on the hardware; libmad is fixed point
  with PS2 and GameCube/Wii ports but is GPLv2+; Helix does not build on MIPS, SH or PPC as forked.
- Stage 6, fonts: `TrueTypeFont.cs` does cmap 4/12, composite glyphs, `kern` format 0, an 8-sample rasterizer with
  its own gamma, and no hinting; bold "erode" and bitmap fallback matter to the look. Porting it (about 1,000
  lines) keeps the output; `stb_truetype` needs that logic around it and rasterizes differently.
