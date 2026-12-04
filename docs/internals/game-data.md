# Game data

What values in the game's tables mean, worked out from its 1.1.1 files. The game hasn't been seen
reading the rows and counts Kadan writes.

## Cave and stage screens

`core/cave_info.h` writes a whole `DT_UICaveInfo` row and never copies a stock one, since a stock
row has its own cave's counts and log entry. These meanings come from the game's 96 rows:

| Field | What the game's rows hold |
| --- | --- |
| `FeatureIcon01` to `08` | The Pikmin types shown, in `EPikminColor` order: Red, Blue, Yellow, Rock, Wing, Purple, White, Ice. A battle shows only its own type. |
| `GetColorIcon01` to `08` | The types marked as found there, in the same order. A battle marks its one type, and a challenge its starting types. |
| `TargetPikminColor` | A stage's suggested types. Empty for story caves. |
| `Otakara`, `SURVIVOR` | A story cave's treasures and castaways on each floor, from the top. Empty for stages. |
| `Rule` | `Normal` for story caves (two use `Aisle`), `Poko` for challenges, `WaiwaiSeijin` for battles. |
| `IsDarkness` | True for two story caves. |
| `Difiiculity`, `Timer` | A stage's difficulty and time in seconds, in the row named after its level. 0 for caves. |
| `RecommendPikmin` | 0 in every row. |
| `CaveImageId`, `TextureIndex` | The game's picture sheet and the picture's place on it. A mod uses its manifest's `pictures` instead. |
| `FixedNum` | -1 in every row. Kadan gives each new stage its own number. |
| `bUnlock` | True for the caves the story has opened. |
| `ActiveLogBook`, `ContentsName`, `LabelName` | Olimar's log entry. A new cave has none. |
| `SpawnPikminColor` | `EPikminColor` bits, set for 8 story caves. They don't always match the types found there. **What reads this is unknown**, so Kadan writes 0, as 22 of the 30 story caves do. |
| `HeroFeaturePikminColor` | Types for areas in Olimar's tale. Empty for caves and stages. |
| `bFixedMap`, `SceneNpcInfoKey`, `VPPRAsset` | False, `None` and empty for every cave and stage. |

## Exploration counts

`core/explore_counts.h` decides what each object counts for. In every list read, a row's kind
depends on its class, with one exception:

| Kind | Classes |
| --- | --- |
| `Otakara` | Every class in `Placeables/Objects/Otakara/` |
| `Survivor` | `GSurvivorA`, `GSurvivorKoppai` |
| `SurvivorLeaf` | `GSurvivorLeaf`, `GSurvivorOlimarLeaf` |
| `OnyonCarry` | `GOnyonCarry*`, `GOnyonBootUpRed` |
| `Kinkai` | `GKinkaiStation` |
| `ShizaiStation` | `GBridgeStation` |
| `ShizaiTateana` | **The exception:** `GTateana` in 4 rows of Area002; its other 42 rows are `None` |
| `None` | Everything else, including Onions, camps, portals, glow sources and creatures |

Nothing found explains those four holes, so Kadan uses `None` for all of them. It matches survivor
classes that weren't in those lists by folder.

Counting rows alone gives the wrong totals:

- **Gold** counts nuggets, not stations: each `GKinkaiStation` adds its
  `PieceStationAIComponent.PieceNum`. That gives the `Kinkai` count of 39 of the 40 levels with
  stations. `Cave012_F00` counts 5 more, and `Cave018_F01`, `Cave021_F03` and `Area006` count gold
  with no station. Where those come from is unknown.
- **Creatures** have the kind `None`, but `TekiDay` still counts them. A creature is an actor with a
  `TekiAIComponent`; eggs aren't. Caves and Area001's Olimar version count none.
- **Drops** count when they always happen. `Cave033_F00` counts two treasures but has one treasure
  row, and the other drops from a jelly. Kadan counts a drop `MinNum` times when `DropRatio` is at
  least 1 and it has no conditions. It doesn't count dropped creatures.
- Area001 counts four more treasures than it has rows. They are assumed to be drops, but weren't
  decoded.
- **Include every kind, even at 0.** The game reads each one without checking that it's there.

Objects added to a stock map count for nothing, because its counts asset stays as it was. Dandori
stages count like caves, with no creatures. See [game levels](game-levels.md#dandori-stages).
