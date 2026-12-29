# SimsSimulation

**Upstream origin:** `plumbob-upstream/native/SimsSimulation/`, namespace `SimsSimulation`. Library `sims_simulation`
(everything but `Program.cpp`) and the executable `SimsSimulation`, the headless server.

It is the lot host between the engine and a client:

- `SimulationServer.*`: the running session. It takes JSON requests (`op`) and answers, over a line protocol or in
  process. `SimulationServer::Step` advances it.
- `SceneExporter.*`: turns the world into a scene (sprites, meshes, pictures) for a renderer. `SceneExporter.Build.cpp`
  is one very large function that mirrors C# `LotBuilder.cs` `Build`, local functions as lambdas in the same order, so
  that changes can be carried across side by side.
- `AvatarSceneGeometry*`, `AvatarAnimations`, `SimPortrait`, `HouseholdAppearance*`, `SimOutfits`: Sims' meshes and looks.
- `ObjectCatalog*`, `*CatalogPage`, `PanelImages`: buy and build mode pictures.
- `Neighborhoods`, `NeighborhoodEdits`, `NeighborhoodExport`, `ProfileBootstrap`, `WorldBootstrap`: profiles, the map,
  opening a lot.
- `InMemorySessionAssets`: the "files" of an exported scene, held in memory.

## Differences from upstream

Not ported (authoring and audit tools, run from the command line upstream): `AnimationAuthor`, `ObjectAuthor`,
`OutfitAuthor`, `OutfitMesh`, `TsoInventory`, `InstalledFiles`, `InteractionCensus`, `InteractionOutcomeSweeper`,
`PluginChecks`, `PluginWorld`.

No C# counterpart: `ArtPictures`, `CatalogPictures`, `SceneExporter.Bake.cpp` (pictures made ahead for the PS2 disc).

Split differently: `SceneExporter.*` and `AvatarSceneGeometry.*` have more `.cpp` files than the C# has partials.
`SimulationServer.SaveState.*`, `ServerRequest.hpp` and `ExporterCache.hpp` hold types the C# nests in other files.

Behaviour: `Parallel.For` loops are serial; `SceneExporter` can store art at half size (`HalfArt`, PS2); the server can
drop save slot copies (`SimulationServer::SlotCopies`, PS2). The line protocol itself is unchanged.

[SIMULATION_PORT.md](SIMULATION_PORT.md) holds conventions specific to this layer (anonymous JSON objects,
`AsyncLocal`, record field order). Its status table is from before the port finished.

## Plugins

`SimsPluginApi/PluginApi.hpp` mirrors `native/SimsPluginApi/PluginApi.cs` (API version 6). `SimsSimulation/PluginHost.hpp`
is a stub: no code pack is loaded. The design for loading native libraries is in [PLUGINS.md](PLUGINS.md). Upstream's
bundled packs (`native/Plugins/`: CcBrowser, Lighting, Seasons, SmartFreeWill and later additions) are not ported.
`SimsPluginApi/PlumbobUI.cs` came after `UPSTREAM_COMMIT`.
