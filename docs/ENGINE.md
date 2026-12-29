# SimsEngine

**Upstream origin:** `plumbob-upstream/native/SimsEngine/`, same folders and names, namespace `SimsEngine`. Library
`sims_engine`, on top of `Base/`.

| Folder | What is in it |
|---|---|
| `Formats/` | The game's files: IFF, FAR, sprites, palettes, meshes, animations, house and neighbourhood data, sound tables, the persist stream |
| `Content/` | Object registry, global and semi-global resources, character search path, tuning overrides |
| `World/` | Lot geometry: walls, floors, roofs, rooms, foundations, terrain and pools |
| `Simulation/` | The SimAntics VM (tree execution, primitives), routing, interactions, menus, careers, save and load. `SimulationWorld` is the root object |
| `Character/` | Poses and directions |

## Things to know

- `SimulationWorld` owns every object and person in an arena that lasts as long as the world. Other references are raw
  `XObject*`; reference equality is pointer equality.
- Several caches are keyed by the address of an `IffFile`, registry or person, where the C# holds a weak reference.
  Keep such objects alive as long as the cache may be asked.
- `FoundationTool.World.cpp` and `RoomMap.World.cpp` hold the halves that touch the live world, so the rest links without
  it. `SimulationFwd.hpp`, `ObjectPosition.hpp`, `TreeTableEntry.hpp` and `SimulationCareerHost.hpp` are C++ header
  arrangements of types the C# declares elsewhere.

## Differences from upstream (at `UPSTREAM_COMMIT`)

- Not ported: `Content/ChunkCasStore.cs`, `Content/IffChunkValidator.cs`, `Properties/AssemblyInfo.cs`.
- `LotGeometry::LotEnhancements` is false (two stories, no basements).
- Lazy loading that the C# does not do: chunk bodies, animation tables, the audio index
  ([OPTIMIZATIONS.md](OPTIMIZATIONS.md), [MEMORY-PLAN.md](MEMORY-PLAN.md)).

The port of this layer was verified identical to the C# in every oracle mode ([TESTING.md](TESTING.md)) when it was
finished (2026-12-16); later optimisations are meant to keep it so.
