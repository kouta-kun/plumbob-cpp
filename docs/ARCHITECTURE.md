# Architecture

## Layers

```
SimsSDL (window, input, renderer, interface)      ps2/ (PS2 window, GS renderer, runtime)
   │  Client/SimulationBridge: same process            │ compiles SimsSDL and everything below
SimsSimulation (server session, scene export, catalogs, neighbourhoods)
   │
SimsEngine (file formats, content, lot geometry, SimAntics VM)
   │
Base (stand-ins for .NET)
```

Each layer is a static library that depends only on the ones below: `plumbob_base`, `sims_engine`, `sims_simulation`,
`sims_sdl_content`, `sims_sdl`. The split and the names are upstream's, except `Base/`.

## One frame

1. `LiveController` turns input into requests (JSON objects with an `op`) for `SimulationServer`.
2. The server advances the `SimulationWorld` and answers. By default it runs on its own thread; with an inline budget
   the render loop steps it and `DirectState` reads the world.
3. `SceneExporter` produces the scene: sprites, meshes and pictures, kept in `InMemorySessionAssets`. A full scene is
   made on a lot or view change; animation frames are handed over directly (`DirectAnimationSink`).
4. `LotRenderer` draws the scene through SDL_GPU, `GL1` or the PS2's `gs.cpp`; `UI/` overlays draw on top.

The headless `SimsSimulation` executable serves the same requests over a line protocol.

## Ideas that cross layers

- **The C# is the specification.** Code keeps upstream's shape so changes can be carried over, and output is compared
  byte for byte. Cleaning up or redesigning ported code breaks both.
- **Order matters.** Collection enumeration, sort stability, argument evaluation, float fusing and integer promotion all
  differ between C# and C++ ([`../PORTING.md`](../PORTING.md)).
- **Lifetimes are long.** The world never frees removed objects, and caches keyed by address stand for C# weak tables.
- **Three memory classes of target:** desktop, ~1 GB handhelds, 32 MB PS2. Shared code serves all three; PS2-only paths
  are under `_EE` or behind options such as `SceneExporter::HalfArt`.
