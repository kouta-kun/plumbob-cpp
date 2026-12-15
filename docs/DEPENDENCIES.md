# Port dependency map

Generated on 2026-12-15 by scripts that read the C# sources (name-based, so a few edges are approximate; they are marked). Purpose: know what each piece needs *before* starting it, so that no port step is blocked halfway. Referenced from `PROGRESS.md`. Re-run the analysis after big C# changes (`SIMULATION_PORT.md` says how the files were grouped).

## 1. What is left, by size

| Area | C# lines | State |
|---|---:|---|
| SimsEngine | (done) | all oracle modes identical |
| SimsSimulation (69 files) | 46,736 | about 9k lines ported (see section 2) |
| SimsSDL (client, renderer, UI) | 110,221 | not started; phase 3 |
| Plugins (CcBrowser 107, Lighting 2,284, Seasons 5,733, SmartFreeWill 3,798) | 11,922 | not started; need the plugin ABI (docs/PLUGINS.md) |
| C# tests (230 files) | 85,594 | 5,373 lines ported (265 tests) |

Facts that change the plan and should be validated:

1. `SceneExporter.Build` (SceneExporter.LotBuilder.cs:22) is **one 4,706-line method** with about 45 local functions that close over its locals. It cannot be split by dependency. Proposed approach: port it as one C++ function with lambdas in the same order (mirrors the C#, so it can be side-ported), in its own file, in 8 or so sections committed one at a time with the file compiling after each. Its gate would be an oracle mode that runs `Build` on every house of the game in both implementations and diffs the JSON (the `sim` mode already loads all houses into worlds, so this needs only the exporter inputs).
2. `SimsSDL` is 110k lines (UI 35.8k, Core 22.4k, Client 9.3k, renderer and controller at the top level 41.7k, Interop 1k), larger than everything else together. It uses `SimsSimulation` in-process (`SimulationHost`, `SimulationBridge`), not through the line protocol, so the server's stdin/stdout JSON loop is not what the client needs; it needs the same classes (Neighborhoods, ProfileBootstrap, SceneExporter records, InMemorySessionAssets, SpecialBuildCatalogPage, NeighborhoodExport, HouseholdAppearancePreview, ...). A playable Linux build is therefore after all of SimsSimulation *and* a large share of SimsSDL. Shaders are already compiled SPIR-V (57 files), reusable as they are; SDL3 is a C library; stb image and MP3 (NLayer) have C equivalents.
3. The C# tests are 16 times the size of the C++ ones. The differential oracle replaces most of them for ported code, but the test suite is the C# project's regression net, so porting the missing tests belongs at the end of each phase.

## 2. SimsSimulation: file level

Level 0 has no dependencies on other SimsSimulation files; a file can be ported once everything on a lower level it needs is ported. `Needs` lists the top-level types used in other files (type names only; nested types such as `SceneExporter.Vertex` are used through their owner, see section 3).

| Lvl | File group | Lines | Ported | Needs |
|---:|---|---:|:---:|---|
| 0 | AtomicSaveCommitter | 314 | yes | - |
| 0 | AutonomyHost | 52 | yes | - |
| 0 | AvatarAnimations | 597 | yes | - |
| 0 | AvatarCoordinates | 15 | yes | - |
| 0 | BitmapCodec | 135 | yes | - |
| 0 | DirectPackOverlay | 10 | yes | - |
| 0 | EntityTransform | 25 | yes | - |
| 0 | FamilyBudget | 105 | yes | - |
| 0 | HouseholdAppearance | 425 |  | - |
| 0 | InMemorySessionAssets | 485 |  | - |
| 0 | InputWaiter | 22 |  | - |
| 0 | InstalledFiles | 32 |  | - |
| 0 | Neighborhoods | 272 | yes | - |
| 0 | OutfitMesh | 310 |  | - |
| 0 | RuntimeAdapters | 1,759 |  | - |
| 0 | SceneDepth | 17 | yes | - |
| 0 | SceneLighting | 204 | yes | - |
| 0 | SimCareerCatalog | 47 | yes | - |
| 0 | SpriteArt | 459 | yes | - |
| 0 | TerrainColors | 43 | yes | - |
| 0 | TravelFilter | 46 | yes | - |
| 1 | AnimationAuthor | 497 |  | InstalledFiles |
| 1 | FrontendAudioServer | 114 |  | RuntimeAdapters, InputWaiter |
| 1 | LotCamera | 111 | yes | SceneDepth |
| 1 | MenuTextSources | 52 | yes | FamilyBudget |
| 1 | NeighborhoodFamilies | 83 | yes | FamilyBudget |
| 1 | ObjectAuthor | 3,187 |  | SpriteArt, TsoInventory |
| 1 | ObjectCatalog | 902 |  | BitmapCodec |
| 1 | PluginHost | 1,226 |  | DirectPackOverlay, AtomicSaveCommitter, BitmapCodec |
| 1 | ProfileBootstrap | 1,090 |  | Neighborhoods |
| 1 | TsoInventory | 220 |  | ObjectAuthor |
| 2 | AvatarSceneGeometry | 2,516 |  | SceneExporter, AvatarAnimations, LotCamera, AvatarCoordinates, EntityTransform |
| 2 | FanSeasonsGround | 145 |  | TerrainColors, SceneExporter |
| 2 | OutfitAuthor | 447 |  | ObjectAuthor, InstalledFiles, AnimationAuthor, OutfitMesh, SpriteArt |
| 2 | PanelImages | 778 |  | ObjectCatalog, BitmapCodec |
| 2 | PluginChecks | 254 |  | PluginHost |
| 2 | SaveCompatibility | 136 |  | PluginHost |
| 2 | SceneExporter | 11,023 | partly (records, helpers, Foundations, Roofs images) | LotCamera, SceneLighting, InMemorySessionAssets, SceneDepth, FanSeasonsGround, EntityTransform, TerrainColors, AvatarSceneGeometry, ObjectCatalog, SimPortrait, BitmapCodec |
| 2 | SimPortrait | 391 |  | AvatarSceneGeometry, BitmapCodec |
| 3 | FloorArtworkChecks | 70 |  | SceneExporter, InMemorySessionAssets |
| 3 | HouseholdAppearancePreview | 228 |  | HouseholdAppearance, AvatarSceneGeometry, LotCamera, SimPortrait, InMemorySessionAssets |
| 3 | NeighborhoodEdits | 1,440 |  | Neighborhoods, NeighborhoodExport, AtomicSaveCommitter, AvatarSceneGeometry, LotCamera, SimPortrait |
| 3 | NeighborhoodExport | 1,039 |  | Neighborhoods, SceneExporter, DirectPackOverlay, NeighborhoodEdits, AtomicSaveCommitter, WorldBootstrap, TravelFilter |
| 3 | PluginWorld | 838 |  | PluginHost, FamilyBudget, SceneExporter |
| 3 | SimAppearanceTransitionService | 207 |  | AvatarSceneGeometry |
| 3 | WallCatalogPage | 429 |  | SceneExporter |
| 3 | WorldBootstrap | 603 |  | SimCareerCatalog, Neighborhoods, NeighborhoodEdits, FamilyBudget, NeighborhoodFamilies, MenuTextSources, AvatarAnimations, AvatarSceneGeometry, AutonomyHost |
| 4 | FloorCatalogPage | 282 |  | WallCatalogPage, ObjectCatalog |
| 4 | InteractionCensus | 441 |  | WorldBootstrap |
| 4 | SimOutfits | 190 |  | AvatarSceneGeometry, LotCamera, HouseholdAppearancePreview |
| 4 | SpecialBuildCatalogPage | 221 |  | WallCatalogPage, ObjectCatalog |
| 5 | InteractionOutcomeSweeper | 2,253 |  | ObjectCatalog, WorldBootstrap, ProfileBootstrap, Neighborhoods, FamilyBudget, InteractionCensus |
| 5 | SimulationServer | 9,462 |  | FamilyBudget, ObjectCatalog, SceneExporter, InMemorySessionAssets, Neighborhoods, WorldBootstrap, AutonomyHost, AtomicSaveCommitter, HouseholdAppearance, HouseholdAppearancePreview, AvatarSceneGeometry, LotCamera, SimPortrait, TravelFilter, FloorCatalogPage, WallCatalogPage, SpecialBuildCatalogPage, AvatarAnimations, ProfileBootstrap, NeighborhoodEdits, NeighborhoodExport, SaveCompatibility, SimOutfits, PluginHost, FanSeasonsGround, PanelImages, PluginWorld, RuntimeAdapters, SimAppearanceTransitionService, DirectPackOverlay, NeighborhoodFamilies, InputWaiter |
| 6 | ServingEntry | 480 |  | AnimationAuthor, TsoInventory, ObjectAuthor, OutfitAuthor, ProfileBootstrap, PluginChecks, FloorArtworkChecks, InteractionCensus, InteractionOutcomeSweeper, Neighborhoods, NeighborhoodEdits, NeighborhoodExport, FrontendAudioServer, HouseholdAppearance, HouseholdAppearancePreview, SimulationServer |
| 7 | Program | 7 |  | ServingEntry |

Cycles between file groups (they must be ported together, declaring all the headers first so that each can call the others):

- **Avatar/scene cluster**: SceneExporter <-> AvatarSceneGeometry <-> SimPortrait <-> FanSeasonsGround. Actual members: AvatarSceneGeometry uses `SceneExporter.VertexArena` (type only); SceneExporter uses `AvatarSceneGeometry.For`/`Part`, `SimPortrait.SpeechIcon`, `FanSeasonsGround.For`, `ObjectCatalog.GenerateProductSpeechIcon`/`RenderWallObject`, `InMemorySessionAssets.TryReadBytes`; SimPortrait uses `AvatarSceneGeometry.PosedHeadMesh`; FanSeasonsGround uses `SceneExporter.TerrainType`. Break it by porting the small types first (`VertexArena`, `PosedHeadMesh`, `Part`), declaring the rest in headers.
- **Neighborhood cluster**: NeighborhoodExport <-> NeighborhoodEdits <-> WorldBootstrap. Members: NeighborhoodEdits uses `NeighborhoodExport.GetMagicoinsForFamily/IsMagiCoinItem/ReadZoningDictionary/RecountFamilyFriends/ResolveHouseDescriptionFile/ResolveUserFile`; NeighborhoodExport uses `NeighborhoodEdits.EnumerateImportCandidates/ImportTutorialIfPresent/IsBulldozed/SeedStraysIfNeeded` and `WorldBootstrap.GetOrLoadCareers/GetOrLoadGlobalLibrary`; WorldBootstrap uses `NeighborhoodEdits.StrayFamilyId`.
- **ObjectAuthor <-> TsoInventory**: ObjectAuthor uses `TsoInventory.Merged`; TsoInventory uses `ObjectAuthor.Chunk/ReadIff/WriteIff`. Both are authoring tools (command-line only), so they can wait until the end.

Suggested order of work (each step needs only earlier steps; sizes in lines):

1. Small level-0/1 files with no cycle: InMemorySessionAssets 485, InputWaiter 22, InstalledFiles 32, HouseholdAppearance 425, OutfitMesh 310 (needs `Matrix4x4.Invert`, not in Base yet), RuntimeAdapters 1,759 (threads and locks, see section 5), ObjectCatalog 902, PluginHost 1,226 (needs the plugin ABI, SaveCompatibility waits for it), ProfileBootstrap 1,090.
2. The avatar/scene cluster (about 14k lines): see section 3 for the order inside SceneExporter and AvatarSceneGeometry.
3. Then, in this order: SimAppearanceTransitionService, FloorArtworkChecks, HouseholdAppearancePreview, WallCatalogPage, FloorCatalogPage, SpecialBuildCatalogPage, PanelImages, SimOutfits.
4. The neighborhood cluster (about 3.1k), then PluginWorld, PluginChecks, SaveCompatibility, InteractionCensus, FrontendAudioServer.
5. SimulationServer (9,462 lines, 6 partial files), ServingEntry, Program; then the authoring/audit tools (ObjectAuthor 3,187, AnimationAuthor, OutfitAuthor, TsoInventory, InteractionOutcomeSweeper 2,253).

Decision still open for item 5: the authoring and audit tools are command-line tools for content creators, not needed by the game. Porting them is not required for a playable build; they could be left in C# (they only need the data files) unless you want them in C++.

## 3. SceneExporter and AvatarSceneGeometry: member level

| File | Members | Lines | Not yet ported (members) |
|---|---:|---:|---:|
| AvatarSceneGeometry.cs | 120 | 2,424 | 119 |
| SceneExporter.CutawayAndAnimation.cs | 32 | 832 | 31 |
| SceneExporter.Foundations.cs | 17 | 316 | 7 |
| SceneExporter.LotBuilder.cs | 18 | 4,840 | 18 |
| SceneExporter.Roofs.cs | 33 | 290 | 14 |
| SceneExporter.Scenery.cs | 9 | 390 | 9 |
| SceneExporter.SpriteModifiers.cs | 5 | 230 | 5 |
| SceneExporter.ThumbnailAo.cs | 8 | 632 | 8 |
| SceneExporter.VoxelHull.cs | 3 | 689 | 3 |
| SceneExporter.WallsAndGhosts.cs | 46 | 1,472 | 46 |
| SceneExporter.cs | 97 | 969 | 47 |

Largest single members (the ones that cannot be split):

| Lines | Member | Where |
|---:|---|---|
| 4706 | Build (method) | SceneExporter.LotBuilder.cs:22 |
| 676 | BuildOrthoDepthMap (method) | SceneExporter.VoxelHull.cs:25 |
| 504 | EmitThumbnailAmbientOcclusion (method) | SceneExporter.ThumbnailAo.cs:50 |
| 500 | Build (method) | AvatarSceneGeometry.cs:282 |
| 418 | careerHost (field) | AvatarSceneGeometry.cs:1122 |
| 351 | TryBuildWallPaintGhost (method) | SceneExporter.WallsAndGhosts.cs:818 |
| 316 | ? (field) | SceneExporter.Scenery.cs:90 |
| 224 | EmitFoundations (method) | SceneExporter.Foundations.cs:111 |
| 195 | ResolveWallTexture (method) | SceneExporter.WallsAndGhosts.cs:22 |
| 161 | ? (field) | AvatarSceneGeometry.cs:783 |
| 160 | TryBuildPlacementGhost (method) | SceneExporter.WallsAndGhosts.cs:431 |
| 123 | AddHeadIndicatorPart (method) | AvatarSceneGeometry.cs:2071 |
| 120 | AppendDgrpGhostSprites (method) | SceneExporter.WallsAndGhosts.cs:667 |
| 112 | CutawayChangesIgnoreWallsAndPortals (method) | SceneExporter.CutawayAndAnimation.cs:595 |

Caveats: the parser also lists constants and fields (`f:12`, `new:4729` are lines of constant tables) and does not know which of those I already ported inside the other files (Foundations constants, Roofs tints, record types such as Mesh/Vertex/Texture are done); the batch numbers are only an order, not a work estimate. The big result is the last line: **everything except `SceneExporter.Build` and `AddHeadIndicatorPart` can be ported and tested before `Build`; `Build` is the last step of the exporter, and the avatar code needs only batches 0-6.**

Port batches. A member goes into the first batch where everything it needs (inside these two classes) is already ported or in an earlier batch. Members are listed as `name (lines)`; `?` and odd names are lambdas/fields the parser could not name, look them up by file and line.

**Batch 0**: 127 members, 768 lines
- Avatar: s_projectedScratch:19 (3), s_posedScratch:22 (3), s_boneMatrixScratch:25 (3), s_poseScratch:28 (3), s_coreRequiredBones:31 (3), s_allRequiredBones:34 (3), s_seenBodySignatures:37 (1), Part:46 (1), CensorBounds:47 (1), AppearanceSource:49 (1), TextureSource:50 (1), AnimationSource:51 (1), SkateFrame:54 (1), HandPropEntry:59 (1), HandPropBinding:61 (1), SkeletonMeshMap:93 (5), gameRoot:202 (1), registry:203 (1), skins:204 (1), textures:205 (1), meshesByName:208 (1), textureStemByLower:210 (1), fanSeasonsInstalled:211 (1), fanRainwearCatalog:212 (1), plumbobTextures:213 (1), bodyStringsCache:214 (1), sharedIndex:219 (1), animationPath:220 (1), curveFiles:221 (1), skeletons:222 (1), PosedHeadMesh:276 (3), OutfitTemplate:1027 (11), PersonFallbackMarker:1899 (14), Category:1914 (1), ?:2037 (33), BoneMatrix:2268 (8)
- Core: Size:21 (1), Vertex:247 (1), Texture:248 (1), Mesh:258 (18), ShelterCacheEntry:327 (14), ShelterArrayIds:346 (1), ArryType:347 (1), RoofType:348 (1), FlrmType:349 (1), WalmType:350 (1), EaveOffsets:351 (1), ?:352 (4), CutawaySceneDelta:716 (7), DirectAnimationMesh:724 (14), f:758 (1), ?:761 (8), ?:773 (18), xff:822 (1), ?:829 (8), ?:1010 (6)
- CutawayAndAnimation: CutawayProbeRoom:93 (23), ?:117 (10), DynamicSpriteVisible:128 (6), TerrainType:138 (9), new:148 (1), SavedDoor:162 (15), ObjectSpriteCacheKey:211 (16), DynamicFlagsSequenceEqual:230 (8), HeightAtArray:380 (6), CutawayRoomsSequenceEqual:400 (8), CutawayChangesIgnoreWallsAndPortals:595 (112), MixLightingTerm:839 (7), IsPersonHiddenBehindClosedRoof:874 (11)
- Foundations: x10000:11 (1), f:12 (1), f:13 (1), f:14 (1), f:15 (1), f:16 (1), f:17 (1)
- LotBuilder: new:4729 (1), new:4730 (1), new:4731 (1), new:4732 (1), new:4733 (1), new:4734 (1), new:4735 (1), new:4736 (1), new:4737 (1), TrimCacheIfNeeded:4739 (13)
- Roofs: f:74 (1), f:75 (1), f:123 (1), f:140 (1), f:141 (1), f:146 (1), f:147 (1), f:162 (1), ?:169 (27)
- Scenery: DisallowedWildSceneryGuids:11 (1), ?:12 (11), SnowMountainSceneryGuids:24 (1), ?:25 (3), BeachSandSceneryGuids:29 (1), ?:30 (3), BiomeFallbackFloraGuids:34 (22)
- SpriteModifiers: CapturedGroupObject:12 (4)
- ThumbnailAo: ThumbnailWallSeg:11 (6), ThumbnailObjFootprint:18 (7), SmoothstepAo:26 (5), PointToSegmentDist:32 (10), PointToBoxDist:43 (6)
- VoxelHull: f:10 (1), VoxelStamp:12 (12)
- WallsAndGhosts: IsFenceStyle:218 (1), WriteGhostAssetFiles:415 (15), ResolveGhostSubtileRoom:656 (10), WriteLotMaterialMap:1208 (36), ContainmentParent:1368 (11), HeadSlotTargets:1381 (6), ResolveObjectPosition:1388 (21), IsHierarchyContained:1410 (3), ?:1414 (8), ?:1423 (9), new:1433 (1), WallStyle0:1457 (2), WallStyle1:1460 (2), WallPattern:1463 (2), ReadArray:1466 (5), SoundSourceJson:1472 (6), AnimatedJsonPayload:1479 (17)

**Batch 1**: 86 members, 1,487 lines
- Avatar: PoseScratch:39 (6), SkateMesh:52 (2), SkateSideFrame:55 (1), HandPropManifest:60 (1), SkeletonInfo:63 (29), _instanceLock:201 (1), appearances:206 (1), textureCache:209 (1), handPropBindings:217 (1), animations:218 (1), PersonGeometryState:224 (15), personStates:240 (1), TryStateFor:242 (1), FanSeasonsInstalled:271 (1), FitsWearer:992 (8), RunwayTemplate:1107 (2), BuildTextureStemMap:1541 (10), HeadPosition:1552 (1), HeadAttachmentPosition:1554 (1), HandPosition:1556 (1), LeftHandPosition:1558 (1), PelvisPosition:1560 (1), Censor:1571 (1), ReadBodyStrings:1573 (13), HeadSeekRegistration:1587 (1), HeadFakeRegistration:1589 (1), RootDirection:1657 (1), ReadMeshUncached:1983 (21), CreateSolidWhiteTexture:2005 (6), SourceAxis:2256 (5), SourceFrameMatrix:2277 (15), Find:2486 (18), NormalizeAppearance:2505 (10)
- Core: speechBuffersCache:23 (1), LoadProductSpeechBuffers:28 (23), PlacementGhost:52 (2), PlacementGhost:55 (87), WallPaintGhost:143 (101), Json:245 (1), cachedShelters:344 (1), cachedLotFingerprints:345 (1), HashLotArchitecture:360 (36), IsRoofFootprintAt:575 (25), OutsideDiagonalWall:601 (7), FloorPatternAt:636 (22), DirectAnimationFrame:739 (15), BuildValidShadowMasks:987 (13)
- CutawayAndAnimation: CutawayMatrix:22 (70), GetShadowParts:150 (11), VertexArena:185 (25), CachedObjectSprites:228 (1), VoxelStampsStructureEqual:336 (20), VoxelStampsEqual:357 (22), ElevationAt:387 (12), ApplyWallpaperCutawayRaise:462 (89), ?:847 (26)
- LotBuilder: Cached:4753 (5), TrimTransientCaches:4763 (13), ResolveLoweredJunctionDepthBytes:4777 (58), ResolveArchitectureDepthTexture:4836 (33)
- Roofs: ?:26 (47), ?:97 (16), ?:125 (15), ?:234 (46), ?:281 (38)
- Scenery: IsEligibleWildScenery:57 (32)
- SpriteModifiers: Upscale2xRgba:218 (15), Upscale2xDepth:234 (12)
- ThumbnailAo: ApplyWallSpriteAo:555 (54), ApplyPropRootAo:610 (40)
- WallsAndGhosts: SoftenBakedRim:220 (53), ReadGeneratedOrStoredTextureBytes:274 (17), GetPartDepthBytes:401 (13), FinalizeGhostObject:788 (29), PackVertices:1170 (20), artworkFiles:1191 (1), optionalArtworkFiles:1192 (1), dynamicFloors:1193 (1), dynamicWalls:1194 (1), ReadLotMaterialMap:1246 (49), ReadHeights:1296 (10), TerrainHeights:1307 (9), ReadGrass:1317 (13), ReadFloors:1331 (36), PaletteFor:1435 (13), ReadWalls:1449 (7)

**Batch 2**: 40 members, 1,085 lines
- Avatar: SkateSkeletonFrames:56 (1), SkeletonInfos:195 (1), FallbackWhiteTexture:197 (1), skateMeshes:215 (1), uniqueSkeletons:223 (1), StateFor:241 (1), ResolveCategorySuit:945 (46), ResolveSpecialOutfitTemplate:1039 (67), SlotAttachmentPosition:1562 (8), ClearHeadSeekRegistrations:1591 (9), RootPosition:1659 (3), ?:1779 (7), ResolveAnimation:1845 (26), BodyFallbackByMarker:1874 (15), HeadFallbackByMarker:1892 (6), ReadMesh:1975 (7), ReadTexture:2012 (23), SourceAxisInverse:2261 (1), SourcePositionNative:2263 (4), ReadHandPropBindings:2328 (48), ParseSkateObj:2441 (44)
- Core: HasProductSpeechBuffers:25 (2), LotArchitectureFingerprint:357 (2), IsDirectRoofedAt:549 (25), HasUpperFloorAt:659 (5), HasPavedNonRoadFloorAt:665 (5), ExportedLotScene:675 (40), validShadowMasks:985 (1)
- CutawayAndAnimation: AnimationState:178 (6), ComputeCutawayMask:409 (52)
- LotBuilder: CachedGroup:4759 (1), CachedDepthSprite:4760 (1), CachedSprite:4761 (1)
- ThumbnailAo: EmitThumbnailAmbientOcclusion:50 (504)
- WallsAndGhosts: SplitVerticalWallTexture:292 (38), GetPartRgbaBytes:365 (35), OpenArtwork:1196 (2), DynamicFloorEntries:1202 (2), DynamicWallEntries:1205 (2), FullJsonPayload:1497 (41)

**Batch 3**: 28 members, 2,212 lines
- Avatar: SkateAttachmentFrames:57 (2), GetSkeletonInfo:198 (1), HasHandPropMesh:280 (1), ?:783 (161), ResolveSimCategorySuit:1001 (25), careerHost:1110 (11), careerHost:1122 (418), CacheHeadSeekRegistrations:1601 (20), BuildHeadMeshes:1622 (34), AnimationPose:1663 (32), BodyFallback:1872 (1), HeadFallback:1890 (1), ReadSkateMesh:2412 (28)
- Core: ArchitectureFingerprint:397 (56), IsCoveredSubtile:609 (26)
- CutawayAndAnimation: Kept:239 (96), CutawayMaskMatches:552 (42), CutawayDelta:708 (5), CommitCutawayDelta:714 (111), Export:826 (2), Animation:829 (4), AnimationDirect:834 (4)
- SpriteModifiers: CaptureGroupParts:112 (105)
- VoxelHull: BuildOrthoDepthMap:25 (676)
- WallsAndGhosts: ResolveWallTexture:22 (195), ?:331 (33), AppendDgrpGhostSprites:667 (120), TryOpenOptionalArtwork:1199 (2)

**Batch 4**: 12 members, 1,240 lines
- Avatar: MeshBindingLayout:99 (94), skateAttachmentFrames:216 (1), AvatarSceneGeometry:244 (26), SelectSkeleton:1916 (58), AddSkateParts:2195 (60), AddHandPropParts:2377 (34)
- Core: GetShelterCache:454 (56), ShelterQuery:511 (21)
- Scenery: ?:90 (316)
- WallsAndGhosts: TryBuildPlacementGhost:431 (160), TryBuildCursorGhost:592 (63), TryBuildWallPaintGhost:818 (351)

**Batch 5**: 7 members, 181 lines
- Avatar: Instances:194 (1), MeshLayouts:196 (1), ResolveAnchorBoneAvatarPositionCore:1704 (74), ?:1787 (57), ReadSkateAttachmentFrames:2293 (34)
- Core: CaptureShelterQuery:533 (2), IsShelteredAt:536 (12)

**Batch 6**: 4 members, 104 lines
- Avatar: GetMeshLayout:199 (1), For:273 (2), ResolveAnchorBoneAvatarPosition:1696 (7)
- SpriteModifiers: BuildPluginSpriteOverrides:17 (94)

**Batch 7**: 2 members, 4,829 lines
- Avatar: AddHeadIndicatorPart:2071 (123)
- LotBuilder: Build:22 (4706)

**Batch 8**: 1 members, 500 lines
- Avatar: Build:282 (500)

Cross-file needs of the largest consumers (so the callee is ported first). Names that are unported dependencies:

- `Build` (SceneExporter.LotBuilder.cs): Avatar: AvatarSceneGeometry, RootPosition, careerHost, gameRoot, registry, textures; Core: DirectAnimationFrame, DirectAnimationMesh, ExportedLotScene, FlrmType, GetShelterCache, HasProductSpeechBuffers, HasUpperFloorAt, IsCoveredSubtile, IsRoofFootprintAt, OutsideDiagonalWall, WalmType, f; CutawayAndAnimation: AnimationState, CachedObjectSprites, CommitCutawayDelta, ComputeCutawayMask, CutawayRoomsSequenceEqual, DynamicFlagsSequenceEqual, DynamicSpriteVisible, ElevationAt, GetShadowParts, HeightAtArray, IsPersonHiddenBehindClosedRoof, ObjectSpriteCacheKey, SavedDoor, TerrainType; Foundations: f; Roofs: f; SpriteModifiers: BuildPluginSpriteOverrides; ThumbnailAo: EmitThumbnailAmbientOcclusion; VoxelHull: BuildOrthoDepthMap, VoxelStamp, f; WallsAndGhosts: AnimatedJsonPayload, ContainmentParent, DynamicFloorEntries, DynamicWallEntries, FullJsonPayload, GetPartDepthBytes, GetPartRgbaBytes, HeadSlotTargets, IsHierarchyContained, PackVertices, PaletteFor, ReadArray, ReadFloors, ReadGeneratedOrStoredTextureBytes
- `Build` (AvatarSceneGeometry.cs): CutawayAndAnimation: new; LotBuilder: new; WallsAndGhosts: new
- `BuildOrthoDepthMap` (SceneExporter.VoxelHull.cs): Core: f; CutawayAndAnimation: DynamicSpriteVisible, new; Foundations: f; LotBuilder: CachedGroup, new; Roofs: f; WallsAndGhosts: GetPartRgbaBytes, new
- `EmitThumbnailAmbientOcclusion` (SceneExporter.ThumbnailAo.cs): Avatar: registry, textures; CutawayAndAnimation: ElevationAt, new; LotBuilder: new; WallsAndGhosts: IsHierarchyContained, ReadFloors, ReadWalls, WallStyle0, WallStyle1, new
- `TryBuildWallPaintGhost` (SceneExporter.WallsAndGhosts.cs): Avatar: gameRoot, textures; Core: WalmType; CutawayAndAnimation: AnimationState, ElevationAt, new; LotBuilder: ResolveArchitectureDepthTexture, new

Other things SceneExporter/AvatarSceneGeometry need that are *outside* these two classes (from the file-level graph): `LotCamera`, `SceneLighting`, `InMemorySessionAssets` (`TryReadBytes`, `ReadAllBytes`, `StoreScene`, `FileExists`), `SpriteArt`, `BitmapCodec`, `EntityTransform`, `SceneDepth`, `TerrainColors`, `FanSeasonsGround`, `SimPortrait`, `ObjectCatalog`, `AvatarAnimations` (ported), plus plugin types `IPluginObjectSpriteModifier`, `PluginObjectSpriteMember/Part/Override` (SimsNative.Plugins, from the plugin ABI headers already in `SimsPluginApi`), engine pieces `FanSeasons`, `FanRainwear`, `ISimulationCareerHost`, `PresentationCharacter`, `FarArchive` (check they exist in C++ before starting a batch), and SHA-1 (AvatarSceneGeometry, 4 uses; not in Base yet).

## 4. Services the C# uses that the C++ port must provide (outside SimsEngine)

| .NET feature | Where | C++ plan |
|---|---|---|
| SHA-256 (done), **SHA-1** (todo) | AvatarSceneGeometry 4, PluginHost, ... | Base::Sha256 exists; add Base::Sha1 (same shape), test with standard vectors |
| Parallel.For, Task/async | AvatarAnimations (done, sequential), SceneExporter 2, SimulationServer 3, FrontendAudioServer 3, ProfileBootstrap 2, ServingEntry 2 | sequential loops where order is not observable; `std::thread`/condition variable where the C# really runs concurrently (InputWaiter, audio server) |
| Thread, locks, Monitor, DateTime | RuntimeAdapters (21 Thread, 19 lock/wait, 20 DateTime), InMemorySessionAssets 8 locks | std::thread, std::mutex, std::condition_variable, std::chrono; port RuntimeAdapters early because FrontendAudioServer and the server depend on it |
| ConcurrentDictionary | SceneExporter 17, WorldBootstrap 3, InMemorySessionAssets 2 | mutex-guarded Base::Dictionary / std::map |
| ConditionalWeakTable | AvatarSceneGeometry 5, SceneExporter 3, SimulationServer 3, WorldBootstrap 1 | pointer-keyed caches; they are only caches, so content-keyed or dropping them is allowed (done this way in AvatarAnimations); watch for address reuse |
| System.Text.Json: serializer with attributes | SceneExporter 8, ServingEntry 17, ObjectAuthor 14, SimulationServer 14, PluginChecks 8, PluginHost 5, ... | hand-written ToJson per record (done for scene records); every other serialized record needs the same; verify each with a oracle mode that serialises random instances |
| JsonNode/JsonObject/JsonArray editing | SceneExporter 27, SimulationServer 4 | Base::Json (done) |
| JsonDocument/JsonElement reads | SimulationServer 26, ObjectAuthor 20, SceneExporter 8, ... | Base::Json::Parse/Find/Try* (done) |
| BitConverter/BinaryPrimitives | ObjectAuthor 85, NeighborhoodEdits 33, SceneExporter 26, catalog pages ~50 | memcpy-based helpers; add Base::Binary little/big-endian readers if not present (byte order matters later for big-endian targets) |
| Reflection (typeof, GetType) | ObjectAuthor 14, PluginHost 7, InteractionOutcomeSweeper 5, SimulationServer 5 | replace case by case (look at each use); PluginHost loads assemblies: becomes dlopen per docs/PLUGINS.md |
| Console / stdin line protocol | ServingEntry 48, SimulationServer 23 | `std::getline` on stdin plus a writer thread; no sockets are used anywhere |
| Stopwatch | SimulationServer 16, WorldBootstrap 3 | std::chrono::steady_clock |
| Span/stackalloc/unsafe | SceneExporter 11, ProfileBootstrap 5 | plain arrays/std::span |
| Environment variables | SimulationServer 6, ... | std::getenv |
| Random | RuntimeAdapters 2, NeighborhoodEdits 1, SimulationServer 1 | check each: if seeded for determinism it must reproduce System.Random (Base likely has it from the engine port) |
| zlib | SpriteArt (done) | Base::Zlib |

Plugin API use (SimsNative.Plugins): NeighborhoodExport, ObjectCatalog, PluginChecks, PluginHost, PluginWorld, RuntimeAdapters, SceneExporter.{CutawayAndAnimation 4, LotBuilder 2, Scenery, SpriteModifiers}, SimulationServer 6. The plugin host can start as a no-plugin stub that returns "no modifiers"; the C++ headers are already in SimsPluginApi.

## 5. SimsSDL (phase 3), what it needs

- Size by folder: UI 35,820; Core 22,409; Client 9,290; Interop 1,004 (SDL3 declarations); top level 41,698 (LiveController partials ~15k, LotRenderer partials ~13k, LiveUI 2.8k, GPU 2.2k, Program 2.9k, and others).
- Native libraries: SDL3 (window, input, audio, GPU) and the platform libraries `kernel32`/`user32`/`libc`/`libSystem` for a few helpers (those parts are Windows/macOS only and can be skipped on Linux). Pre-built shaders: 57 SPIR-V files in `Shaders/`, plus `SpirvReflection.cs` (SPIR-V reader for reflection) and `ShaderHotReloader.cs`.
- Packages: NLayer (MP3 decode; the engine already has an audio decoder in C++, check whether it covers MP3), StbImageSharp/StbImageWriteSharp (stb_image / stb_image_write in C).
- It consumes from SimsSimulation: Neighborhoods (48 uses), ProfileBootstrap (24), SceneExporter (20), InMemorySessionAssets (16), SpecialBuildCatalogPage (10), NeighborhoodExport (4), DirectPackOverlay (4), SimulationServer (3), SceneLighting (3), FrontendAudioServer (3), SceneDepth (2), HouseholdAppearancePreview (2), WorldBootstrap, ObjectAuthor, NeighborhoodEdits (1 each).
- Also in the project: `WebExport.cs` (exports the web build; may be skipped), `LiveVideoRecorder.cs` (video recording; skip), `FrameProfiler`, `InputScript` (scripted input used by tests).
- Proposed split when phase 3 starts (to be validated with you then): (a) platform layer + SDL window/input/audio, (b) GPU wrapper + shader loading, (c) LotRenderer, (d) UI (35k lines, mostly overlays: port the framework first, then screens by use), (e) LiveController, (f) Client services (saves, import, pack tool).

## 6. Plugins (11.9k lines)

Four C# plugins (CcBrowser, Lighting, Seasons, SmartFreeWill) load through the plugin ABI. The simulation can run without them (stubs), but Seasons and Lighting change what is drawn and the lot lighting, so the game as shipped needs them ported as shared libraries (docs/PLUGINS.md). Not before the host exists.


## 7. Analysis of `SceneExporter.Build` (2026-12-15)

`Build` is lines 22-4727 of `SceneExporter.LotBuilder.cs` (4,706 lines). Measured from the source:

- **Shape.** About 4,000 lines are straight-line statements at the top level of the method over **135 shared locals**. The **32 local functions total only about 700 lines**; the largest are `EmitRuntimeSlotSprites` (260), `EmitDynamicWorldObject` (82), `BuildAvatar` (79), `FloorShadowTexture` (66), `ObjectPosition` (29), `SlotPosition` (25). Each captures between 0 and 10 locals. The only captured variables they assign are `altitude` (EmitRuntimeSlotSprites), `maxX/maxY/minX/minY` (IncludeSprite/IncludeShadowMax) and a few slot-position caches (ObjectPosition). The rest of the captured state is read, or mutated through methods (dictionaries, lists).
- **Call graph between them is small and shallow**: ObjectPosition <-> SlotPosition (mutual recursion), ObjectPosition -> RootPosition/WallMountExtra, EmitDynamicWorldObject -> EmitRuntimeSlotSprites -> ObjectPosition/ResolveSubtileRoom/AvatarElevation, BuildAvatar -> AvatarElevation/Hidden, IsObjectTileInThumbnailLot -> IsInThumbnailLot, FloorShadowAt -> FloorShadowTexture. No other recursion.
- **Constructs that behave differently in C++** (found by searching the source): 
  - *Hoisting*: C# local functions can be called before their textual definition. Four are (BuildAvatar, RootPosition, SlotPosition, ResolveSubtileRoom), and ObjectPosition/SlotPosition call each other. C++ lambdas cannot. Fix: declare those with `std::function` before first use and assign them at the C# definition point (they only capture variables declared earlier; this has to be checked for each).
  - *Closures capture variables, not values*: a C++ `[&]` lambda has the same semantics, as long as the lambda does not outlive the function. None escapes `Build` except the `Select/Where` lambdas, which run inside it. Lambdas passed to LINQ-style calls (34 block-bodied, ~125 one-liners) become loops or `std::` algorithms; evaluation order and laziness (deferred `Select` enumerated twice) need a look at each.
  - *`Parallel.ForEach` (file writes, line 4224) and `Parallel.For` (height-map rows, line 4358)*: iterations are independent (distinct files; distinct rows), so sequential loops give the same result.
  - *Sorting*: `Array.Sort(order, 0, count)` on `(float Depth, int Index)` is a total order (Index is unique) so it is deterministic and `std::sort` matches. `GroupBy(...).MaxBy(count)` keeps the *first* group on ties (first occurrence order), which must be reproduced by hand.
  - *`unchecked` casts* (12): `(ushort)` of an int wraps; C++ `static_cast<uint16_t>` does too.
  - *Exceptions*: 8 `catch` blocks, all around resource reads (`InvalidDataException`, `ResourceFormatException`, `ArgumentException`) and file cleanup; the C++ readers already throw equivalent types, so they translate directly.
  - *Dictionaries with tuple keys* (about 80 Dictionary/HashSet uses; the iteration order only matters in 2 `foreach` over keys): `Base::Dictionary` keeps insertion order like .NET; tuple keys need a hash functor each.
  - *Value types*: records and tuples copy in C#; `with { }` (28 uses) becomes copy-then-assign.
  - *Profiling* (`Lap`, `Stopwatch`) is dropped.
- **Nothing here uses `yield`, `async`, `goto`, `dynamic`, `ref` locals or `stackalloc` of unmanaged memory** (only `ReadOnlySpan` over constant tables).

### Options considered

| Option | What it is | Verdict |
|---|---|---|
| **A. One function, local functions as `[&]` lambdas, same order as the C#** | Mirror the C# literally, in 8-10 sections committed separately (the file is only compiled once a section ends at a statement boundary, with an unfinished tail stubbed). | **Recommended.** Same closure semantics, so semantic drift is minimal; future C# changes can be applied line by line (the stated goal). Costs: a very long function (compile time of that one file, maybe 30-60 s at -O0; acceptable), and hoisting fix-ups for 5 functions. |
| B. State struct with the 135 locals as fields and local functions as methods | Refactor into a class. | Better for compile time and debugging, but every later C# change must be translated twice (a local becomes `ctx.x`) and a captured-variable bug (shadowing, a local re-declared in an inner scope) would hide. Rejected unless A proves unworkable. |
| C. Split `Build` in the C# first | Refactor the C# into methods. | Changes the reference implementation; the user's C# keeps evolving. Not wanted. |

### How semantic drift will be caught

1. A `lotscene` oracle mode runs `Build` on every house of the game (the `sim` mode already loads them) for several views (levels, wall modes, cutaway, roofs on/off, animating/retain, thumbnail) in both C# and C++ and compares the **entire scene JSON plus all files written** (textures are hashed).
2. The sections are checked as they are added, using the partial output (records emitted so far) before the whole method exists: the first sections (heights, floors, walls) are visible in the output before the objects section is ported.
3. Everything `Build` calls (batches 0-6) has its own oracle mode first, so a mismatch in `Build` is in `Build` itself.
4. Build with `-Wshadow -Wuninitialized -Wmaybe-uninitialized`: C# local functions capturing variables declared later is the main way a lambda translation goes wrong silently.
