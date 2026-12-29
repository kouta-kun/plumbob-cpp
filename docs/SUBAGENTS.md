# Porting the rest of the client with subagents

Stages 4 to 6 of `CLIENT-PLAN.md`, cut into tasks. Two run at a time, each in its own git worktree and branch; the
coordinator merges both into `main` before the next pair starts.

## Rules for every task

- Read `PORTING.md`, `docs/CLIENT-PLAN.md` and this file. Port the C# in `plumbob-upstream/native/SimsSDL/`; keep file and
  member names; do not redesign. Exact 1:1 behaviour is not required.
- Left out: HD/vector interface and sharp text (treat `SharpTextEnabled` and the `SharpText` option as off), mods
  screen, pack tool, plugins and plugin panels, updater, hot reload, video recorder, web export, profiler, lots
  with more than two stories or a basement. The targets are weak machines (PS2, Dreamcast, PowerPC class).
- Work only in your own worktree. Do not edit the main tree, do not push, do not switch branches.
- Build: `cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release` then
  `ninja -C build-release -j6`. It must build with `-Werror` and `ctest --test-dir build-release` must pass.
- The game is at `/srv/files/Games/The Sims Legacy Collection`, read-only: run programs that use it under
  `bwrap --dev-bind / / --ro-bind "$G" "$G"`. Run windows under `xvfb-run -a`. Keep temporary files in your own
  directory. Stop only processes you started, by process id.
- Verify against the C# client: `CSHARP=<main tree> tools/compare-client.sh HOUSE SCRIPT SPEED OUT`
  (the C# build is in the main tree's `plumbob-upstream/`; do not rebuild it). Compare paused (speed 0) for identical pixels. House 5 has
  a family and two stories, house 7 is the tutorial. The script passes `--no-autocenter` to both; add `--answer-dialogs` for houses with dialogs.
  Look at the pictures, not only the numbers. Script commands the C# client has can be added to `InputScript`.
- Commit on your branch as files land (another session must be able to resume), with the two trailer lines given in
  your prompt. Do not edit `CLIENT-PLAN.md` or `PROGRESS.md`; put what you did, what you left out and what you did
  not test in your final report.
- If the task is too big, finish a working subset, commit it, and say exactly what is left.

## Tasks

| # | Block | Needs | Batch | Status |
|---|---|---|---|---|
| 1 | Bitmaps, fonts, game strings | none | 1 | done |
| 2 | 2D drawing over the lot, UI skeleton, mouse routing | 1 | 2 | done |
| 3 | Dialog and personality data, message layout | none | 2 | done |
| 4 | Control panel data and layouts | none | 1 | done |
| 5 | Catalog and placement data | none | 3 | done |
| 6 | Build brushes, terrain and wallpaper requests | none | 5 | done |
| 7 | Dialogs on screen | 2, 3 | 3 | done |
| 8 | Control panel drawing | 2, 4 | 4 | done |
| 9 | Panel clicks and tooltips | 8 | 5 | done except: centring by right click on a portrait, panel minimize, queue fly animation |
| 10 | Pie menu, left click, cursors | 2 | 4 | done |
| 11 | Placement ghost, grid, object previews | 5 | 6 | done |
| 12 | Buy mode | 9, 11 | 7 | done |
| 13 | Walls, floors, wallpaper | 6, 12 | 8+ | done; no foundations, roofs, terrain |
| 14 | Terrain, pools, roofs, foundations | 13 | 8+ | done; grass, steps, foundation erase, roof trim and dormers, basements untested |
| 15 | Neighborhood screen, opening a house | 2 | 6 | done; no Neighborhoods switcher, splash or lot thumbnails |
| 16 | Move in, evict, bulldoze, import | 15 | 8+ | done; family picker is a stand-in; import untested |
| 17 | Save logic | none | 7 | done |
| 18 | Save screen | 2, 17 | 8+ | done |
| 19 | Options panel | 9 | 8+ | done; no Sound page, window events (UI scale, fullscreen) untested |
| 20 | Help, budget, credits | 2 | 8+ | skipped for the first pass |
| 21 | Family picker | 15 | 8+ | done; "new family" waits for 22 |
| 22 | Household creation | 21 | 8+ | done and run; Edit/Delete Sim, No answers untested |
| 23 | Outfits and previews | 11, 22 | 8+ | code merged, never seen on screen (user will test) |
| 24 | Camera and photo album | 2 | 8+ | skipped for the first pass |
| 25 | Cheat console, phone chooser, install locator | 2 | 8+ | skipped for the first pass |
| 26 | Audio with an MP3 decoder (not scheduled: the first build may skip it) | none | - | skipped for the first pass |
