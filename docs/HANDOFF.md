# Client port handoff (2026-12-16)

Start here, then `SUBAGENTS.md` (rules, blocks, dependencies) and `CLIENT-PLAN.md`. Branch `cpp-port`, not pushed.

## Where it stands

Playable a little: start on the neighborhood screen (`--game <dir> --workspace <dir>`, or `--house 5 --speed 1`), Sims live, camera and wall controls,
dialogs, pie menu, speed control, panel with all its subpanels, popups and tooltips, portraits, needs, action queue, clock and funds.
Blocks done: 1-12, 15-18 (9 lacks right-click centring on a portrait, panel minimize and the queue fly animation).

## Next, in order

1. Block 21 (family picker), then 22 (household creation). Replace the body of
   `LiveController::OpenFamilyPicker` (LiveController.Neighborhood.cpp), which now picks the first family that can
   afford the lot; the picker's Move In action calls `MoveInChosenFamily`.
2. Blocks 13, 14 (build mode: walls, floors, wallpaper, terrain, roofs, foundations). The data is in
   `Core/BuildBrushes.*`, `TerrainBrushRequest.*`, `WallpaperBrush.*`; pickers keep a pointer to their `LotScene`, so
   rebuild after every scene change; the server's `architecture` reply says `applied: true` even when refused, so
   check `changed > 0` and `refused`; `LotRenderer` still uses the old `PickGroundTile`, not `GroundTilePicker`.
   `CatalogIcon` and `FitThumbnail` in `UI/OriginalBuyOverlay.hpp` are meant for reuse.
3. Blocks 19 and 23 (options, outfits).

Skipped for the first pass (user, 2026-12-16): 20 (help, budget, credits), 24 (camera, album), 25 (cheat console,
phone chooser, install locator, so `--game` stays required) and 26 (audio).

## Check first (never tested or only reported)

- Answering a dialog while in buy or build mode must leave the game paused (checked by reading only).
- Saves: the window-close prompt, the visited-lot and save-failed messages, switching neighborhoods, restoring the
  last one at startup, map previews and portraits. `SaveManager`'s files were not compared with the C#'s.
- Save screen: typing a new name, Create and Reset, Play (switching neighborhood), mouse use, other window sizes. The
  map banner does not show a renamed town name (`SetTownName` not ported).
- Lot actions on the map: import (never run), rezone to Community (file unchanged in the test), the No answers,
  vacation and magic-town lots; the map's lot pictures do not update after an edit.
- Buy mode: a vacant lot opened with "Edit Lot" from the map, rotation, F1-F3, the placement error popup's text.
- Neighborhood: lots on the Vacation, Studio Town and Magic Town maps, `--neighborhood` 2 and up, window resize.
  C# draws HD backdrop and banner art there, so picture comparison needs the original bitmaps put back.

- Click-test: cancelling an action, the panel's universal buttons, Yes/No answers, phone book, typing in a dialog.
- A pie menu and a dialog used in the same session.
- Panel, never exercised: fame and pet skill subpanels, relationship and inventory paging, inventory items, the
  server receiving `relationshipPopup`.
- Expected differences from C# on houses 5 and 7: camera and help buttons, tutorial arrow, pause blink phase,
  slightly softer interest icons in C#.
- House 5's first dialog shows a picture in C++ and none in C#. Cause not checked.
- Real GPU and frame time: full-scene reload on every cutaway change, a mesh buffer and full draw-list sort per
  animation frame, surroundings rebuilt per full scene.

## Small known gaps

Esc quits when no menu is open (C# does not). Cursors, sounds, menu sounds and audio are absent. Spellbook and
cookbook show as plain dialogs. Pie menu stays open if its object disappears. Jumping to a Sim lands 1 px off C#.

## Running agents

Two at a time, each in `git worktree add <dir> -b port/<name> cpp-port`; merge, build, `ctest` and
`tools/compare-client.sh` after each pair. Tell them to commit every working increment. Pair a UI block with
a logic block; conflicts so far were trivial. A block cost roughly 120k to 270k subagent tokens and 8 to 18
minutes. Comparison scripts are not committed: write one per check (commands are in `InputScript`).
