# Client port handoff (2026-12-16)

Start here, then `SUBAGENTS.md` (rules, blocks, dependencies) and `CLIENT-PLAN.md`. Branch `cpp-port`, not pushed.

## Where it stands

Playable a little: load a house (`--game --workspace --house 5 --speed 1`), Sims live, camera and wall controls,
dialogs, pie menu, speed control, panel with portraits, needs, action queue, clock and funds.
Blocks done: 1-4, 7, 10. Partly: 8 (needs subpanel only), 9 (cancel action, zoom, rotate, wall and storey buttons).

## Next, in order

1. Finish 8 and 9: subpanel tabs and switching; job/skills, relationships, personality, interests, house and
   inventory subpanels; hover states and tooltips. `UI/OriginalGameplayOverlay.*` draws no tabs' contents yet.
2. Block 5 (catalog and placement data), then 11 (ghost and grid) and 12 (buy mode).
3. Block 15 (neighborhood screen), so a game can start without `--house`; then 17 and 18 (saving).

## Check first (never tested or only reported)

- Click-test: cancelling an action, the panel's universal buttons, Yes/No answers, phone book, typing in a dialog.
- A pie menu and a dialog used in the same session; `compare-client.sh` on house 7 since the dialogs merge.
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
