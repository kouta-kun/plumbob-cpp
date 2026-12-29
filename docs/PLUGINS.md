# Plugins in the C++ port

Status: **interfaces only.** `SimsPluginApi/PluginApi.hpp` mirrors `plumbob-upstream/native/SimsPluginApi/PluginApi.cs`
(API version 6). The hosts never load code plugins; a pack that declares one is reported as unsupported
and the game runs without it.

## What exists

- `SimsPluginApi/PluginApi.hpp`: every record, enum and interface of the C# API in namespace
  `SimsNative::Plugins`.
  - records are plain structs with the same member names and defaults (`init` properties are ordinary fields);
  - interfaces are abstract classes. C# default interface members are virtual functions with the same default,
    including the ones that throw `NotSupportedException` for older API versions;
  - properties become functions (`Hours()`), `T?` becomes `std::optional<T>`, `IReadOnlyList<T>` becomes
    `std::vector<T>`, `ReadOnlySpan<byte>` becomes `std::span<const std::uint8_t>`, `out` parameters become
    references.
- Intentional difference: `IPluginContext::SharedBlackboard()` returns one shared dictionary. The C# default
  creates a new one on every call, which is never what a plugin wants.

## What is left

1. **Entry point.** A plugin is a shared library (`.so`, `.dll`, `.dylib`) exporting
   ```c
   extern "C" SIMS_PLUGIN_EXPORT SimsNative::Plugins::ISimsPlugin* SimsPluginCreate(int hostApiVersion);
   extern "C" SIMS_PLUGIN_EXPORT void SimsPluginDestroy(SimsNative::Plugins::ISimsPlugin*);
   ```
   (client plugins: `SimsClientPluginCreate` / `SimsClientPluginDestroy`). The C# manifest field
   `entryType` becomes a symbol prefix, or is dropped.
2. **Version check.** Same rule as C#: the pack's `apiVersion` must be in `PluginApi::SupportedVersions`.
3. **Trust.** Keep the C# scheme unchanged: `plugin.json` lists a SHA-256 of the folder digest
   (sorted lowercase file names plus per-file hashes) or of the library, and the player's
   `Settings/plugin-trust.json` must hold `(packId, version, sha256)` before anything is loaded. The digest
   is computed before `dlopen`, and resource reads are re-hashed as in `PluginHost.cs`. A SHA-256 routine
   is needed in `Base` (none exists yet).
4. **ABI.** Passing `std::string`/`std::vector` across a library boundary only works when host and plugin
   use the same standard library and compiler flags. Options, in order of preference:
   - ship plugins built with the same toolchain as the game for each platform (simplest, fine for the old
     platforms this port targets, which are single-toolchain);
   - or add a flat C ABI (`extern "C"` function table with `const char*` and length-prefixed buffers) and let
     `PluginApi.hpp` become a header-only wrapper over it.
   The headers deliberately use no exceptions in new signatures other than the existing
   `NotSupportedException` defaults, so a C wrapper can translate them to error codes.
5. **Per-platform builds.** Each plugin gets a CMake target producing `<pack>/plugin.<ext>`. Cross builds
   use the game's toolchain file. Byte order is not a concern for the API (no raw structs cross it) but
   `PublishClientState`/`SaveState` blobs are plugin-defined, so plugin authors must pick an explicit order.
6. **Hosts.** Port `plumbob-upstream/native/SimsSimulation/PluginHost.cs` (server, 1.2k lines) and
   `plumbob-upstream/native/SimsSDL/Client/ClientPluginHost.cs` with the loader replaced by `dlopen`/`LoadLibrary`.
   Everything else in them (panels, menus, autonomy hooks, global-call interception, state save/load) is
   ordinary logic that ports like the rest of the code.
7. **The four first-party plugins** (`plumbob-upstream/native/Plugins/`: CcBrowser, Lighting, Seasons, SmartFreeWill, about
   12k lines) are plain C# against this API and port mechanically once the host exists. Lighting needs the
   renderer, so it comes with the SDL client.

## Why not load the C# plugins

Running .NET plugins from C++ would need an embedded runtime on every target, which is exactly what this
port avoids.
