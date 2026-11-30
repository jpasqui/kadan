# Exploration counts

What a placed object counts for in an area's exploration, and how many of each a level's counts asset
(`ActorPlacedNumAsset`, `APN_<world>`) says. `explore_counts.h` holds the rule. Kadan sets each placement row's
`ExploreRateType` from it, and area export writes each build's counts from its placement list.

Read from the game's 1.1.1 files on 2026-11-27: 442 placement lists (`AP_*`) of 137 maps (every story area, the
caves, the Dandori battles), and the counts assets of Area001 (and its Olimar version), Cave029_F00,
Cave033_F00, Cave033_F01 and DDB_AI002.

## The rows' kinds

Every row names a kind (`EExploreRateTargetType`). In all 442 lists, the kind follows the class:

| Kind | Classes |
| --- | --- |
| `Otakara` | every class in `Placeables/Objects/Otakara/` (281 classes, wherever placed) |
| `Survivor` | `GSurvivorA`, `GSurvivorKoppai` (`Placeables/Objects/Survivor/`) |
| `SurvivorLeaf` | `GSurvivorLeaf`, `GSurvivorOlimarLeaf` |
| `OnyonCarry` | `GOnyonCarry*`, `GOnyonBootUpRed` (`Placeables/Objects/Onyon/`) |
| `Kinkai` | `GKinkaiStation` (108 rows) |
| `ShizaiStation` | `GBridgeStation` (116 rows) |
| `ShizaiTateana` | `GTateana` in 4 rows of Area002's day objects; its other 42 rows are `None` |
| `None` | everything else: Onions and camps (`Placeables/Onyon/`, `Objects/Camp/`), portals, piles, `GHikariStation`, creatures |

Kadan leaves `GTateana` at `None`: what makes four of the game's holes count is not found.

## The counts

Area001 (`APN_Area001_P`): `OnyonCarry` 3, `Otakara` 14, `ShizaiStation` 7, `SurvivorLeaf` 2, `TekiDay` 37, the rest 0.
Its day objects list has 3, 10, 7 and 2 rows of those kinds.

- **Creatures.** Creature rows carry `None`, and `TekiDay` counts them anyway. The day list of its Teki sublevel has
  39 rows: 37 creatures (Bulborbs, Dwarf Bulborbs, Skeeterskates, Iridescent beetles and others) and 2 eggs. A creature
  is an actor whose AI component is a `TekiAIComponent` (its rows save `SaveNum`, the eggs' `SaveNumAndActors`).
  Caves count 0 creatures, and so does Area001's Olimar version, whose Teki list has 52 rows.
- **Drops.** Cave033_F00 counts 2 treasures and has 1 treasure row. The other is a jelly's drop: a `GCrushJelly_M`'s
  AI blob drops `GOtaMatDollLB` with `MinNum` 1, `MaxNum` 1, `DropRatio` 1 and `bRegistGenerator` set.
  A drop is a `DropItemParameter`: its class is `SpawnMiniInfo.DropActor`. Kadan counts a drop of a class that
  counts, `MinNum` times, when its `DropRatio` is 1 or more and it has no `DropConditions`.
- The 4 treasures Area001 counts beyond its 10 rows are taken to be drops too. They were not decoded.
- Every kind is in the asset, at 0 when there is none. The game reads each without checking it.

## Not checked

- No exported area has been played, so the counts' effect in the game is not seen.
- Survivor classes outside the lists read (`GSurvivorLouie`, `GSurvivorOlimar`) are taken by their folder.
- A creature dropped by another (a drop that is a creature) is not counted.
- Dandori stages keep their objects in their level and write zero counts. Stages are not explored.
- Only a new area's placement list names kinds. The rows Kadan adds to a game map's list count for nothing,
  as that map's counts asset stays the game's.
