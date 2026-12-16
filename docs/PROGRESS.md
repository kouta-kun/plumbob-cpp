# C++ port progress

Branch `cpp-port` (local, not pushed). Update this file whenever a task is finished. Last update: 2026-12-16 (server ported; phase 2 gate passes).
Detail for the current layer: `docs/SIMULATION_PORT.md`. Plugin design: `docs/PLUGINS.md`. Rules: `PORTING.md`.

## How to verify
- Build and test: `cmake -S . -B build -G Ninja && ninja -C build && ctest --test-dir build`
  (set `SIMS_GAME_DIR` to the game folder to include the game-data tests).
- Differential check against the C#: `tools/oracle/compare.sh` (modes text, game, lots, content, world, roofs,
  sound, sim). `SIM_TICKS=n`, `SIM_HOUSE`, `SIM_TRACE`, `SIM_PROBE` tune the `sim` mode.
- Server: `tools/oracle/serve_gate.sh <game>` replays the `serve_script*.jsonl` protocol scripts into both
  servers and compares every non-audio message and scene file. It builds scratch copies with the wall-clock paused
  ticks off; with them on, not even two C# runs agree.
- Game folder: `/srv/files/Games/The Sims Legacy Collection` (read-only; run under `bwrap --dev-bind / / --ro-bind`).
- Rules from the user: work sequentially, no subagents unless asked; commit locally only, never push.

## Completed

- C# client on the C++ server (2026-12-16): with `SIMS_CPP_SERVER` set to the server executable, SimsSDL runs it as a
  child process (`Client/ExternalSimulationServer.cs`) for both the lot server and the frontend audio server;
  `tools/play.sh GAME` builds both and starts the game. Checked under Xvfb with `--script`, against the in-process
  client: lot load, live play, buy/build screens, save, neighborhood screen, open a lot, leave it, open another,
  move-in refusal. Sound output not heard (dummy driver); mods/packs not tried (they are mounted to disk for the child).
  An animation frame costs 4.2 ms in C++ against 1.7 ms in C# (headless, house 5): a later optimisation.
- [x] Phase 0: CMake, Base library (collections with .NET order, text, numbers, paths, files), test setup.
- [x] Phase 1: SimsEngine (formats, content, world, SimAntics VM, routing, save/load, menus, wardrobe).
  Verified byte-identical to the C# in all oracle modes, including `sim` (every saved house, 200 and 1500
  ticks) and under ASan/UBSan. Bug found by it: swapped `FootprintBounds` fields.
- [x] Plugin API headers `SimsPluginApi/PluginApi.hpp` (version 6) and `docs/PLUGINS.md`.
- [x] `Base::Json` (System.Text.Json-compatible parser/writer) with tests.
- [x] SimsSimulation leaf classes: AtomicSaveCommitter, AutonomyHost, AvatarCoordinates, BitmapCodec,
  DirectPackOverlay, EntityTransform, FamilyBudget, LotCamera, MenuTextSources, NeighborhoodFamilies,
  Neighborhoods, SceneDepth, SceneLighting, SimCareerCatalog, TerrainColors, TravelFilter.
- [x] `Base/Numerics.hpp`: Vector2/3, Quaternion and Matrix4x4 operations, float-exact against .NET 9 (FMA placement
  found empirically; documented in PORTING.md). The pose sampler keeps its own non-fused lerp (`SampledLerp`);
  the `world` oracle mode caught the mix-up. `Matrix4x4.Invert` is not ported yet (only OutfitMesh needs it).
- [x] `Base::DotNetSort` (exact copy of .NET's introsort for `List.Sort(Comparison)`), `Base::Zlib` (system zlib),
  SpriteArt. New oracle modes `sort` and `leaf` (the `leaf` mode compiles simple C# SimsSimulation files straight
  into the oracle project via `<Compile Include>`): both identical to the C#.
- [x] `Base::Sha256`, and AvatarAnimations (catalog of every BCF/CMX clip, root motion, sound events, the animation
  tables Populate fills). The C# weak per-registry caches are dropped (only the content-keyed ones are kept); work
  is sequential instead of Parallel.For. New oracle mode `anim` (169k lines: every clip, table and walk) identical.

## Notes for the next task
- **Dependency map: see `docs/DEPENDENCIES.md`** (file-level order and cycles for all of SimsSimulation, member-level port batches for
  SceneExporter and AvatarSceneGeometry, the .NET services each area needs, and the size of SimsSDL, the plugins and the tests).
  Read it before choosing the next task; it supersedes the order given elsewhere in this file where they differ.
- Scale check (read, not started): AvatarSceneGeometry (2.5k) and the 11k-line SceneExporter are one tangle: scene
  records (Mesh, SceneSprite, ZoomImage...) are serialised by System.Text.Json with attribute rules
  (WhenWritingNull/Default, camelCase, JsonPropertyName) and edited as JsonNode/JsonElement, so each record needs a
  hand-written `ToJson` in the C# member order, and the C# JsonNode edits map to Base::Json. AvatarSceneGeometry also
  needs FanSeasons/FanRainwear, SceneExporter.Vertex/VertexArena, PresentationCharacter and SHA-1. Plan: port
  SceneExporter.cs records + Vertex/VertexArena first, then AvatarSceneGeometry in three slices (~800 lines each).
- [x] SceneExporter slice 1 (`SceneExporter.hpp/.cpp`): all scene record types with `ToJson` (C# property order, camelCase,
  WhenWritingNull rules), wall/shadow/junction/slot helper functions, `Base::ToBase64`, `Json::RawString`,
  `SceneLighting::ToJson`. New oracle mode `scene` (random records through the real C# serializer, 6.4k lines) identical.
  The oracle assembly is now named `SimsEngine.Tests` (so it sees the internals of SimsEngine and SimsSimulation, both
  referenced as projects); `compare.sh` uses `SimsEngine.Tests.dll`. The `<Compile Include>` trick is gone.
  Still to do in SceneExporter.cs: PlacementGhost/WallPaintGhost (JsonNode edits, InMemorySessionAssets), speech buffers
  (FarArchive), the shelter cache (needs Stories/ReadFloors/ReadWalls from other partials), ExportedLotScene,
  CutawaySceneDelta, DirectAnimationMesh/Frame records.
- [x] SceneExporter.Foundations (`SceneExporter.Foundations.cpp`; EmitFoundations, soil texture, lifts, `Stories`). Oracle mode
  `foundations` (24 random foundations x 4 camera orientations, ~1.1k lines) identical. `UpperFoundation` returns a
  `SameAsGround` flag because the C# returns the same object when nothing overhangs; it is not covered by the oracle yet.
- [x] SceneExporter.Roofs (`SceneExporter.Roofs.cpp`: siding/wall-face flattening, dormer composition, BMP average, board
  tinting, roof outline/shade tables). Oracle mode `roofs-images` (random pictures, 741 lines) identical.
- [x] Exporter batch 0 (dependency map order): lot array readers and wall-style helpers (`SceneExporter.WallsAndGhosts.cpp`:
  ReadArray/ReadWalls/ReadHeights/TerrainHeights/ReadGrass/ReadFloors, WallStyle0/1, WallPattern, ContainmentParent,
  HeadSlotTargets, ResolveObjectPosition, RotateCardinalOffset, SpriteDepth) and the cutaway masks
  (`SceneExporter.CutawayAndAnimation.cpp`: CutawayMatrix, CutawayProbeRoom, EdgeOwner, DynamicSpriteVisible, TerrainType,
  HeightAtArray, ElevationAt, ComputeCutawayMask, ApplyWallpaperCutawayRaise). Oracle mode `cutaway <game>` (every house, 344,426
  lines: array hashes, 40 random masks per level and orientation, probe rooms) identical; compare.sh runs it with a game.
- [x] InMemorySessionAssets (`InMemorySessionAssets.cpp`, test in SimsSimulationSmallTests) and the exporter caches
  (`ExporterCache.hpp`, `SceneExporter.LotBuilder.cpp`: CachedGroup/Sprite/DepthSprite, TrimTransientCaches, lowered-junction and
  architecture depth bytes) plus the sprite part helpers in `SceneExporter.WallsAndGhosts.cpp` (ReadDgrpPart, GetPartRgbaBytes,
  GetPartDepthBytes, PaletteFor, SoftenBakedRim, SplitVerticalWallTexture). Oracle mode `spriteparts <game>` (3,288 lines) identical.
  **Pitfall**: the caches key on the `IffFile` address (C# keeps the key object alive, so it can never be reused); a file that is
  freed and replaced at the same address would hit stale entries. Files owned by registries live all session, but code that
  creates temporary IffFiles (tests, oracle) must keep them alive.
- [x] SceneExporter.VoxelHull (`SceneExporter.VoxelHull.cpp`: BuildOrthoDepthMap, the 676-line hull/AO kernel with its local
  functions as lambdas). Oracle mode `voxel <game>`: six rounds of 20-80 stamps built from real objects, pixel digest identical.
- [x] SceneExporter.ThumbnailAo (`SceneExporter.ThumbnailAo.cpp`). ApplyWallSpriteAo/ApplyPropRootAo are checked by the
  `spriteparts` mode (now 3,328 lines, identical). **EmitThumbnailAmbientOcclusion (504 lines) has no oracle of its own**: it needs a
  SimulationWorld, so it is covered only once the `lotscene` mode runs `Build` with `lotThumbnail: true` (remember to include it).
- [x] ResolveWallTexture (`SceneExporter.WallsAndGhosts.cpp`): `spriteparts` mode extended with 400 random wall textures (322 files, dynamic
  wallpapers included); now 4,154 lines, identical.
- [x] Shelter cache, roof coverage queries, architecture fingerprint, lot FLRm/WALm material maps, PackVertices, artwork caches,
  speech-buffer check (`SceneExporter.Shelter.cpp`): new `shelter` oracle mode over all 81 houses (730 lines) identical. Pitfall again:
  the shelter and fingerprint caches key on `IffFile` addresses, so callers must keep lot files alive.
- [x] Animation state types and scene records (`SceneExporter.CutawayState.cpp` + header): Kept, AnimationState, VertexArena, SavedDoor,
  ObjectSpriteCacheKey/CachedObjectSprites, voxel-stamp/dynamic-flag/cutaway-room equality helpers, ExportedLotScene, CutawaySceneDelta,
  DirectAnimationMesh/Frame with ToJson. `scene` oracle extended (60 rounds of each record); 6,505 lines identical.
  `Kept.ShiftedSprites` uses pointer-keyed shared_ptr maps; revisit when Build is ported.
- [x] SceneExporter.SpriteModifiers (`SceneExporter.SpriteModifiers.cpp`): BuildPluginSpriteOverrides, CaptureGroupParts, Upscale2x*. `shelter` oracle
  now also runs a recording plugin modifier over every house at 4 camera orientations: 125,601 lines (54,847 captured parts) identical.
- [x] SceneExporter.Scenery (`SceneExporter.Scenery.cpp`) plus GetShadowParts: BuildSceneryPrototypes, eligibility rules, biome fallbacks. `shelter` oracle
  runs it on every house for 4 terrain types with and without the recording modifier (640 non-empty configurations): 360,280 lines identical.
  Fixed a latent mismatch: `IffChunk.Label` is never null in the C#, so the `?? CatalogString` fallbacks are unreachable.
- [x] Cutaway reuse and delta (`SceneExporter.CutawayState.cpp`): CutawayMaskMatches, CutawayChangesIgnoreWallsAndPortals, CommitCutawayDelta,
  LightingStamp, MixLightingTerm, IsPersonHiddenBehindClosedRoof. They work on `Kept`, so they get their oracle through the future `lotscene` mode.
  `Kept.Exported` is now a shared_ptr to the stored payload. Full `sims_tests`: 267 cases pass.
- [x] Ghosts (`SceneExporter.Ghosts.cpp`): WriteGhostAssetFiles, ResolveGhostSubtileRoom, AppendDgrpGhostSprites, FinalizeGhostObject, TryBuildPlacementGhost,
  TryBuildCursorGhost, TryBuildWallPaintGhost (local functions as lambdas; argument-order side effects sequenced). Compiled, no oracle of their own: they
  need a `Kept`, so `lotscene` covers them.
- [x] PlacementGhost / WallPaintGhost from a written scene file (`SceneExporter.SceneGhosts.cpp`). `scene` oracle now also runs 120 generated scene files
  through both (incl. missing-property exceptions): 6,745 lines identical.
- [x] AvatarSceneGeometry (`AvatarSceneGeometry.hpp`, `.cpp`, `.Poses.cpp`, `.Outfits.cpp`, `.Parts.cpp`, `.Build.cpp`; `Base::Sha1` with test):
  ResolveEffectiveParts, Build/BuildHeadMeshes, anchors, strides, skates/hand props/plumbob. New oracle mode
  `avatar <game>` (every Sim of every house x 18 outfits, Build in 4 views with plumbob, head meshes, censor/state hashes, anchor/strides):
  4,129 lines identical. Not covered: skate/hand-prop metadata files (absent from the game folder; only their error path runs).
  Caveat: per-person state and the registry instance table are keyed by address (C# weak tables); keep worlds/registries alive.
- [x] FanSeasonsGround (compiled; covered later by `lotscene`) and SimPortrait (`SimPortrait.cpp`; avatar oracle extended with face bitmap, speech icon,
  two pie-head previews and WithPortraits chunks for 217 Sims: 4,346 lines identical).
- [x] ObjectCatalog rendering half (`ObjectCatalog.Render.cpp/.hpp`: RenderedIcon, RenderedDialogPreview, RenderWallObject, GenerateProductSpeechIcon,
  FitSpeechImage; `catalogart` oracle over all 5,309 objects incl. FitSpeechImage at 3 sizes: identical). Catalog pages/plugin catalog objects still to port.
- Finding: Scenery (406 lines) cannot be ported on its own: it calls GetPartRgbaBytes/GetPartDepthBytes, ReadDgrpPart,
  CachedGroup, DynamicSpriteVisible, RotateCardinalOffset, SpriteDepth, CaptureGroupParts (+ DepthFrame/IndexedFrame,
  CapturedGroupObject and the plugin sprite-modifier types), which live in LotBuilder/SpriteModifiers. Port those
  shared sprite helpers first (read LotBuilder for their definitions), then Scenery, then the rest of LotBuilder.
- Next: the other SceneExporter partials, in the order of what they need ( Scenery 406,
  SpriteModifiers 246, VoxelHull 701, ThumbnailAo 650, CutawayAndAnimation 885, WallsAndGhosts 1538, LotBuilder 4869),
  then AvatarSceneGeometry (2.5k lines, the big one in the avatar group), then SimPortrait, HouseholdAppearance(+Preview),
  SimOutfits and SimAppearanceTransitionService. `AvatarAnimations::GetSharedIndex` / `ReadCatalog` are ready for them.
- OutfitMesh is only used by the outfit authoring tool; port it with OutfitAuthor, not now.
- Leaf C# files with no dependencies can be compiled into the oracle (`<Compile Include>` in `oracle.csproj`), which
  makes a differential test cheap.

- [x] SceneExporter.Build (`SceneExporter.Build.cpp`, `SceneExporter.JsonPayload.cpp`; C# LotBuilder.cs `Build`): ported as ONE function
  with the C# local functions as `[&]` lambdas in the same order, in 16 sections, plus `Export`/`Animation`/`AnimationDirect`/`CutawayDelta`
  and `BuildJsonScene`/`AnimatedJsonPayload` (wire format). State the C# `HeadSeekGeometryResolver` closure keeps after return lives in
  `HeadSeekClosure` (heap, shared_ptr capture). `lotscene` oracle mode (every house x 6 views: down twice with state reuse, cutaway, up, walls, lotThumbnail; scene JSON
  digest + every written file digest) is IDENTICAL to C# (486 scenes, ~1.1M files). Not covered yet: Animation/AnimationDirect/CutawayDelta
  and sprite-modifier plugins. Set SIMS_LOTSCENE_FULL=<house> to print one house's full JSON. Known deviations to check there: Kept.ShiftedSprites reuse not ported
  (values identical); SIMS_NATIVE_TRACE_SPRITE_GUID trace abbreviated; Parallel.For/ForEach loops are serial; `missingResources` uses `Base::CompareCulture` (Base/Culture.hpp: ASCII approximation of the ICU culture order, matched C# on all 81 houses); `foundation_dump` oracle updated for the tuple MeshVertexList.

- [x] HouseholdAppearance, HouseholdAppearancePreview, SimOutfits, SimAppearanceTransitionService, FloorArtworkChecks.
  Oracle mode `appearance <game> <workdir>` (every catalog, body strings, previews on disk and in memory, the wardrobe and
  pet dialogs of every Sim, 600 ticks of clothes changes per house; 5,222 lines) identical. Not covered: fan-made raincoats
  and umbrellas (none installed) and `FloorArtworkChecks` with a scene path.
  `AvatarSceneGeometry::Forget(person)` must be called before a temporary person is destroyed (the C# table is weak).

- [x] ObjectCatalog (page half), WallCatalogPage, FloorCatalogPage, SpecialBuildCatalogPage (`CatalogBitmap.hpp` holds the
  BMP writing the C# repeats). Oracle mode `catalogpages <game> <workdir>` (every page of every category, room and lot type,
  all build pages, 3,279 content-named pictures; 3,516 lines) identical.

## Pending (in order)
Milestone 1 (user, 2026-12-16): get as much of the game running as possible. The plugin host is stubbed (always "no
plugins"; run the C# side without plugins when comparing) and ported later. Exact 1:1 behaviour is not required
(user, 2026-12-16): do not chase small timing or voice-handling differences. The SDL client runs `SimulationServer`
in-process over a JSON line channel, so the server is on the critical path.
- [x] SimsSimulation: PanelImages (`panels` oracle mode).
- [x] SimsSimulation: RuntimeAdapters (`audio` oracle mode; `Tick` not compared, it runs on the wall clock).
- [x] SimsSimulation: ProfileBootstrap (`profiles` oracle mode; its self-test `Check` is left to the test port).
- [x] SimsSimulation: WorldBootstrap (`bootstrap` oracle mode), with the missing engine TutorialEvents.
- [x] SimsSimulation: NeighborhoodEdits, NeighborhoodExport (`neighborhood` oracle mode). This found a
  use-after-free in `ObjectRegistry::WithRefreshedPeople`, now fixed.
- [x] SimsSimulation: the server (SimulationServer partials, InputWaiter, FrontendAudioServer, SaveCompatibility),
  with the plugin host stubbed (`PluginHost`), and the `SimsSimulation` executable (serving modes of ServingEntry).
- [x] Gate for phase 2: `serve_gate.sh`; 0 of 76 requests differ (one house, 5; edits, roofs, save/load, scene files).
  Not exercised yet: travel/neighborhood ops, households and move-in, outfits, cheats, `stream`/direct animation,
  `--serve-audio`, `--export-neighborhood`, other houses; move/sell only as a refusal both sides give.
- [ ] Phase 3: SimsSDL client (platform, input, audio, SDL_GPU renderer, UI, live controller). Give the user a Planned in `docs/CLIENT-PLAN.md`; stages 1 to 3 of 6 (still picture, window, live lot) done 2026-12-16; stage 4 (interface, pie menu, dialogs) next.
  Linux build as soon as anything is visible.
- [ ] Later: plugin host (PluginHost, PluginWorld, PluginChecks, SaveCompatibility), authoring and audit tools
  (OutfitMesh, ObjectAuthor, AnimationAuthor, OutfitAuthor, sweeper, census, TSO tools), missing C# tests, Clang and
  ASan/UBSan runs.
