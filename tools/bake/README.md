# Content bake

`sims_bake <game> [out.pak]` packs the read-only content for the console: one bundle per object file and per global or
semi-global file. Bundles stay IFF files. Lots, families and the neighbourhood are not packed; they stay editable.

Stripped: free space, the chunk map, debug labels, developer comments and every language but English. Within a bundle
the pixel chunks (SPR2, SPR#, BMP_) come last, and the index gives the size of what precedes them.

All expansions, 2026-12-25: 1274 bundles, 603 MB; 41 MB without pixels (object bundles: median 19 KB, 90th percentile
81 KB, largest 318 KB). String tables go from 46 MB to 3.5 MB. The bake checks each bundle against its source.

Not done: the engine does not load from the pack; the registry, search tables and animation index are not prebuilt;
animations, audio, walls, floors and roofs are not packed.
