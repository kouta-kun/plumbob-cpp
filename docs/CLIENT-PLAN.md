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

Stage 1 is done. `build-release/SimsSDL --scene <dir/scene.json> --png out.png` draws the lot.

Stage 2 is done as far as a still lot can test it. The surroundings (`Core/LotSurroundings.cpp`) and the window
(wheel zoom, right or middle drag, arrow keys, Ctrl +/-/0, fullscreen) are in. Ten exported lots at two zooms, plus
the test lot, give the same pixels as the C# client, and so does the window after zooming and dragging. Arrow keys,
UI scale keys and fullscreen have not been tested.

Moved on, because only a live game exercises them: censor boxes, placement grids and ghosts, click picking. The
sprite atlas is a speed measure and waits until there is a frame time to improve.

Not ported from `GPU.cs`: shader hot reload, plugin pipelines, pipeline pre-warming, the upload buffer pool,
texture sharing by content, Direct3D and Metal. Basement and see-through avatar drawing has not been compared.

To compare: export a lot with `printf '{"op":"scene"}\n{"op":"quit"}\n' | SimsSimulation GAME WORKSPACE --serve DIR
HOUSE`, then render `DIR/scene/scene-1.json` with both clients under `xvfb-run` with the same options.

## Lot enhancements

More than 2 stories and basements are not in the original game and are gated off
(`LotGeometry::LotEnhancements`). Do not port their floor selector or basement mode. Lots that already have them
still load.

## Stage 3

Done (2026-12-16), as far as a client without an interface goes. A house runs in the client with the simulation
built in (`--game --workspace --house`): Sims move, lighting follows the clock, censor blocks show.

Controls: right click selects a Sim or centres on a tile, right drag and the screen edges scroll, wheel or +/- zoom,
`[` `]` rotate, `w` walls, Home/End cycle walls down, cutaway, up and roofs, PageUp/PageDown storeys, Space the next
Sim, `0`/`p`/`1`-`3` speed, Enter presses a dialog's first button (dialogs are only printed to the terminal).

Script commands: `wait`, `waitfor scene`, `zoom`, `key`, `pan`, `move`, `moveground`, `centerground`, `rightclick`,
`rightclicksim`, `rightdrag`, `shot`, `quit`.

Compared with the C# client on the C++ server, paused: camera rotation, wall modes, roofs, storeys, cutaway, clicks
and censor blocks give identical pixels. Jumping to the next Sim lands 1 pixel off (C# centres twice). While running,
the two differ by chance events and timing. `tools/` has no comparison script yet.

Deliberately unlike C#: after a dialog the chosen speed is restored, not the `--speed` value; a cutaway change loads
the whole scene (C# applies a delta); after a change of storey the cutaway follows the pointer without it moving.

Moved to later stages: left click and the pie menu (4), drawn dialogs, Sim portraits and the panel (4), wall and
foundation picking, placement grids and ghosts (5).

Not tested: a real GPU and screen, frame time. Surroundings are rebuilt on every full scene, and each animation
frame allocates its mesh buffer and sorts the whole draw list; measure on real hardware before optimising.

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
- Fonts: use the game's own FFN bitmap fonts and do not port `TrueTypeFont.cs`, which only serves sharp (HD) text.
  Stage 4 ports `SimsBitmapFont` with its cap metrics (layouts use them even with sharp text off) and forces
  `SharpTextEnabled` and the `SharpText` option off; both default to on in C#.