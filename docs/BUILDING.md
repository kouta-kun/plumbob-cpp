# Building and running

## What you need

- CMake 3.20+, Ninja, a C++20 compiler (GCC or Clang), zlib. Git submodules (`git submodule update --init`).
- SDL3 and OpenGL for the client. Without SDL3 the server, tools and tests still build.
- Your own copy of The Sims 1 to play, and for tests and comparisons that read game files. It is only read.
- .NET 9 SDK for the comparisons against the C# ([TESTING.md](TESTING.md)).

## Desktop

```sh
cmake -S . -B build -G Ninja          # Release by default: unoptimised builds are too slow to play
ninja -C build                        # everything
ninja -C build SimsSDL                # or one target: SimsSDL SimsSimulation sims_tests sims_dump sims_load sims_index sims_bake
```

`build/` and `build-*/` are ignored by git. The scripts in `tools/` use `build-release/`.

| CMake option | Default | Effect |
|---|---|---|
| `PLUMBOB_WERROR` | ON | Warnings are errors. This is the only lint step; there is no formatter config |
| `PLUMBOB_SANITIZE` | OFF | AddressSanitizer and UndefinedBehaviorSanitizer (use a separate build folder) |
| `PLUMBOB_GL1` | ON | Desktop OpenGL renderer, `--gl1` |
| `PLUMBOB_GLES1` | OFF | ES 1.1 renderer only; set `GLESv1_CM_LIBRARY` |
| `PLUMBOB_ENGLISH_ONLY` | OFF | Leave out other languages' text tables |

New `.cpp` files under `SimsEngine/`, `SimsSimulation/`, `SimsSDL/` and `SimsEngine.Tests/` are globbed. Those in
`Base/`, `tools/` and `SIMS_SDL_CONTENT_SOURCES` are listed by hand in `CMakeLists.txt`.

## Running

```sh
build/SimsSDL --game "$GAME" --workspace WS                      # neighbourhood map
build/SimsSDL --game "$GAME" --workspace WS --house 5 --speed 1  # straight into a house
build/SimsSDL --scene DIR/scene.json --png out.png               # draw an exported lot
```

`--game` is required (there is no install locator). `--workspace` receives profiles and saves. Other options:
`--data-root`, `--profile`, `--neighborhood`, `--width`, `--height`, `--zoom`, `--scale`, `--gl1`, `--inline <ms>`,
`--script <file>`, `--answer-dialogs`, `--no-edgescroll`, `--no-autocenter`; see `SimsSDL/Program.cpp`.

Headless or unattended: `xvfb-run -a`, with `SDL_AUDIODRIVER=dummy`, and `--script` (commands are listed at the top of
`SimsSDL/InputScript.hpp`). To be sure the game folder is not written to:
`bwrap --dev-bind / / --ro-bind "$GAME" "$GAME" <command>`.

`tools/play.sh "$GAME"` runs upstream's C# client on the C++ server.

Other platforms: [PS2.md](PS2.md), [PORTMASTER.md](PORTMASTER.md).
