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

## Content left out (changes what is seen)

| Cut | Measured | Upstream |
|---|---|---|
| Near-zoom art not exported; the medium art is scaled up | part of 117 to 45 MB | no |
| Far-zoom art not exported; the medium art is scaled down | 45.1 to 43.7 MB with the next | no |
| Decorative plants around the lot | see above | no |
| Lot enhancements (3+ stories, basements) gated off | not measured | no |

## Tried and dropped

| Idea | Why |
|---|---|
| Spilling scene textures to disk (saved 17 MB) | the PS2 cannot write temporary files |
| VU1 for Sim skinning and projection | at most about 10 ms of a 107 ms frame for a large change |

## Under consideration

Per-Sim boxes and cached strips for sprite depths; the GS writing depth directly; a cached background for the
unchanging part of the view; a resumable simulation tick; sprites converted to the GS's format when the disc is
built; 16-bit vertex data.
