# Porting the rest of the client with subagents

Stages 4 to 6 of `CLIENT-PLAN.md`, cut into tasks. Two run at a time, each in its own git worktree and branch; the
coordinator merges both into `cpp-port` before the next pair starts.

## Rules for every task

- Read `PORTING.md`, `docs/CLIENT-PLAN.md` and this file. Port the C# in `native/SimsSDL/`; keep file and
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
- Verify against the C# client: `CSHARP=/home/kouta/plumbob-engine tools/compare-client.sh HOUSE SCRIPT SPEED OUT`
  (the C# build is in the main tree; do not rebuild it). Compare paused (speed 0) for identical pixels. House 5 has
  a family and two stories, house 7 is the tutorial. C# takes `--answer-dialogs` and `--no-autocenter` too.
  Look at the pictures, not only the numbers. Script commands the C# client has can be added to `InputScript`.
- Commit on your branch as files land (another session must be able to resume), with the two trailer lines given in
  your prompt. Do not edit `CLIENT-PLAN.md` or `PROGRESS.md`; put what you did, what you left out and what you did
  not test in your final report.
- If the task is too big, finish a working subset, commit it, and say exactly what is left.

## Tasks

| # | Batch | Task | Status |
|---|---|---|---|
| A | 1 | Interface foundation: bitmaps and FFN fonts, game strings, 2D drawing over the lot, `LiveUI` skeleton with mouse routing, drawn dialogs | |
| B | 1 | Logic without drawing: dialog, personality, gameplay panel, catalog and placement models, UI layouts, build brushes, terrain and wallpaper requests, with tests | |
| C | 2 | Gameplay panel: the original control panel, speed and view controls, needs, portraits, queue | |
| D | 2 | Pie menu, left click, head preview, cursors | |
| E | 3 | Buy mode: catalog, popups, object preview, placement ghost and grid | |
| F | 3 | Build mode: tools, brushes, walls, floors, wallpaper, terrain, roofs | |
| G | 4 | Neighborhood screen and moving between lots; starting without `--house` | |
| H | 4 | Options, saves and the save manager, help, budget report, install locator | |
| I | 5 | Families: picker, household creation, outfits | |
| J | 5 | Audio: `SDLAudioPlayer`, the MP3 decoder behind a small interface | |
| K | 6 | Camera and photo album, cheat console, phone chooser, anything left over | |
