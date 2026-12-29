# PortMaster handhelds, and the fixed-function renderer

**Upstream origin:** none. Upstream renders with SDL GPU (Metal, Direct3D, Vulkan); neither the GL renderer, the gamepad
pointer nor the packaging exists there.

## Renderer

`SimsSDL/GL1.cpp` draws `LotRenderer`'s calls with OpenGL 1.1 (`--gl1` on the desktop), or OpenGL ES 1.1 with
`-DPLUMBOB_GLES1=ON` (then it is the only renderer and no shaders are shipped). `-DPLUMBOB_GL1=OFF` builds `GL1Stub.cpp`.

It has no per-pixel shaders, so compared with upstream there is no soft-edge pass, sprite filtering, terrain detail,
avatar lighting, censor blocks, FSR or MSAA (list in `SimsSDL/GL1.hpp`). Sprite depth is done with meshes on ES 1.1.

```sh
build/SimsSDL --game "$GAME" --workspace WS --house 5 --gl1 --gl1-report
```

## Package

```sh
# aarch64 build in an arm64 container (slow under QEMU on x86-64)
docker run --rm --platform linux/arm64 -v "$PWD:/src" -w /src gcc:12-bullseye portmaster/build.sh
# or cross-compile with the host's Clang; Docker is used once, to make the sysroot
portmaster/build-cross.sh
```

Output: `portmaster/dist/plumbob.zip`. It targets glibc 2.31 and ships SDL3 built on the device's SDL2
(bmdhacks' `sdl2-backend`), so code must build with GCC 12 and Clang, and `std::format` goes through `Base/Format.hpp`.

`portmaster/port/` holds what goes in the zip: the launch script (the command line the handheld runs), `port.json`,
`gameinfo.xml`, licences and the player README. Controls are in [`../README.md`](../README.md#portmaster) and
`SimsSDL/Gamepad.hpp`; they follow the PS2 client's.
