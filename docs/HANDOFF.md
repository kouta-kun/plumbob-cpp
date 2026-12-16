# Client port handoff (2026-12-16)

Start here, then `SUBAGENTS.md` (rules, blocks, dependencies) and `CLIENT-PLAN.md`. Branch `cpp-port`, not pushed.

## Where it stands

Playable a little: load a house (`--game --workspace --house 5 --speed 1`), Sims live, camera and wall controls,
dialogs, pie menu, speed control, panel with all its subpanels, popups and tooltips, portraits, needs, action queue, clock and funds.
Blocks done: 1-5, 7-10 (9 lacks right-click centring on a portrait, panel minimize and the queue fly animation).

## Next, in order

1. Blocks 11 (ghost and grid) and 12 (buy mode). Block 5's data is in `Core/CatalogAndPlacementModels.*`: responses
   parse without validating, so call `Validate()`; `EditableLotObject` is built from the state's `objects` as in
   `LiveController.SimulationEvents.cs`; `wallPreview` is read separately as `GhostData`.
2. Block 15 (neighborhood screen), so a game can start without `--house`; then 17 and 18 (saving).

## Check first (never tested or only reported)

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
