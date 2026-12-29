# The C++ port

A hand translation of `plumbob-upstream/native/` (upstream, a submodule) into C++20 that keeps the C#'s shape, so later C# changes can be carried across.
The commit it matches is in [`UPSTREAM_COMMIT`](UPSTREAM_COMMIT).

```sh
cmake -S . -B build -G Ninja && cmake --build build && ./build/sims_tests
tools/oracle/compare.sh "/path/to/The Sims"   # C# and C++ must print the same
tools/upstream_diff.sh                         # C# changes since UPSTREAM_COMMIT
tools/completeness.py [--list]                 # C# files with no C++ counterpart yet
```

`-DPLUMBOB_SANITIZE=ON` builds with AddressSanitizer and UndefinedBehaviorSanitizer.

## Layout

- `plumbob-upstream/native/X/Y.cs` becomes `X/Y.hpp` and `X/Y.cpp`. A `partial` class has one header and a `.cpp` per C# file,
  with the same names.
- Namespaces, type names, method names and member order are the C#'s. A property becomes a method, or a public field
  when it is plain data (records). `required ... init` classes become structs.
- `Base/` holds what .NET provided. It has no C# counterpart.
- Ported tests keep their file, suite and test names.
- Don't redesign or clean up while porting.

## Translation rules

**Lifetime.** One owner (value or `unique_ptr`); other references are raw pointers or IDs; `shared_ptr` only where a
lifetime is really shared.

**Simulation objects.** `SimulationWorld` owns every `XObject` and `XPerson` it creates in an arena that lasts as long
as the world. A removed object leaves the world's lists but is not destroyed, because C# code still reads objects it kept
a reference to. All other references are `XObject*`, with `nullptr` for null; reference equality is pointer equality.
This trades memory for matching behaviour; reclaiming removed objects is later work.

A C# `WeakReference` is a `weak_ptr`. A `ConditionalWeakTable` is a slot on the key object
(`IffChunk::Parsed`). `ReadOnlyMemory<byte>` is `Base::ReadOnlyMemory`, which keeps its array alive; a span does not.

**Text.** `string` is a UTF-8 `std::string`. Where the C# indexes or measures a string, count UTF-16 units
(`Base::Utf16Length`). Never use `<cctype>`, locales or `std::stoi` on game text. Ordinal comparisons and every
`Encoding` come from `Base/Text.hpp`, whose tables are generated from .NET (`tools/gen_tables`).

**Collections.** Where a `Dictionary` or `HashSet` is enumerated, use `Base::Dictionary` or `Base::HashSet`, which keep
.NET's order. Lookup-only maps can be `std::unordered_map`. `OrderBy`/`ThenBy` is `std::stable_sort`. `List.Sort` is
unstable: check whether ties are possible before choosing a C++ sort. `bool[]` is `std::vector<std::uint8_t>`.

**Floating point.** Built with `-ffp-contract=off`: .NET never fuses a multiply and an add on its own, and GCC would on
PowerPC and ARM.

**Evaluation order.** C# evaluates arguments left to right. C++ does not, except inside braces. Never write
`f(reader.S16(), reader.S16())`; use `Type{a, b}` or separate statements.

**Arithmetic.** Fixed-width types; the build uses `-fwrapv`. Watch C#'s promotions: `uint < int` compares as `long`
(write `std::int64_t{count} > reader.Remaining()`), and `ushort * ushort` is `int`. `checked` needs an explicit test
that throws `Base::OverflowException`.

**Errors.** `Base/Exceptions.hpp` mirrors the .NET hierarchy. C# throws on a bad index, a missing key or a short array;
C++ does not. Keep a check wherever the C# can reach that case, especially on data read from files.

**Binary data.** `Base::BinaryPrimitives`, never a cast of a byte pointer to a wider type.

**Visibility.** `internal` becomes public; C++ has no assembly boundary.

## Scope decisions

- The port matched the C# first. Old-hardware support and a second renderer followed (`docs/PS2.md`,
  `docs/PORTMASTER.md`); big-endian hosts are still to come.
- Code plugins will be native shared libraries, not built yet. Until then the plugin interfaces are ported
  as abstract classes, the host call sites stay, and the loader reports code packs as unsupported. The design is in
  `docs/PLUGINS.md`.

## Known baseline failures

These C# tests fail on the unported code (commit in `UPSTREAM_COMMIT`, .NET 9.0.123, Linux), 4 of 3,613:
`T1_F19_01_FireAndFirefighterEmergentLoop_SpreadsAndRunsCleanly`,
`SimsBitmapFont_RasterizeHiDpi_Produces4xCrispPixelsWhilePreservingLogicalMetrics`,
`OnStarPowerChangeRecordsUiMessageAndMarksDirty`,
`T1_F01_05_RadioStationAutoPatch_PatchesStationsAndHandlesNextAndTurnOff`.

## Third-party code

`third_party/doctest` (2.4.12, MIT) runs the tests.

## System.Numerics

`Base/Numerics.hpp` reproduces .NET 9 on x64 with FMA hardware, verified float for float by the `leaf` oracle
mode: `Vector3.Cross`, `Vector3.Lerp`, `Matrix4x4 * Matrix4x4`, and `Vector3.Transform`/`TransformNormal` use fused
multiply-adds in the same places the JIT does (see the comments there); `Quaternion.Multiply` and the quaternion dot
product use .NET's vectorised term order. The C# gives different low bits on CPUs without FMA, so this is the
reference behavior for modern hardware. `std::fma` is exact everywhere but slow without hardware support. Run
`compare.sh` again after touching any of these. Do not rely on the compiler: `-ffp-contract=off` stays on, and
fusing is spelled out by hand. The PS2 is the exception (`Base::MulAdd`): it has no fused operation, and newlib's
`fmaf` works in software double, so there the low bits differ.
