# SimsSDL: the client

**Upstream origin:** `plumbob-upstream/native/SimsSDL/`, namespace `SimsSDL`. Needs SDL3; without it CMake builds only
the server, tools and tests.

| Library / program | Contents |
|---|---|
| `sims_sdl_content` | Reading the game's art and text, and the overlays, so they can be tested without a window (the list is in `CMakeLists.txt`; a new file of this kind must be added there) |
| `sims_sdl` | Renderer, controller, everything else under `SimsSDL/` (globbed) |
| `SimsSDL` | `Program.cpp`: options and the window loop |

## How it fits together

- `LiveController.*` is the game as the player drives it: input, camera, modes. It shows either the neighbourhood map or
  a house; to change, it sets `Next` and the program makes a new controller.
- `Client/SimulationBridge` runs `SimulationServer` in the same process, on its own thread by default. With
  `LiveOptions::InlineBudget` (`--inline <ms>`; the PS2 always) the render loop steps it instead and
  `Client/DirectState` reads the world directly, with no state messages.
- `LotRenderer.*` draws the lot. It is written against SDL_GPU. `GL1Macros.hpp` redirects those calls to `GL1.cpp` when
  the fixed-function renderer is active; `ps2/gs.cpp` implements the same interface for the PS2.
- `UI/` holds one overlay per part of the interface (`UIOverlay.hpp`: layers drawn first to last, input last to first).
- `InputScript` drives the client from a text file (`--script`), which is how changes are checked without a player.

## Differences from upstream (at `UPSTREAM_COMMIT`)

Not ported:

- Audio (`SDLAudioPlayer`, no MP3 decoder).
- Sharp text and the vector interface (`SimsVectorUiKit*`, `SvgIconRenderer`, `VectorBannerRenderer`, `TrueTypeFont`).
- Screens: help, budget, credits, camera and photo album, cheat console, phone chooser, install locator (so `--game` is
  required), mods, sound options, plugin panels.
- Packs and mods (`ModManager`, `PackTool`, `ContentMount`, `Pack*`), updater, save importer, web export, video
  recorder, profiler, shader hot reload, Direct3D and Metal paths.
- `Interop/Sdl3Native.cs`: SDL3 headers are used directly.
- In the renderer: sprite atlas, frame upscaling (FSR), plugin passes; `LotRenderer.EnvironmentPasses`, `Roofs`,
  `SurfaceInfo` have no files of their own here.

Arranged differently:

- `LiveController`: `.EditingState`, `.Options`, `.PieMenu`, `.Saves` are C++-only splits. The C# `KeyboardAndCamera`,
  `PointerAndScriptView`, `SimulationEvents`, `OverlaysAndCheats`, `LotCurtain` and `FoundationPreview` partials have no
  file of their own; what was ported of them is inside the others.
- C++ only: `UI/UIOverlay`, `UI/UIDraw`, `UI/SpeedControlOverlay`, `Core/CachedPow`, `Core/LotZoom`,
  `Core/PlacementTooltip`, `Core/SceneAnimation`, `Client/DirectState`, `GL1*`, `Gamepad.hpp`.

Behaviour: after a dialog the chosen speed is restored (not `--speed`); a cutaway change loads the whole scene instead of
applying a delta.

Each `.cpp`'s top comment says what its C# source was and what was left out; keep doing that.
[CLIENT-PLAN.md](CLIENT-PLAN.md) and [HANDOFF.md](HANDOFF.md) record how it was ported and list things never tested.
