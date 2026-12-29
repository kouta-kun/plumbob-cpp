# Testing

## Unit tests

One doctest program, `sims_tests`, registered with CTest as a single test.

```sh
ninja -C build sims_tests && ./build/sims_tests
SIMS_GAME_DIR="/path/to/The Sims" ./build/sims_tests    # also the tests that read game files; without it they pass

./build/sims_tests -tc="TryTransformTileLeavesUnsupportedInputsForTheCaller"   # one test case (wildcards: -tc="*Roof*")
./build/sims_tests -sf="*JsonTests.cpp"                                        # one file
./build/sims_tests -ts="SuiteName"                                             # one suite
./build/sims_tests -ltc                                                        # list test cases
```

**Upstream origin:** tests ported from `native/SimsEngine.Tests/` (xUnit) keep their file, suite and test names. Only a
part is ported (32 of upstream's C# files, plus 1 of 8 E2E files); the rest of `SimsEngine.Tests/` is C++-only. The
client tests need SDL3 (`SIMS_SDL_TESTS`).

## Comparison against the C#

The main check for ported code: both implementations dump the same thing and the output must be byte-identical.

```sh
tools/oracle/compare.sh "/path/to/The Sims"                  # all modes, needs dotnet and the submodule
ONLY="lotscene roofs" tools/oracle/compare.sh "$GAME"        # some modes
SKIP="sound audio" tools/oracle/compare.sh "$GAME"           # skip the slow ones unless sound code changed
```

It builds `sims_dump` in `build-release/` (`BUILD_DIR`) and `tools/oracle/oracle.csproj`. A mode is a pair
`<name>_dump.cpp` / `<Name>Dump.cs`. Without a game folder only the modes that need none run. `SIM_TICKS`, `SIM_HOUSE`,
`SIM_TRACE`, `SIM_PROBE` tune `sim`; `SIMS_LOTSCENE_FULL=<house>` prints a whole scene. Outputs run to hundreds of MB;
differing ones are kept in `OUT_DIR`.

```sh
tools/oracle/serve_gate.sh "$GAME"                           # both servers answer the serve_script*.jsonl requests alike
tools/compare-client.sh HOUSE SCRIPT SPEED OUTDIR            # same input script on C++ and C# clients, compares pictures
```

`compare-client.sh` defaults `GAME` to `/srv/files/Games/The Sims Legacy Collection`. It needs the C# client built
(`dotnet build plumbob-upstream/native/SimsSDL -c Release`), `build-release/`, `xvfb-run` and `bwrap`. Compare paused
(speed 0) for identical pixels, use `-` for the neighbourhood screen, and look at the pictures, not only the numbers.

## Known failures

PORTING.md lists four C# tests that fail upstream on Linux. [MEMORY-PLAN.md](MEMORY-PLAN.md#known-issues) records an
`audio` mode difference that later did not reproduce.

## Other tools

| Tool | Use |
|---|---|
| `tools/upstream_diff.sh` | C# changes since `UPSTREAM_COMMIT` ([UPSTREAM.md](UPSTREAM.md)) |
| `tools/compare-png.py` | picture difference |
| `tools/gen_tables` | regenerates `Base/TextTables.generated.cpp` from .NET |
| `tools/memtrace/memclass.cpp` | `LD_PRELOAD` memory attribution ([MEMORY-PLAN.md](MEMORY-PLAN.md)) |
| `tools/completeness.py [--list]` | C# files with no C++ file of the same name (see the exceptions in [UPSTREAM.md](UPSTREAM.md)) |
