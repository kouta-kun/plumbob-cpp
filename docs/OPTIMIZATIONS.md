# Optimizations

Every memory and speed optimization made for the PS2 target, so each can be weighed for the PC port later.
**Add an entry here with every new one**: what it does, what was measured, and whether it is worth upstreaming.

**Upstream** is a first guess about the C# port, not checked against its code:
`yes` = the idea applies and costs little fidelity; `maybe` = depends on how the C# does it, or trades something;
`no` = specific to C++, newlib or the PS2.

Figures are for house 5. "PCSX2" means the emulator, not hardware. Memory details are in [MEMORY-PLAN.md](MEMORY-PLAN.md).

## Reading less and decoding less

| Optimization | Measured | Upstream |
|---|---|---|
| Keep each sprite's palette and frame sizes; decode pixels only to make a missing texture (`CachedSpriteShape`) | 10 min of play: sprite data read from disc 122 to 9 MB; animation building 64 to 29 ms/frame (one run each, with logging) | yes |
| Object index and animation catalogue built ahead and put on the disc (`tools/index`, `make_iso.py`) | object scan 43.9 to 8.7 s, catalogue 18.7 to 6.4 s (PCSX2); +2 MB of disc | maybe: helps load time |
| IFF chunk bodies read on first use; loose files and art opened lazily | registry scan 88 to 74 MB; steady use 298 to 281 MB | maybe |
| Animation tables and clip files parsed on first use | about 53 MB (lazy clips), 18 MB (per-object tables) | maybe |
| Search path cache: a missing file no longer defeats it | see MEMORY-PLAN 5d-d | maybe: check the C# for the same miss |
| Read on demand: character files, UIText.iff, global library, floors.iff, work.iff | part of 117 to 45 MB headless | maybe |
| Other languages' strings stripped from GameData's IFF files when the disc is built | UIText.iff 2.2 to 0.13 MB, Objects.far 72 to 66 MB; with the next two, lot load 62 to 42 s, 71 to 38 MB read | maybe: an installer or packer could |
| `animations.idx` (0.6 MB) kept in memory, not read piece by piece | it was 12 MB of reads a load | no |
| Files laid out on the disc in the order a load reads them | measured with the above | no |
| Catalog names and descriptions (CTSS) carried in the object index; a catalog page lists entries once, not three times | buy category 14 to 4.6 s and 13 to 3.4 s; index +0.14 MB | maybe: the single listing applies to the C# if it repeats it |

| A scene built again (a wall or floor laid, the camera turned) lists the last one's sprite textures again, with nothing read or decoded: a new lot file had started the table empty, and every object's art was read to write files the session folder and the renderer already held. What a turn of the camera drops is remembered for the turn back | a wall, house 5: about 100 reads and 6.5 MB to 0-10 reads and under 0.7 MB; its export 7.5 to 1.1-1.4 s with fast CDVD, 9.2-9.9 to 1.0-1.5 s without. Turning the camera: about 100 to 69 reads the first time, 7 turning back (export 1.4 s without fast CDVD). Highest address used no higher; picture unchanged | yes, if the C# decodes and writes the art again on a rebuild: check |
| `ArtPictures.bin` on the disc beside `walls.iff` and `floors.iff`, not last | the seek distance of a wall's reads 30-430 MB to 0-70 MB, of the load's scene export 2.4 to 1.6 GB; a drive's seek times are not measured | no |

Disc cache block size, worked out from a log of every request (load, four walls, a turn): with the same 832 KB, 32 KB and
16 KB blocks read less data (32 and 26 MB of 42 at load) but in more reads and more seeks (505 and 595 to 370), and
reading ahead when a miss follows the last one changed little. The blocks stay 64 KB.

## Holding less

| Optimization | Measured | Upstream |
|---|---|---|
| Sound tables: each patch record and string stored once, indexed by sorted arrays | index and VM 61.4 to 11.9 MB | maybe: the duplication came partly from the C++ translation (C# references became copies) |
| Audio index and sound VM built on first use | about 25 MB | maybe |
| Decoded sprite cache held to 4 MB | 127 to 114 MB | maybe |
| Compact records: IFF chunks, FAR indexes, search tables, `Base::Json`, `Base::Dictionary`, shared person-type records | 102 to 68.5 MB (64-bit headless) | no |
| String pool; pointers in place of copies of `CharacterFile` | about 29 MB | no |
| UI pixel buffers built on use and freed after upload | see MEMORY-PLAN 5d-c | maybe |
| Voxel map not exported to the live client (nothing read it) | 18 MB of pixels, about 24 MB as base64 | yes, if the C# client ignores it too |
| English only option (`PLUMBOB_ENGLISH_ONLY`) | smaller program | no |

## Passing data between simulation and renderer

| Optimization | Measured | Upstream |
|---|---|---|
| Exported scene handed to the client as structs, not JSON | part of scene ready 187 to 110 s; client reading it 30 s to under 0.2 s | yes, where both run in one process |
| Animation frames handed over directly (`DirectAnimationSink`) | not measured separately | maybe |
| Client reads simulation objects directly and derives values when shown; no state message | removes about 65 ms of JSON and 7 ms of parsing a frame | maybe: couples client and simulation |
| Simulation stepped from the render loop with a time budget (PS2 only, `InlineBudget`) | clock and menus work; a tick is still not interruptible | no |

## Drawing and maths (PS2 renderer unless said)

| Optimization | Measured | Upstream |
|---|---|---|
| Matrix maths without newlib's double-precision `fmaf` | frame 201 to 107 ms playing (with the next two) | no |
| Terrain triangles culled before their colours are converted; cached gamma; inline rounding | terrain 44 to 6 ms in that run's view | no |
| Terrain grouped into blocks of eight tiles, off-screen blocks skipped | terrain 13.0 to 7.6 ms paused; picture identical | maybe: the ground around the lot is mostly off screen there too, but a GPU cares far less |
| Render thread sleeps until the next refresh (old blank signals drained first) | stuck clock fixed | no |
| Sprite depths written only under each Sim's own rectangle (overlapping ones merged), not one box round all of them | about 3-4x alone; with the next two, 18-147 to 1.6-3.9 ms/frame; no depth differences under the Sims | maybe: the PC's fixed-function path could, if it wrote depths after the avatars are known |
| The soft-edge pass no longer lists each depth sprite a second time | about 2x alone | maybe: check which passes reach the C# depth write |
| Depth runs packed one to a quadword, depth values from a table per sprite | 1.1-2.5x, measured with the duplicate still there | no |
| C library locks without kernel semaphores (`ps2/locks.cpp`), as `ps2/mutex.cpp` does for pthreads | lock overhead in an animation update about 12 to 2 ms (separate runs) | no |
| Sim meshes drawn by VU1 from the client's vertex buffer (`ps2/vu1.cpp`); posing is still done by the EE | Sims 15.3 to 5.6 ms/frame paused; picture identical | no |
| No frames drawn until the first lot is up: only a loading box | the main thread was drawing an empty screen at the loader's expense; effect not measured | no |

## Content left out (changes what is seen)

| Cut | Measured | Upstream |
|---|---|---|
| Object, wall and floor art and its depths stored at half width and height (`SceneExporter::HalfArt`, `Base/HalfImage.hpp`), drawn scaled up; interface, fonts, speech icons and Sims stay full size. Halved as each picture is made; full-size pictures, wall and depth caches dropped after each scene, decoded sprite caches held to 512 KB each | in use 29.3 to 24.4 MB at scene ready and 31.6 to 26.5 MB after play began, highest address used 45.8 to 41.4 MB; textures 1.1 to 0.8 MB and depth maps 0.3 to 0.1 MB of that (the rest, from the caches and scene files, not split). Picture softer, thin railings coarser; placement and Sim depth order as before (PCSX2) | no |
| Near-zoom art not exported; the medium art is scaled up | part of 117 to 45 MB | no |
| Far-zoom art not exported; the medium art is scaled down | 45.1 to 43.7 MB with the next | no |
| Decorative plants around the lot | see above | no |
| Lot enhancements (3+ stories, basements) gated off | not measured | no |
| Downloaded content, expansion marker files (`Ranger*.iff`) and `SkinsBuy` left off the disc; `ExpansionShared.far` trimmed of all `.iff` but `work.iff` | disc 0.53 to 0.43 GB; expansion notices gone | no |

## Tried and dropped

| Idea | Why |
|---|---|
| Spilling scene textures to disk (saved 17 MB) | the PS2 cannot write temporary files |

## Dropped until needed again

House 5 played for a few minutes (PCSX2). Reload times are CPU time in the emulator; disc times assume a 4x DVD drive
(5.4 MB/s at best, a seek about 100 ms), which PCSX2 does not model.

| What | Effect | Cost when wanted again | Upstream |
|---|---|---|---|
| Animation curves kept as the files have them (a seventh of the size) and decoded when sampled: those of the last 2 s stay, older ones only within 256 KB (`PackedCurves`) | 82 clips in 4 min of play: 2.4 MB of floats before, about 0.6 MB now, and it grows a seventh as fast | 2 ms for a 30 KB clip, 8 ms at most; no disc; about 0.2 a second beyond first uses | no |
| Curve files read for a clip's root motion are not kept | 0.33 MB after the same 4 min | the file read again if two clips share it | maybe: check the C# dictionary |
| The exporter keeps no copy of the static terrain and meshes beside the scene it exported; a rebuild takes them from that. Terrain and meshes are moved into place where they are, and the terrain arrays (exporter and renderer scene) are kept in pieces | Exporter allocations 2.48 MB to 1.59 MB while playing, and no second copy during a re-export | none (arithmetic only) | maybe |
| The renderer's scene keeps no array of the ground as drawn: it is worked out from the placement vertices a vertex at a time (`LotScene::TerrainAt`) | 0.31 MB, and one large allocation fewer at every re-export | none | no |
| Large pictures in the loaded lot file (its thumbnails) stay on the disc (`IffFile::OpenDeferring`) | 0.3 MB of 0.38 | a read when the lot is rebuilt (a build mode edit, which also holds them again) | no |
| `GameData/Sprites.iff` (speech balloons, icons) read a picture at a time | about 0.34 MB | one small read, up to about 0.12 s if not cached; 8 in 6 min of play | maybe |

## Large allocations split

| What | Effect | Upstream |
|---|---|---|
| Lot meshes share vertex buffers of 2048 vertices (64 KB) instead of one for all of them; the last scene's buffers are freed before the new ones are made | the re-export asked for 512 KB in one piece | no |

## Recovery when memory runs out

**A sweep of everything that can be made again** (`ps2/client.cpp`). Between frames the drawn scene, its textures and
buffers, the exported files and every cache are dropped and made again; the world is not touched. It runs after an
allocation refused in work that only draws (`Base::Redo`); a refusal anywhere else, or within 10 s of a sweep made for
one, ends the game as before. It can also run when no block of a given size is to be had
(`EXTRA_CXXFLAGS=-DSIMS_SWEEP_BELOW_KB=256`), which is off: at 256 KB it swept in runs where nothing was refused.
The price is a freeze of 11 to 16 s. PCSX2, house 5, with the region cut to 1 MB and 2 MB of ballast to provoke
failures, six input timings, runs that stopped: 6 of 6 without it, 3 of 6 sweeping only after a refusal, 2 of 6 with
both triggers. It frees about 6 MB, but the largest free block afterwards is often only 170 to 260 KB. Sweeping only
after a refusal, 3 of the 7 refusals seen were outside drawing, and each of those ended the run.

## Memory

| What | Effect (PCSX2, house 5 loaded) | Upstream? |
|---|---|---|
| PS2 built with `-Os`, keeping `-O2` for the 13 files in `ps2/build.sh`'s `FAST` list | program 11.07 to 7.52 MB (plain `-Os` 7.30); frame rate playing and draw time paused as at `-O2`, lot load 40.1 to 42.1 s. Plain `-Os`: about 30% fewer frames, load 43.9 s | no |
| gsKit queue 2 x 256 KB, not 2 x 1 MB, and its unused persistent queue 4 KB, not 64; drawn at 192 KB read off the queue itself (texture uploads count) | 1.55 MB (1.3 MB by scene ready); one more queue drawn a frame, no difference in frame time or picture | no |
| Interface pictures of up to 256 colours held as palette indices until their one upload (lossless) | about 2.7 MB | maybe: helps any client that loads the panels early |
| Sim mesh binding tables in 2-byte numbers, face list not stored twice | small (under 0.3 MB; the tables were never large) | no |
| Vertex buffers keep only what the PS2 draws with: ground 48 to 12 bytes a vertex, meshes 48 to 32 (VU1 reads the new layout) | vertex buffers 4.0 to 1.5 MB, picture unchanged | no: the PC shaders read the rest |
| Sprites and meshes of no object sorted to the front, so an animation frame replaces the tail: no second copy of the unmoving ones | with the next three, data in use 34.2 to 31.8 MB, picture unchanged | yes: the C# copies them too if it keeps a second list |
| No overhead map where nothing draws with it (the PS2): it was held three times, about 2 MB | measured with the above | no: the PC shaders use it |
| Only the scene last read is kept, not the one before (PS2) | not seen at load; a scene a change | no |
| Scene builder's ground colours in bytes, not integers | measured with the above | no |
| Object sprites kept as indices and a palette (lossless), and their RGBA not cached (PS2) | about 0.4 MB; data in use 31.8 to 31.4 MB, picture unchanged | maybe: any client that uploads palettized textures |
| Disc file table (`ps2/vfs.cpp`) as one sorted array with shared directory names, not a `std::map` of shared nodes | about 1.1 MB (23,700 allocations to 2) | no |
| Interface pictures waiting to be drawn are also deflated (level 1), on top of the palette indices | 0.86 MB (1.08 to 0.22 MB); the deflate code adds about 50 KB to the program | maybe: with the row on palette indices |
| Fonts alike share one glyph atlas (several screens load the same files) | about 0.45 MB (19 atlases to 7) | yes: the C# decodes a font per screen if it does the same |
| A pthread mutex is its 32-bit handle (`ps2/mutex.cpp`), not a heap block | 17,300 allocations, about 0.4 MB | no |

The first two: allocated memory 39.9 to 36.9 MB.
The last four: data in use 31.4 to 28.3 MB, at scene ready 29.1 to 26.2 MB, RAM used up to 45.6 to 42.5 MB (program 11.56 to 11.62 MB), paused picture unchanged.

| What | Effect (PCSX2) | Upstream? |
|---|---|---|
| Cache of decoded object art 1 MB, not 4 (PS2): it is only read to make a texture that does not exist yet | data after loading about 2.7 MB less; no clear change in pauses over a 10-minute session | no |
| Code of the neighbourhood screens and buy and build mode (1.6 MB) unloaded while a house is played; its memory holds disc cache blocks, and it is read back from `OVL.BIN` when something calls into it (`ps2/overlay_gen.py` makes the stubs) | data while playing about 1.5 MB less; a disc read on entering those screens | no: a PC has the memory |
| Three leaks on every trip to the neighbourhood and back: the map's pictures stayed in the memory disc (the toolchain's `remove_all` removes only the folder; `ps2/vfs.cpp` now takes the contents along), two caches keyed by the address of an object catalog outlived it (now kept by the catalog), and decoded art keyed by the address of a parsed file stayed until a count limit (now dropped with the lot's server) | house 5, five round trips: 19.4 MB in use after each and 11.7 MB on the map (PCSX2); before, 24.2 then 28.2 MB, about 4 MB more a trip | no: the C# drops them with the catalog, and a PC deletes the files |

At the lot load's peak (RAM used at the true high-water mark 35.3 to 31.1 MB; "RAM used up to" reads lower, being sampled
after trimming). The heap there is fragmented, so what matters is large contiguous blocks:

| What | Effect (PCSX2) | Upstream? |
|---|---|---|
| Vertex arrays converted to the PS2's smaller form as they are built, not after | 1.9 MB | maybe |
| The surroundings' arrays reserved whole instead of doubling | 0.9 MB | yes |
| The surroundings' ground keeps each point once, triangles by 2-byte index (PS2; LotSurroundings returns points and indices everywhere) | about 1.4 MB, picture unchanged | yes for the point list |
| Disc cache of 13 blocks, not 24 (PS2): as many as the unloaded overlay's memory holds, so none of the heap while playing | about 0.7 MB while playing; lot load about 2 s longer | no |
| Route search's cells, links and neighbours in deques (512-byte pieces), not arrays of up to 450 KB; a search that runs out of memory gives up the walk | with a stock 32 MB, no failed searches in a short run, where there were many | no: a PC has the memory |
| The scene exporter's mesh lists are deques, not arrays (one re-export asked for 336 KB in one piece) | that request no longer fails, but a stock 32 MB run still runs out, about as early | no: a PC has the memory |
| A rebuild takes the last scene over: its data is moved, not copied, the terrain and sprite arrays are refilled where they are, and a cutaway change edits the scene it had (PS2, where nothing else holds the scene by then) | with the next four, stock 32 MB runs last 6 to 12 game minutes or more instead of 3.5; most still run out | maybe: a PC client would have to say when it is done with a scene |
| A scene that reuses nothing lets the last one go before it is built | see above | maybe |
| The renderer's mesh lists are deques, with the lot's ground written into the buffer of the last one, its outer ring kept as empty triangles | see above | the deques no; the buffer maybe |
| The lot's ground keeps each grid point once, with 2-byte indices, not six corners a tile: exporter, renderer scene and (PS2) vertex buffer, which is still written over the last one (`Base::CornerList`) | data in use paused 16.5 to 16.1 MB (house 5), heap high-water mark 0.3 MB lower, picture unchanged; the PS2 ground rebuild takes 53-60 ms | yes for the lists (they read as before); the indexed vertex buffer needs an indexed draw in the PC shaders |
| The renderer's sprite and texture lists have spare room for animation frames | see above | maybe |
| The long sprite lists (exporter, animation frames, renderer) are kept in blocks of 8 KB (`Base/ChunkedVector.hpp`) that stay with the list when it is emptied and moved on; the renderer puts the unmoving items first without `std::stable_partition`'s buffer | no request for them as large as the list (over 200 KB was seen) | maybe: a PC has the memory |
| Route search's one-cell-per-tile table in the same blocks, not one array of 128 KB | that request no longer makes a walk be given up | no |
| The exporter's list of the static mesh corners in the same blocks | no request of 160 KB when a scene is built | maybe |
| The check that the speech balloon pictures exist reads their 54-byte headers, not both whole and decoded (450 KB for one, to be thrown away) | not measured (made while looking for the next row's cause) | yes, if the C# decodes them only to check |
| A dialog's job icon is cut from its sheet by decoding only that frame's columns, not the whole sheet (450 KB) | the same: the request that ended long runs at game 15:04 | yes |
| zlib compresses with a 4 KB window and small tables on the PS2: its default state is 64 KB pieces | removes one of the requests that failed | no |

Small blocks (PS2 only, `ps2/pool.hpp`): requests of up to 128 bytes come from a static 2.5 MB pool of 2 KB pages, one
block size a page, with no header, in front of newlib's malloc (4 bytes of header and a multiple of 16 bytes a block).
It is a free-list pool, so nothing has to be known to be permanent; what does not fit goes to the heap. Not upstream: a
PC has the memory.

Stock 32 MB, house 5, game seconds until out of memory, by the seconds between a script's presses of Return (R3) (PCSX2). The
runs differ by the heap's layout far more than by anything else, and end at a few moments of the game's day, so compare
many. All were built with `NeighborhoodFamilies` and `HouseholdAppearance*` kept out of the overlay, without which
runs that pass 9:00 crash. "No pool" is the same build with a pool of one page.

| Seconds between presses | 17 | 19 | 21 | 24 | 28 | 31 | 35 | Median |
|---|---|---|---|---|---|---|---|---|
| No pool | 280 | 264 | 679 | 302 | 397 | 1251 | 345 | 345 |
| 1024 pages, up to 128 bytes | 335 | 354 | 1257 | 997 | 365 | 1242 | 521 | 521 |
| 1280 pages, up to 128 bytes (chosen) | 874 | 352 | 1640 | 1004 | 296 | 1629 | 350 | 874 |
| 1536 pages, up to 128 bytes | 334 | | 1256 | 549 | 367 | | 265 | 367 |
| 1792 pages, up to 256 bytes | 335 | | 1255 | 372 | 296 | | 1008 | 372 |

| What | Effect (PCSX2) | Upstream? |
|---|---|---|
| Blocks of up to 128 bytes from the pool | heap blocks while playing about 91,000 to 18,000; stock runs longer than without in 6 of 7 timings; free in pieces when it stops much the same (2.2 to 5.2 MB, largest 100 to 390 KB; without, 3.9 to 5.5 MB, 94 to 170 KB) | no |
| Textures read, converted and uploaded one at a time; premultiplied in the buffer they were decoded to (PS2: one at a time) | a 256x256 texture no longer holds two extra 256 KB copies, nor every missing texture at once | maybe: the premultiply |
| The PS2 texture converter builds a 32-bit copy of a picture only when it has more than 256 colours | 256 KB less for a 256x256 texture | no |
| Surroundings: road vertices and ground points collected in deques; road meshes cut into pieces of 2046 vertices (PS2) | no more 190 to 260 KB single blocks there; the surroundings no longer appear in out-of-memory stops | maybe: the deques |
| Surroundings' ground written straight into its vertex buffer, the old one released first; its index list a deque | 141 KB twice and another 141 KB block less at a rebuild | no |
| Uncompressed 8-bit BMP textures go to the GS as their indices and palette, with no 32-bit copy (PS2) | no 256 KB request for a 256x256 one; the picture is unchanged | no |
| Depth sprites over 32 KB in an archive read a frame at a time (same result on 2,700 sprites) | no block the size of the whole sprite (141 KB ended three stock runs) | yes: less memory on any platform |
| A Sim texture's bytes moved into the cache, not copied | one 133 KB block less while it loads | yes |
| PS2: requests of 24 KB or more made while a house is played come from a 3 MB region of their own (`ps2/big.hpp`), which also takes what the heap cannot | on stock 32 MB all nine timing scripts ran to their end and two ran past 5,000 game seconds; before, five of the nine ran out between 1,169 and 1,312 | no: a PC has the memory and virtual addresses |
| SHA-1 hashes its input in place instead of copying it | hashing a 66 KB Sim texture asked for 133 KB (the copy doubled when the padding was added), a request that ended several stock runs; now nothing is allocated | yes: less work and memory anywhere |
| PS2: the Sims' textures are put on the disc at half size (`ps2/make_iso.py`) | a quarter of the memory for each (a 256x256 one 17 KB, not 66); Sims are softer | no: a PC has the memory |
| PS2: the compressor's output buffer is allocated once at its bound | packing a full-screen picture asked for 962 KB (a buffer grown by a few bytes doubled), now about 0.5 MB | no: the other platforms use compress2 |
| Each neighbourhood animation frame trimmed to the box that is not the key colour, found and copied 75 rows at a time | the neighbourhood screen now loads on stock 32 MB (a full-screen frame was decoded into 1.9 MB, twice); same picture | yes: less memory anywhere |
| The ground, roads and water beyond the lot are kept over a new scene when nothing they are made from has changed (a hash of those inputs, and the roads' textures being where they were) | a wall stroke's pause goes from about 4.1 s to 1.6-1.8 s: making them again took 2.5 s | yes; where the surroundings have decorations it still makes them again |

## Pictures on the disc in the GS's own form

`ps2/make_iso.py` turns the game's pictures into what the GS draws (`Base/GsImage.hpp`: 4 or 8 bit indices and a palette,
laid out for DMA) with `sims_index --gsi`, under the game's own names; the PC build reads the game's files as before.
`ps2/gs.cpp` draws from the file's bytes where they are.

| What | Effect (PCSX2) | Upstream? |
|---|---|---|
| Sim textures (895) converted when the disc is built: no BMP decode, renumbering or padding at run time, and the GS reads the same buffer the simulation's cache holds | house 5 (3 Sims): in use at scene ready 15.31 to 15.25 MB, highest address 28.15 to 27.93 MB; load 47.2 to 47.3 s (no change); picture unchanged | no: a PC uploads RGBA |
| Interface and neighbourhood pictures (UIGraphics.far), catalog pictures and text converted: overlays upload the disc's bytes; the neighbourhood background comes in 75 row strips and the animation frames cut to their boxes, so nothing is composed or cropped at run time; text is rasterized straight to 4 bit coverage. Larger pictures wait deflated, as pixels did | neighbourhood shown about 1.6 s after the button, from 4.5 s; in use there 8.86 to 8.84 MB, highest address 28.25 to 28.02 MB over two rounds of live, buy, build, map and house; pictures unchanged but for the running water's phase | no: a PC uploads RGBA |
| Wall and floor art composed when the disc is built (`ArtPictures.bin`; for walls see the next row): the scene takes the picture as it is instead of decoding sprites, composing RGBA, halving and making a palette | house 5: in use at scene ready 15.31 to 14.96 MB, highest address 28.22 to 27.36 MB; scene ready 46.7 to 47.0 s and drawing a wall 7.2 to 7.7 s slower (the pictures are read one by one; a real drive's seeks are not measured); picture unchanged | the composing is no use to a PC |
| Walls put together by the GS: the disc has each pattern's art and each style's mask once (GsImage "GSM1"), the mask is written into the frame buffer's alpha bit and the art drawn under the destination alpha test. The ceiling seal is the art drawn again a row higher (its mirrored fill not reproduced); fences, whose rims are softened, stay whole | `ArtPictures.bin` 13.2 to 3.1 MB. House 5 (PCSX2, fast and slow CDVD): scene ready 0.3 to 0.4 s sooner, the re-export after a wall is drawn 0.2 to 0.5 s shorter; draw 1 to 2 ms a frame longer, frame rate the same; memory in use 0.05 to 0.1 MB more (a wall texture holds its own copies of art and mask). Picture as before but for the top rows of sealed walls | no: a PC has the memory for composed walls |
| Roof materials (18) and ExpansionShared's Sim textures (74) converted too | 92 more pictures; no measurable memory change (not yet seen with a roof on screen) | no: a PC uploads RGBA |

## Buy and build mode

RAM = 8.27 MB program + heap break, house 5, PCSX2 with the allocation tracker; buy mode: entered, 16 pages of the
8 function categories browsed, left. Before: 31.5 MB playing, 36.4 on entering, 39.4 after the pages, peak 47.1 on
leaving. After the first five rows: 33.0 on entering, 34.5 after the pages, peak 36.4 on leaving. Build mode did not
finish opening in four minutes before the last row (one preview alone took 33 MB).

| What | Effect (PCSX2) | Upstream? |
|---|---|---|
| Catalog pictures' files deleted once the client has read them (PS2): its scene directory is memory, and every page browsed stayed in it | about 5 MB over 16 pages; browsing now stays level | no: a PC writes them to disk |
| Panel art and price labels of buy and build mode forgotten on leaving (and on changing between the two), read again on the next entry | not measured separately (under 1 MB) | maybe |
| A change of view (entering or leaving buy/build) re-exports the scene only if it would differ: another number of floors, the door and window walls, or a cutaway | no second scene held for a moment: entering 36.4 to 33.0 MB, leaving 47.1 to 36.4 MB | maybe: the C# exports on every change of view |
| Catalog ratings no longer cache an interaction table on each object browsed (which also held the semi-global file it was read with) | not measured separately; probably small | maybe: check what the C# table keeps alive |
| Interface pictures of more than 256 colours also wait for their upload deflated | not measured separately | maybe |
| Roof and foundation pictures of the build panel drawn at their size on screen, not four times it (PS2) | 33 MB to 1.5 MB to make one preview; build mode opens (31.7 to 32.1 MB, peak 34.1) | no |

| Catalog pictures made when the disc is built, by the pages' own code (`tools/index`, `CatalogPictures`): 675 pictures, lossless, 3.6 MB. No pictures are rendered or written to RAM in the game | buy page 4.8 to 1.9 s (mean of 7 full pages), entering buy mode 8.2 to 4.7 s; peak while browsing 34.9 to 32.7 MB; disc build +2 s | maybe: any port could ship them made |
| Neighbourhood background built in strips of 75 rows (PS2); only the drawn box of each layer's first frame kept for it; `CreateImage` takes its pixels instead of copying them; one column decoded of the large backdrop | no 1.9 MB blocks for the background (the neighbourhood still does not fit a stock console: its full-screen animation frames are up to 962 KB a file) | maybe: `CreateImage`, the column decode |
| Family creation and family picker backgrounds as eight strips of 75 rows (on the PS2 disc in the GS's format, elsewhere decoded one at a time); no buy mode or build grid under the creation screen | "Create New Family" opens on 32 MB: it asked for 1.9 MB pieces (backgrounds) and a 3 MB one (the grid of the whole lot), and the picker reopened over the map for 480 KB | maybe: the grid and catalog page under a covered screen |

Not yet: a tool change that does re-export in build mode (walls, doors and windows) holds two scenes at once and takes
the peak to 46 MB.

## The save on the memory card

A card is 8 MB, shared with other games. The desktop build writes a house save 1.66 MB large (the house 385 KB, the
same again for the slot, and once more in base64 in the slot's envelope). Prototype figures in the first three rows are
zlib totals of the files a desktop server wrote for: two new Sims; house 5 played; house 5 after building.

| What | Effect | Upstream? |
|---|---|---|
| No slot copies and no envelope (`SimulationServer::SlotCopies`): only the game's own files are kept, and loading a slot reads them | played house 203 to 64 KB, built 196 to 62 KB | no: the desktop keeps its slots |
| Each file as copies from the disc's copy of it plus the new bytes, then zlib (`Base/SaveDelta.hpp`); a new Sim's file against the disc Sim nearest in size | played 64 to 11 KB, built 62 to 10.5 KB; new family 34 to 24 KB | maybe: any port with a small save device |
| A new Sim's portraits (43 KB of 24-bit BMPs) kept with 16 bits a pixel (lossy: the lowest bits of each colour) | new family 24 to 12.5 KB; a Sim 6.5 KB | maybe |
| A base that is the file's own disc copy not named again in the save | about 50 bytes a file | no |
| Changed files are held in memory packed, unpacked while open, and written to the card as they are | a changed house holds 8 KB, not 400 KB (or 1.2 MB with the slot's); writing the card needs no copy of anything | no |
| Commits write in place, undone from the packed forms if a write fails (`AtomicSaveCommitter::InPlace`): no temporaries, no journal of old copies | a save no longer holds two more copies of every file it writes | no |

On the card there are also `icon.sys` (964 bytes) and the icon (640 bytes); the card gives each file whole kilobytes.

On the PS2 (PCSX2, stock 32 MB): a new one-Sim family is a 7.0 KB save (the Sim's file 56.9 to 6.5 KB, the
neighbourhood 15.3 KB to 340 bytes). House 5 after some play is 384 KB packed to 7.8-8.5 KB, its runtime sidecar
21-31 KB to 2-8 KB, the neighbourhood 16 KB to 590 bytes; with the family, 17-23 KB. A house after building has only been
measured on the desktop (first table rows).

Memory: packing house 5 takes about 1.6 MB for a moment, the largest cost; writing the card needs a 4 KB
buffer beside what is already held; reading a 4-file save at start-up takes under 0.5 MB. The high-water mark of RAM
stayed at 28.5 MB of 32 through saving, reloading, buy and build mode.

## Simulation

| What | Effect (PCSX2) | Upstream? |
|---|---|---|
| "Does the lot have a foundation?" remembered until the foundation changes, not found by scanning all 4096 tiles at every placement test | with the next, the 1.3 to 2.5 s freezes during play are gone (longest pause without disc reads 2.5 to 0.84 s) | yes, if the C# scans too |
| Route search costs in `float`, not `double` (the PS2 emulates doubles). Nearly equal routes may tie differently | measured with the above | no: a PC has hardware doubles |

From the loading profile (PCSX2, after the fixes above: lot load 42 s, of which 28 s waits for the disc): Objects.far
(17 MB read) and walls.iff (4.4 MB) are most of it, with 11 MB read more than once.

Also: posing on VU1; a cached background for the unchanging part of the view; a resumable simulation tick; sprites
converted to the GS's format when the disc is built; 16-bit vertex data.

### Choosing the `-O2` files

PC samples at 1 kHz in an all-`-O2` and an all-`-Os` build, mapped to objects with the link map. Drawing: `ps2/gs.cpp`
is 33% of the busy time playing and 59% paused. `ps2/gpu.cpp` (0.2%) and `ps2/vu1.cpp` (0.6%) are not worth keeping
at `-O2`. Also kept: the three `LotRenderer` files, picking, the client bridge, posing, route search; for loading,
sprite decoding, `FarArchive` and `CharacterSearchPath` (at `-Os` each character of a `find_first_of` is a `memchr`
call) and `UITexture` (a `memcpy` call a pixel). The simulation tick hardly shows in the samples. PCSX2 does not model
the caches, so on hardware `-Os` may do better than measured here. About 2 s of the load is still `-Os` code spread
thinly over many files.
