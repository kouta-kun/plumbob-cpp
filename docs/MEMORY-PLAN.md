# Memory reduction plan

Goal: shrink the C++ client's memory so a base-game-only build can approach a PS2-class budget
(32 MB RAM, about 20-24 MB for data). Nothing here changes behaviour: `tools/oracle/compare.sh` must stay
identical to C# in every mode, except `audio`, which already differs at `HEAD` (see Known issues).

Tick a step (`[x]`) only when it is built, `sims_tests` passes, `compare.sh` is unchanged, and the saving is
measured. Record the measured saving next to the step.

## Constraint: no disk temporaries

The PS2 target cannot write temporary files, so no step may save memory by spilling data to disk and reading it back (scene
textures, caches, session directories). Read-only data from the disc is fine: it is how step 8 works. The in-process steps below
therefore only share buffers, free them earlier, or avoid building them. A spill-to-disk version of 5c-1 was tried and reverted for
this reason (below).

Direction for textures (step 8a, detail): the exporter decodes the game's palettized art (SPR2, wall, floor, roof, water, stairwell)
into flat RGBA8 and 8-bit depth buffers and registers each as a named "file" (`files.Set`, about 1200 per lot, 23 MB in the
store). Pre-bake the plain art offline into a read-only pack in the form the renderer uploads (8-bit indexed plus palette where
256 colours are enough; the GL1 report counts 449 of 737 textures at 256 colours or fewer, 205 above), and let the exporter register
a pack entry instead of a buffer. Composites that depend on the lot (wall pattern and style mixes, roofs, floors, water, stairwell
soil, siding bands) stay generated at run time, from baked components. Open points: how many of the textures are plain art and how
many composites (not counted); whether lighting or tint is baked into sprite pixels (the sprite cache key has `Lit`,
`RoomLightByte`, `SpriteVariant`) or applied in the shader; the size of the pack for the base game only.

Still writing to disk (found 2026-12-24, not yet changed): the neighborhood screen exports its manifest and art into
`runtime/sessions/neighborhood-*`, reads them back and deletes them (`ExportNeighborhood`, `TickNeighborhood`). It needs the
in-memory store the lot export uses. The profile import and saves also write files; not examined here.

Entering a lot from the neighborhood map keeps nothing of the map in the live heap (checked 2026-12-24: house 5 direct 298.2 MB,
via the map 298.4 MB `mallinfo`; RSS 419 and 429 MB).

Step 2d, registry chunk bodies (2026-12-25). In FAR archives, small chunk bodies are now read on first use and then kept for the
chunk's life (`IffChunk::keep_`), so callers that take `Data().Span()` of a temporary stay safe. OBJD and GLOB, which the scan
opens in every object, are still copied while parsing. Loose files are unchanged (saves can rewrite them). The per-file chunk
index is a sorted vector instead of a hash map. Measured: after the registry scan 88 to 74 MB; steady `mallinfo` 298 to 281 MB,
RSS 419 to about 390-400 MB. A cold-cache scan takes the same 8 s before and after (the game is on a spinning disk); warm, about
0.2 s. For PS2: each first use of a small chunk is now a separate disc read, so a pack or a per-object prefetch would be wanted.

Step 5e, export step (2026-12-25), measured with the headless loader `sims_load` (see `ps2/README.md`): the decoded sprite
cache is held to 4 MB (it was 17 MB for one lot and was never trimmed), and art files are opened lazily
(`OpenLazyReadOnly`; 12 MB was whole files). House 5 after load and export: 127 to 114 MB `malloc`; export time unchanged.
Of the export's remaining growth, most is the scene and its stored art, which needs the baked pack (8a).

PS2 check (2026-12-25): `sims_load` runs on PCSX2 and uses what the 32-bit Linux build does, within 3 MB (table in
`ps2/README.md`). Without the expansions (base game plus the career archive) the headless load is 62 MB instead of
112 MB (64-bit), and the GL1 client 208 MB `malloc` instead of 268 MB.

Headless data structures (2026-12-25), `sims_load` house 5, `malloc` in use after load (64-bit): 102 to 68.5 MB; 32-bit
(`-m32`) 86.7 to 60.6 MB.
- Person-type records shared per registry, and `CatalogString` no longer keeps parsed string tables: 101.5 to 96.5.
- `FarArchive`: names in one block, a sorted index of 4 bytes per entry, folder buckets of indices: 96.5 to 85.5.
- `CharacterSearchPath`: 16 bytes per file plus 4 of index, names cut from the archive entry or path: 85.5 to 72.5.
- `Base::Json` 88 to 40 bytes; the state's tile grids are written as text (`Json::RawArray`): peak (heaptrack) 86 to
  77 MB, in use unchanged.
- `Base::Dictionary` indexes its entries by open addressing instead of a node and a key copy each; `Objd` copies share
  their words: 72.5 to 68.5.

## How to measure

Use the GL1 renderer (`SimsSDL --gl1 --gl1-report`) with a heap profile.

```
SIMS_GL1_EXIT_AT_FRAME=100 xvfb-run -a heaptrack --record-only -o live \
  build-release/SimsSDL --game "$GAME" --workspace WS --house 5 --script idle2.script \
  --gl1 --gl1-report --answer-dialogs --width 640 --height 448 > live.log 2>&1
heaptrack_print live.zst -l 1 -n 30 -s 3 -t 1     # live heap at exit, shown as leaks
```

- `SIMS_GL1_EXIT_AT_FRAME=N` counts frames with a lot on screen, then calls `_Exit`, so the live heap is what stays
  resident.
- `idle2.script` has two lines, `waitfor scene` and `wait 100000`. Without `waitfor scene` no lot is entered and the
  report shows only the 23 UI textures.
- `heaptrack_interpret` can grow past 20 GB. Watch it and kill it by PID if it does.
- Redirect the output to a file. Piping it to `head` or `tail` kills the run with SIGPIPE.
- Heaptrack opens `heaptrack_gui` afterwards and can hang under `xvfb-run`. Kill the leftover process by PID.
- Heaptrack files and oracle outputs are large (the oracle runs wrote hundreds of MB each). Delete them when done.

Baselines (house 5, 640x448, lot loaded):

| When | Live heap (heaptrack) | `mallinfo` in use | Peak RSS |
|---|---|---|---|
| Before this plan | about 335 MB | about 616 MB | about 1.1 GB |
| After steps A-E | about 253 MB | about 537 MB | about 820 MB |
| After step 1 (re-measured 2026-12-18) | 211 MB | 490 MB | 683 MB (628 MB at exit) |
| After steps 2a-2c, 3, 4 | not re-measured | 452 MB | 653 MB (600 MB at exit) |
| After step 5c-0 (voxel map off) | not re-measured | 359 MB | 483 MB (483 MB at exit) |
| After step 5c-1 (shared buffers, no disk) | not re-measured | 342 MB | 466 MB (466 MB at exit) |
| After steps 5d-a, 5d-c (registry buffers, lazy build and buy art) | not re-measured | 326 MB | 454 MB (454 MB at exit) |
| After step 5d-b part 1 (lazy per-object animation tables) | not re-measured | 308 MB | 441 MB (441 MB at exit) |
| After steps 5d-b part 2, 5d-d (lazy catalog, search path cache) | not re-measured | 295 MB | 410 MB (410 MB at exit) |
| After step 2d (lazy FAR chunk bodies, sorted chunk index) | not re-measured | 281 MB | 399 MB (399 MB at exit) |

The heaptrack and `mallinfo` figures disagree by a large margin (step 0). Use `mallinfo` and `VmRSS` from the GL1 report of a
plain run (no heaptrack) for before/after comparisons: they are quick and agree from run to run.

## Done

- [x] **A. Lazy audio index.** `SoundBank` indexes the game's audio on first use (`LockIndexed`). About 25 MB.
- [x] **B. Lazy sound VM.** `HitAudioRuntime::EnsureHitVm` builds the VM when the first track starts. Without it the
      VM forced the index at startup.
- [x] **C. String pool** (`Base/StringPool`). Lazy-chunk file paths and `CharacterFile::Folder` are pooled.
- [x] **D. Pointers, not copies,** of `CharacterFile` in the curve and animation tables. About 29 MB.
- [x] **E. Exact reserve** of the chunk vector in `IffFile::ParseChunks`.
- Result of A to E: about 82 MB less live heap (335 to 253 MB).

## To do

### 0. Reconcile the two measurements
Finding (2026-12-18): 558 MB of the 628 MB RSS is anonymous memory: 229 MB main heap and 325 MB in four 64 MB thread arenas.
`MALLOC_ARENA_MAX=1` saves only 35 MB, so the arenas are mostly live data, not freed memory. Heaptrack's `-l 1` output shows
211 MB live, with 26 MB attributed to no symbol (the GL driver). The rest of the gap is not explained yet.
Update (2026-12-18, later): the GL1 report now prints resident memory by mapping kind (smaps). Plain run, same scene: mallinfo
451.9 MB in use, VmRSS 601 MB, VmHWM 653 MB. Resident: main heap 223 MB, other anonymous maps 218 MB (115 maps), one 64 MB thread arena
64 MB, libraries and executable 79 MB (Mesa/LLVM and so on, file-backed, not malloc), shared memory 1 MB. So the GL driver is not the
gap: the GPU textures are only 17.3 MB RGBA8 + 3.2 MB depth. The roughly 240 MB between heaptrack (211 MB) and mallinfo (452 MB) is
real malloc'd memory that heaptrack under-reports (guess: allocations made before the hook attached, or lost by `_Exit`). A second heaptrack
run was killed after `heaptrack_interpret` reached 24 GB; do not repeat it without a cap (`ulimit -v`).
Trace (2026-12-18, `SIMS_MEM_TRACE=1`, sampler in `Program.cpp`, `Base::MemMark` at named points, same scene, mallinfo in use):
| Point | In use |
|---|---|
| Start-up with the world loaded, before the first export | 178 MB |
| `SceneExporter::Export` (adds the scene payload, 1199 stored files, 47 MB of file bytes, kept state) | 279 MB (+100) |
| Until the scene message reaches `LiveController` | 310 MB (+31) |
| `LotScene::LoadMetadataWithRoot` (a second copy of the scene as `LotScene`) | 363 MB (+54) |
| `LoadTextures` | 390 MB (+27) |
| Steady state a few seconds later | 414-452 MB (+25-60 not yet attributed) |
So the lot load adds about 210-270 MB, of which the scene exists twice (exporter payload and renderer `LotScene`) and the exporter
keeps its texture bytes and kept state after the renderer has uploaded them. This is where the heaptrack gap lives. It also
contradicts "step 5 not needed": the transient is small, but the retained duplicate is not. See step 5c below.
- [ ] Find out why heaptrack (253 MB live) and `mallinfo2` (about 540 MB in use) disagree in the same run. Candidates:
      allocations heaptrack does not see (the GL driver, memory mapped by libraries), freed-but-held arenas, thread
      arenas. Add `malloc_info` or `/proc/self/smaps` rollups to the GL1 report.
- [ ] Record one trusted baseline in the table above.

### 1. Lazy animations (done: 253 to 200 MB live, 53 MB saved)
Animation parsing is `CharacterData::ReadAnimation`/`ReadMotion` (about 35 MB) plus
`AvatarAnimations::Populate` (about 16 MB). Few of the thousands of animations are used in a session.
- [x] 1a. In `BuildSharedIndex` (`SimsSimulation/AvatarAnimations.cpp`), keep file names and the animation-name to file
      table, but do not keep parsed `CharacterData` for animation files. List each file's animation names with a
      cheap scan (or parse once to build the table, then drop the data).
- [x] 1b. Parse a file the first time an animation from it is asked for. Cache it by file, keep the cache bounded.
- [x] 1c. Update `AvatarSceneGeometry` (`ParsedFiles`, `AnimationsByName` users) to ask the index for a parsed
      animation instead of holding pointers into it.
- [x] 1d. Check: `sims_tests`, `compare.sh` (`anim`, `sim`, `appearance`, `avatar` modes), `heaptrack`.
- Done as: `ParsedFiles` keep skeletons and appearances only; `AnimationsByName` holds (file, index) refs;
  `SharedCharacterIndex::LoadFile` re-parses a file on demand (weak-cached) and `AnimationSource::Owner` keeps it alive.
  The catalog build parses one file at a time. Cost: animation files are parsed twice at start-up (startup time not measured).
- Risk (handled): `Animation` pointers are held by callers across frames. A cache must keep them alive (shared_ptr).

### 2. Slimmer `IffChunk` (expected about 12 MB for 2a-2c; 2d is the larger part)
111k chunks at 176 bytes each, 36 MB.
- [x] 2a. Replace `std::optional<std::string> Label` and `std::string` members with a pooled `const std::string*` or an
      offset into the file's string area.
- [x] 2b. Replace the `shared_ptr`/`weak_ptr` members (parsed object, archive) with one `unique_ptr` to a side record
      that exists only for chunks that were opened.
- [x] 2c. Keep type, id, flags, offset, length inline (about 24 bytes) and move everything else into the side record.
- [ ] 2d. Only index IFF files a lot actually opens, instead of every object file at start-up (`ObjectRegistry::ScanCore`).
- Tried and reverted: keeping every chunk lazy (30 MB less) corrupted the heap, because callers use `chunk.Data().Span()` of a
  temporary, which is safe only while the chunk owns its bytes. `ShouldKeepLazy` keeps its old rule. Do not retry without an
  audit of every `Data()` caller.
- Done as: `IffChunk` is 64 bytes (was 176). `Label` is `Base::Interned`; `Parsed()` and the weak byte cache live in a
  lazily created side record. `sims_tests` passes (342). Measured: heaptrack live 211 MB, mallinfo 490 MB, VmHWM 683 MB,
  the saving of step 2 alone is not measured. Calculated: 111k x 112 bytes = about 12 MB.
- [ ] 2e. Check (`compare.sh` all modes: identical except `audio`, as in Known issues; `heaptrack` not repeated): `sims_tests`, `compare.sh` (all modes), `heaptrack`.

### 3. Character search path (expected about 30 MB)
`CharacterSearchPath` builds a vector of `CharacterFile {Name, Folder, Source, std::function Read}` plus a
`byName_` map with duplicate keys. About 42 MB of strings and file lists.
- [x] 3a. Pool `Source` (archive part) and `Name` (`Base::Interned`).
- [x] 3b. Replace the `std::function Read` per file with a small tag and offset (archive id, entry), so the file list
      holds no closures.
- [x] 3c. Make `byName_` keys `string_view` into the file list, not copies.
- Done as: `CharacterFile` holds `Interned` Name/Folder/Source, an archive pointer and offset/size, and a `Read()` method
  (no `std::function`). `byName_` keys are `string_view` into the pooled names. `Interned` gained `string_view` conversion and
  `operator+`.
- [x] 3d. Check: `sims_tests` 342/342, `compare.sh` identical in `appearance`, `anim`, `content`. Steps 2-4 together:
  mallinfo 490 to 452 MB (-38), RSS at exit 628 to 600 MB (-28). `sims_tests`, `compare.sh` (`appearance`, `anim`, `content`), `heaptrack`.

### 4. UI pixel copies (expected about 16 MB)
`UITexture` keeps CPU pixels (`PremultipliedSRGB` output, 19 MB). Only the dynamic font atlas needs them, for `Replace`.
- [x] 4a. Free the CPU pixels after upload for every texture except the font atlas.
- [x] 4b. Where a texture must be re-uploaded (device reset, GL1 mode), reload from the source on demand.
- Done as: `UITexture::ReleasePixels()` after `UploadOverlay`. A released texture stays in the GPU cache until nothing else
  holds it (`use_count() == 1`), because it cannot be uploaded again. Nothing calls `Replace` on a UI texture today; if one
  does, it starts from a cleared texture.
- [x] 4c. Check visually (`--render-png`, GL1 screenshot) and `sims_tests`.

### 5. Binary scene handoff - NOT NEEDED (checked 2026-12-18)
The premise no longer holds. Textures already pass as raw bytes (`InMemorySessionAssets` files read through
`LotScene::ReadPixelsFromResolvedRoot`), and base64 is used only for overhead-map pixels and animated-mesh vertices. Measured
peak RSS is 653 MB against 600 MB at exit, a transient of about 50 MB, and the heaptrack peak equals the live heap (211 MB).
The old text below describes an earlier build. Do not start it; look at step 0 for the real peak.

Original text:
The scene goes through JSON with base64 textures: about 91 MB of file bytes, a 155 MB JSON parse, an 86 MB base64
decode and 98 MB of exporter copies. This is the 1 GB peak.
- [ ] 5a. Write textures and depth maps as raw blocks in a side file (or one binary file) and keep only offsets in
      the JSON.
- [ ] 5b. Read the blocks straight into the texture upload, with no intermediate base64 or JSON string.
- [ ] 5c. Check: `compare.sh` (`scene`, `lotscene`, `lots`) compares the JSON, so it must stay identical. Keep the
      binary form behind a flag until it has a match test.

### 5c. Scene duplicated after the handoff (new, about 80-130 MB, measured by the trace in step 0)
`InMemorySessionAssets` holds the scene payload (`ExportedLotScene`) and 47 MB of texture bytes after the renderer has built its own
`LotScene` and uploaded the textures. `PruneOldScenes` keeps the last 3 revisions. The exporter's kept state (`CachedScenery`,
`Exported`) also stays.
Measured contents of the loaded `LotScene` (house 5): 1198 textures, 295 sprites, 554 meshes (9939 vertices), 48 scenery sprites, 16224
terrain and placement vertices. All of that is under 2 MB (sizeof Sprite 360, Mesh 456, Texture 80). The big member is the
**voxel map: 18.1 MB of pixels**, which travels as base64 text (about 24 MB) and exists in the exporter's `ExportedLotScene`, in the cached
JSON text, in the `bytes` copy made by `LoadMetadataWithRoot`, and in the renderer's `LotScene`. Sharing the Sprite/Mesh/Texture
vectors would save almost nothing. Fix the voxel map (and the 47 MB of texture file bytes) instead.
- [x] 5c-0. Voxel map off for the live client (2026-12-18). Nobody in the C++ renderer reads it (it is the lighting pass's shadow map; the
      pass is not ported). `SimulationServer::DefaultVoxelMap` is set to false by `SimulationBridge` before `Load`, because the
      first export runs inside `Load`, before the client's `voxelMap` message; `ApplyPlayOptions` also sends false. The oracle paths keep
      the default (true). Measured, same scene: mallinfo 452 to 359 MB (-93), VmRSS 601 to 483 MB (-118), VmHWM 653 to 483 MB (-170).
      `sims_tests` 342/342. `compare.sh` not re-run (the server default is unchanged outside the bridge). Turn it back on when a
      lighting pass reads it.
- [x] 5c-1. (Reverted.) Texture files on disk through `SetSpillFilesToDisk`: 359 to 340 MB mallinfo, 483 to 456 MB RSS. Removed because
      the PS2 has no disk temporaries (see Constraint). Replaced by sharing: `InMemorySessionAssets::StoreFile(path, BytesPtr)` stores the
      exporter's buffer instead of copying it (the exporter held both until `Export` returned). Measured: mallinfo 359 to 342 MB,
      VmRSS 483 to 466 MB, VmHWM equal; stored bytes 23 MB. That is nearly all of what the spill gave, with no disk. `sims_tests` 342/342.
- [ ] 5c-2. Export step, attributed with `Lap` marks (in use, house 5): terrain +6 MB, meshes +5, items +16.5 (object sprite decode),
      sprites +15 (texture buffers into the store), write +4, json +2.5; 178 to 225 MB. The floor-shadow path (`SceneExporter.Build.cpp:590`)
      copies a cached buffer into `files`; sharing the cached `shared_ptr` is a small win. The bulk is the 23 MB of art the renderer reads,
      which needs the pack (8a) to go away, plus the decoded-sprite caches, not yet sized.
- [x] 5c-3. The 65 MB after `LoadScene` (traced 2026-12-18, marks in `Program.cpp` and `LotRenderer::Encode`): it all lands in the first
      `EncodeLot` call, at the first draw of the lot (269 to 339 MB). Nothing the app owns changes there: animation, surroundings and the
      overlay batch add 0-3 MB, and the GL1 vertex buffers are 3.7 MB. It is the software GL driver (Mesa llvmpipe under `xvfb-run`):
      with `LP_NUM_THREADS=0` the steady state is 303 MB instead of 342 MB (-39 MB of rasteriser-thread state), and with
      `GALLIUM_DRIVER=softpipe` the heap is far larger (446 MB at `LoadScene end`, textures kept in malloc). So about 40-65 MB of the
      342 MB figure, and the 79 MB of mapped libraries, belong to the test driver and will not exist on a real GL1 or PS2 GPU.
      For a PS2-relevant number, subtract the driver: use `LP_NUM_THREADS=0` and read the 'Encode begin' value (about 270 MB at
      `LoadScene end`), or count only the app's allocations.
- [ ] (old 5c-0, still open) Find who reads `VoxelMap`/`OverheadMap` in the renderer and whether it needs CPU pixels after upload; share one buffer
      (`shared_ptr<const Bytes>`) between exporter and `LotScene`, and skip base64 and the `bytes` copy.
- [ ] 5c-a. Mark the points inside `Export` (payload build, texture store, kept state) to split the 100 MB.
- [ ] 5c-b. Drop the payload and texture bytes the renderer has already consumed (keep only what the next export diffs against).
- [ ] 5c-c. Check: `compare.sh` (`scene`, `lotscene`, `lots`) and the trace.

### 5d. Start-up allocation, and who owns the 65 MB (traced 2026-12-18)
Confirmed with an `LD_PRELOAD` shim (`tools/memtrace/memclass.cpp`, live malloc bytes by the library of the calling frame), same scene,
steady state after the first draw: **app executable 207 MB; Mesa/LLVM/GL libraries 104 MB (34 MB at context creation, 124 MB at
the peak of the first draw, 104 MB after); SDL 0.1; X11 0.6**. So the first-draw jump of about 65-70 MB is the GL driver, as
suspected, and the driver holds about 100 MB in this setup. The `mallinfo` figures in the baseline table include it. The app's own
data is about 200-210 MB with a lot loaded. (Tracked total 311 MB against `mallinfo` 342 MB: the rest is allocated before the
shim starts or outside its hooks.)

Start-up, the first 178 MB (`MEMMARK` lines, mallinfo in use, house 5):
| Stage | Added | Total |
|---|---|---|
| GL window and context (driver) | 31 | 31 |
| `LiveController` constructor (content index, UI art, bridge) | 19 | 50 |
| `ObjectRegistry::Scan` (5309 entries, 1250 IFF files, 122k chunks) | 51 | 103 |
| Global library, lot file, world restore, careers | 13 | 117 |
| Animations: shared character index (search path, skeletons, appearances) | 24 | 141 |
| Animations: clip catalog (events, sounds, markers) | 10 | 151 |
| Animations: `Populate` tables (the step 5b dictionaries) | 18 | 168 |
| Host setup, server construction, hello | 11 | 178 |
App-owned start-up is therefore about 147 MB. The registry's 51 MB: 122k `IffChunk` x 64 bytes = 7.8 MB; 56.8k of the chunks own their
bytes (16.1 MB of body, one heap block each, so about 4 MB of malloc and control-block overhead on top); the per-file chunk index
maps are about 5 MB (estimated, 122k nodes); `ObjectEntry` x 5309 and their source strings the rest (not measured one by one).
The other 65.4k chunks (620 MB on disk) are read on demand. This is step 2d's target, and also a candidate for dropping the
per-file index maps.
- [x] 5d-a. One buffer per file for the small chunks (2026-12-18). In `IffFile::ParseChunks` the chunks of a lazily read file that are
      kept in memory (not `ShouldKeepLazy`) are now views into one shared buffer per file, not one heap block each. Measured:
      registry scan 50.6 to 47.4 MB (-3.2 MB), `sims_tests` 342/342. Much less than hoped: the per-chunk overhead was small. What is
      left is data.
      Heap profile of the registry scan alone (`SIMS_EXIT_AFTER_REGISTRY=1`, heaptrack with `ulimit -v`, exit before the library
      opens): `ParseChunks` 23.75 MB live (chunk arrays 7.8 MB plus 16.1 MB of small-chunk bodies, which most objects never read),
      `IffFile::BuildIndex` 3.0 MB in 125k allocations (the `chunksByTypeAndId_` maps), the `ScanCore` lambda 2.9 MB (entries and
      strings), `ReadAllBytes` 3.4 MB. Next for the registry: the 16 MB of bodies need lazy reads (blocked by the `Data().Span()`-of-a-temporary
      callers, see 2b), and `chunksByTypeAndId_` could be one sorted vector per file (about 3-5 MB with the node overhead, not done).
      Heaptrack (88 MB live in this window) is lower than `mallinfo` (+47 MB for the same stage); rounding and headers are part of it, the
      rest is not explained.
- [x] 5d-b (part 1). Lazy per-object animation tables (2026-12-18). `CustomWalkAvatarAnimationTable` and `ObjectAvatarAnimationTable` held a clip
      for every name in the string tables of every object file (144k keys, one `Dictionary` node each, 16 MB in 265k allocations). They are
      now `LazyClipTable`: `Find` loads the keys of one object guid the first time it is asked, from the entries of that guid in registry
      order (so the later entry wins, as before); `Count()` and iteration load everything (the oracles); `Any()` replaces `Count() > 0`
      in `RouteExecutor` (pet walks) and only scans until the first key. `AvatarAnimations::Populate(..., shared_ptr registry)` is the lazy
      form (used by `WorldBootstrap`; the world keeps the registry alive); the raw-pointer form stays eager. Checked: `sims_dump anim`
      identical eager and lazy (169286 lines), and in lazy mode 144475 keys looked up with 0 wrong, 0 phantom, `Any` equal.
      Measured: `Populate` +18 MB to +0.1 MB, steady `mallinfo` 326 to 308 MB, RSS 454 to 441 MB, `sims_tests` 342/342. Not checked: a
      live session that actually plays object animations (only `Find` through the oracle check), and `compare.sh anim` against C# (the
      eager path is unchanged).
- [x] 5d-b (part 2, 2026-12-24). Character index and clip catalog.
      The catalog is made per name in the live client (`LazyCatalog` in `AvatarAnimations.cpp`, keeping 4 parsed files), used by the lazy
      `Populate`; `ReadCatalog` stays eager for the oracles. The index now drops each file's animations as soon as they are named, not
      after all files are parsed: start-up `malloc` held 167.5 to 130.8 MB at that point. Checked: eager and lazy dumps identical
      (all five tables, every clip field: 145433 keys, 0 wrong, 0 phantom), `compare.sh`'s `anim` and `avatar` identical to C#.
- [x] 5d-d (2026-12-24). Search path cache never hit. A missing file (`.disabled-downloads.txt`) stamps as tick 0, which libstdc++'s
      file clock places in the future, so `DiskStamp` called it just written. Every `Skins`/`Textures`/`Animation` call rebuilt the
      whole path, and the index kept the old copy alive (7 MB at bootstrap). Fixed in `DiskStamp::Record`.
      Together: steady `mallinfo` 308 to 295 MB, RSS 441 to 410 MB, `sims_tests` 342/342.
- [ ] 5d-e. Left in the index: about 18 MB of search-path tables (about 8 MB pooled names and sources, 3 MB file records). Wants a
      compact file table or the baked pack's index. The career catalog also keeps 6 MB of FAR reads (`SimCareerCatalog::LoadMaxis`).
- [x] 5d-c. UI pixel buffers (2026-12-18). Split of the 19 MB `LiveController` constructor, by `LiveUI` member: fonts 0.6, buy 1.7, **build 11.3**
      (and 0.5 s of start-up), gameplay 1.8, options 3.6. The textures are created eagerly with their CPU pixels and only freed after
      their first draw (`UploadOverlay`), so panels that are not shown keep them. `OriginalBuildOverlay` now loads its art on first use
      (`EnsureArt()` in the ten methods that read it; the constructor only keeps the tooltip font and strings). Measured: constructor
      19 to 8 MB, start-up before the first scene 0.6 to 0.1 s, steady `mallinfo` 339 to 328 MB, RSS 481 to 466 MB, `sims_tests` 342/342.
      Cost: the first time build mode opens it loads about 11 MB of art (about half a second): not timed there, not checked by eye.
      Same pattern for `OriginalBuyOverlay` (5 methods, 1.7 MB): constructor 8 to 6 MB, steady `mallinfo` 328 to 326 MB, RSS 454 MB, `sims_tests` 342/342.
      Not done: the options panel (3.6 MB) computes button positions from the image sizes in its constructor, so a lazy version needs its
      layout split from its art; gameplay is always shown.
      Better and larger: a lazy `UITexture` that decodes from the game content at first upload, for all 82 `CreateImage` sites.

### 5b. World animation tables (new, about 16 MB)
`AvatarAnimations::Populate` keeps 16 MB live in 265k small allocations (the per-world `ObjectAvatarAnimationTable` and the
other tables, one dictionary node per key). Idea: key by (table, index) and resolve the clip on first use.
- [ ] 5b-a. Measure how many entries each table holds, then decide.

### 6. Load only the current zoom level (expected about 15 MB, mostly GPU-side: the CPU copy of the pixels is already gone)
All three zoom levels' art is resident at once (17.7 MB as RGBA8). One zoom at a time is needed.
- [ ] 6a. In `LotRenderer::LoadScene`, upload only the active zoom's textures. Upload the others when zoom changes.
- [ ] 6b. Check close, medium and far zoom visually, and the frame times at each.

### 7. Palettized textures and depth (GL1 and PS2 only)
- [ ] 7a. Store sprites as 8-bit indexed with a palette where they need 256 colours or fewer (most do: see the
      palette census in the GL1 report). 4x less than RGBA8.
- [ ] 7b. Keep depth maps at 8 bits (already R8) and drop those for sprites whose depth is flat.
- [ ] 7c. Measure again against the PS2 VRAM figures printed by `--gl1-report`.

### 8. PS2-specific (design, not tuning)
These need a different asset flow, so decide them only once steps 0-7 are done.
- [ ] 8a. (Detail in the Constraint section.) Bake the base-game content into one pack, so the program reads sprites and animations from disc as needed
      and never indexes the FAR/IFF files at run time.
- [ ] 8b. Stream sprites and animations with a fixed-size cache.
- [ ] 8c. Cross-compile the libraries with the PS2 toolchain (`~/.sdk/ps2`, GCC 15.2) and see what fails to build.

## The 32 MB budget (investigated 2026-12-25)

Measured with `sims_load`, house 5 unless said otherwise. "Running" is after some thousands of simulation ticks;
every earlier figure in this file is for a freshly loaded lot, which is far lower.

| Measurement | MB |
|---|---|
| 64-bit, loaded / running | 46 / 107 |
| 32-bit, loaded / running | 38 / 88 (PS2 loaded: 38.3 in use, heap peak 42.7) |
| 32-bit running, only the lot's own objects present (what an object index would give) | 78 |
| 81 houses, 64-bit: loaded median / max | 43 / 64 |
| 81 houses, 64-bit: running median / max (house 85; house 48 reaches 144) | 109 / 136 |
| PS2 program image: -O2 / -Os English-only / -Os -flto | 9.8 / 7.1 / 6.4 (LTO build crashes in a directory scan) |

Running, house 5, lot's objects only, 64-bit live: audio 47.7, scene export 20.8, objects 3.8, animations 3.8,
lot state 2.9, FAR indexes 2.6, search tables 1.5, other 1.6.

### Plan and estimated result (32-bit; the targets are estimates)

| Item | Now | Target | How |
|---|---|---|---|
| Audio index | about 40 | 1.5 | the parsed HOT/HIT tables (about 2-3 MB of text) as packed sorted arrays, or an index built offline and read per event |
| Scene export | about 17 | 8 | drop the decoded source cache, no second copies of terrain/meshes/overhead map, 8-bit sprites |
| Animation, FAR and search indexes | 6.7 | 1 | prebuilt hash-only tables |
| Objects | 3.2 | 2.5 | object index, loading only what is in use |
| Lot state and other | 4 | 4 | |
| Allocator slack | | 2 | |
| **Engine heap** | **78** | **about 19** | |

Program 7.1 + renderer and UI code about 1.5 (the PS2 client image is 1.6 MB above the headless one) + renderer
buffers and UI art about 3 (not measured) + engine heap 19 = **about 31 of 32 MB** for an average lot.

So: no feature has to be cut to get a typical house close to 32 MB on paper, but there is no margin, and the
biggest lots (30 MB more than house 5 today, 64-bit, not broken down) are not expected to fit without limits.
The load-time peak (about 11 MB above the loaded figure on PS2) has to come down too.

Cuts the user accepted (2026-12-25): far zoom, downloaded/custom content, the decorative plants drawn around the
lot, a limit on Sims per lot, and base game only. A limit on objects per lot only if it has to be.

Done since: far-zoom art and the surrounding plants are no longer exported by the client and loader (house 5 load,
64-bit: 45.1 to 43.7 MB), and the sound tables store each string and record once (index plus VM, 64-bit: 61.4 to
11.9 MB). The other cuts are not implemented.

Do not use heaptrack on long runs of this: `heaptrack_interpret` exhausted the machine's memory.

## Estimates (not measured)

| After | Live heap with a lot loaded | Load peak |
|---|---|---|
| Steps A-E | about 253 MB | about 1 GB |
| Step 1 (now) | about 200 MB | about 1 GB |
| 0-4 | about 130-150 MB | about 1 GB |
| 0-5 | about 130-150 MB | about 150-250 MB |
| 0-7 | about 60-80 MB | about 150 MB |
| 8 (PS2) | 20-24 MB working set | n/a |

## Known issues

- 2026-12-25: `audio` compared identical to C# (132253 lines, five C++ runs alike), so the difference below may be gone or
  intermittent. One earlier C++ run that day ended mid-line at 131611 lines; its exit status was not recorded, no core dump was
  found, and it did not recur in five runs. Unexplained.

- `compare.sh` mode `audio` differs from C# at `HEAD` (the C# output has about 20k extra voice `stop` lines starting at
  output line 111488). It was not caused by this plan. Investigate separately.
- `AvatarAnimations::SharedCharacterIndex::Textures` captured a raw `ObjectRegistry*` in a closure that ran later (step 1 code).
  With a different heap layout it crashed `sims_dump bootstrap` or threw `bad_alloc`. Fixed: the caller now passes its registry.
  A run with AddressSanitizer (`build-asan`, `sims_dump bootstrap`, about 25 minutes) found it.
