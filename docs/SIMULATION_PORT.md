# Porting `plumbob-upstream/native/SimsSimulation`

Status as of 2026-12-15: about 1.5k of 46.7k lines are ported (the small leaf classes listed below). The
engine layers beneath it (`SimsEngine`) are complete and verified against the C#.

Namespace `SimsSimulation`, files in `SimsSimulation/`, library target `sims_simulation`.

## Ported (and tested in `SimsEngine.Tests/SimsSimulationSmallTests.cpp` where it makes sense)

AtomicSaveCommitter, AutonomyHost (drops the unused `IffFile global` argument), AvatarCoordinates, BitmapCodec,
DirectPackOverlay, EntityTransform, FamilyBudget, LotCamera, MenuTextSources, NeighborhoodFamilies,
Neighborhoods, SceneDepth, SceneLighting, SimCareerCatalog, TerrainColors, TravelFilter.

New shared pieces they needed: `Base::Json` (System.Text.Json-compatible parse and write, `Base/Json.hpp`) and
file helpers in `Base/File.hpp` (`MoveFile`, `DeleteFile`, `CreateDirectory`, `DeleteDirectory`, `NewGuidN`).

## Conventions that are specific to this layer

- Anonymous objects and records that the C# serializes with `JsonSerializer` (camelCase) are built by hand as
  `Base::Json::Object({{"name", value}, ...})`, keeping the C# property order. Doubles and floats print through
  `Json::FormatDouble/FormatSingle` and match .NET.
- `[JsonPropertyName]` records that are *read* back (save envelopes, manifests) are parsed with `Json::Find` and
  the `Try*` readers, which are as strict as `JsonElement` (an integer property written as `1.5` is not an int).
- `AsyncLocal` becomes `thread_local` plus a process-wide fallback (see `Neighborhoods::Current`).
- C# positional records keep their C# field order. The `FootprintBounds` mix-up (MaxX, MaxY, MinX, MinY) cost a
  day of debugging in the engine layer; check any `new Record(a, b, c, d)` against the declaration.

## What is left, in dependency order

| Group | Files | Lines |
| --- | --- | --- |
| Avatar and sprite art (renderer-adjacent, needed by the server) | AvatarSceneGeometry, AvatarAnimations, OutfitMesh, SpriteArt, SimPortrait, HouseholdAppearance(+Preview), SimOutfits, SimAppearanceTransitionService | ~5.0k |
| Scene exporters | SceneExporter.* (8 files), FanSeasonsGround, FloorArtworkChecks | ~10.9k |
| Catalog pages and panel images | ObjectCatalog, WallCatalogPage, FloorCatalogPage, SpecialBuildCatalogPage, PanelImages | ~2.6k |
| Plugin host | PluginHost, PluginWorld, PluginChecks, SaveCompatibility (need `PluginHost::PackDescriptor`) | ~2.5k |
| Profile, neighborhood, bootstrap | ProfileBootstrap, NeighborhoodEdits, NeighborhoodExport, WorldBootstrap, InMemorySessionAssets, RuntimeAdapters | ~5.4k |
| The server | SimulationServer (6 partial files), ServingEntry, InputWaiter (use a condition variable), FrontendAudioServer | ~11.3k |
| Content authoring and audit tools | ObjectAuthor, AnimationAuthor, OutfitAuthor, InteractionOutcomeSweeper, InteractionCensus, TsoInventory, InstalledFiles | ~7.2k |

The server cannot answer `state` without the scene exporters (they feed its revision and cutaway state), so
the scene exporters and avatar geometry are on the critical path even before a renderer exists. The content
authoring and audit tools are command-line features and can wait until after the gate.

## Gate

A headless run replays the same JSON requests against both servers and the responses (parsed, then compared
as JSON values so number and key formatting differences cannot hide a real difference) must match. Add a
`serve-replay` mode to `tools/oracle` that feeds a request file and records the responses, next to the
existing `sim` mode. Start with `state`, `tick`, the dialog and pie-menu requests, and save/load round trips.
