# Navigation of a creator's own level

How a level the game opens as a map of a mod's own (an area's, a cave floor's or a stage's) brings the navigation
Pikmin walk by. `navigation_cook.h` gives its cooked navigation meshes the game's polygon flags. The editor side is
`P4BuildGameNavigation`, `P4LevelGameNavigation` and `FP4CookGameNavigationSettings` (`P4ExportNavigation.cpp`).
A game map a mod edits goes another way: its navigation is built again and swapped in by Tsuchi
(`navigation_export.md`).

## What the game's levels hold

Read from the game's 1.1.1 files on 2026-11-29: 128 cooked maps (areas, cave floors and stages), each with
`navigation_stock.h`.

- Every map's persistent level has one navigation mesh actor for each of three agents: `RecastNavMeshPikmin-Pikmin`
  (radius 12), `RecastNavMeshOtakaraSmall-SmallOtakara` (34) and `RecastNavMeshOtakaraBig-BigOtakara` (70), of the
  game's classes of those names. Four areas have the three Olimar-mode ones as well (`...Hero-...Hero`). The names
  are the ones Unreal gives a mesh it makes for an agent of a navigation system (class, a hyphen, the agent's name),
  so the game's editor ran the game's `CarrotNavigationSystem` and let it make them.
- An actor has three properties (`NavDataConfig`, `SupportedAreas`, `RootComponent`) and its tiles. No tile has a
  compressed tile cache, and the game reads `RuntimeGeneration` as static.
- The World Settings are `MyWorldSettings`. Their `NavigationSystemConfig` is a `NavigationSystemModuleConfig` with
  `bStrictlyStatic` and `bAutoSpawnMissingNavData` on and `NavigationSystemClass` set. No map sets
  `SupportedAgentsMask`, the maps with three meshes included.
- The ground under gates, walls and other gimmicks is in the mesh, as polygons of areas of the game's:
  `NavArea_Obstacle` (17,589 polygons over the maps read), `NavArea_ReservePaint` (5,490), `NavArea_Off` (8,127),
  `NavArea_ObstacleOff` (2,606). So the game's build had the placed objects in the scene, and each marked its ground.
- Each area has one flags value in every map, and a link's polygon has `0x8000` as well:

| Area | Flags | Area | Flags |
| --- | --- | --- | --- |
| `NavArea_Default` | 1 | `NavArea_Off` | 3 |
| `NavArea_DefaultLowCost` | 1 | `NavArea_ObstacleOff` | 3 |
| `NavArea_Obstacle` | 1 | `NavArea_Water` | 5 |
| `NavArea_ObstacleLight` | 1 | `NavArea_Work` | 9 |
| `NavArea_ReservePaint` | 1 | `NavArea_FlyOff` | 17 |
| `NavArea_Branch` | 33 | `NavArea_Fly` | 65 |
| `NavArea_HappyNoJump` | 257 | `NavArea_HiddenBox` | 513 |
| `NavArea_Happy` | 1025 | `NavArea_WorkPikminOnly` | 2049 |
| `NavArea_Splash` | 4097 | `NavArea_AvatarAndWorkPikmin` | 8193 |
| `NavArea_WaterSurface` | 16385 | `NavArea_Closed` | 32769 |

  No map has a polygon of `NavArea_AmeBozu`, `NavArea_AvatarOff`, `NavArea_LowCeiling` or `NavArea_Pankuzu`, so their
  flags are not known. `NavArea_Null` and the engine's `NavArea_LowHeight` are 0, as the engine has them.

## What the game does with another mesh

Unreal 4.26's `UNavigationSystemV1::RegisterNavData` takes a navigation mesh only when its class is the navigation
data class of one of the system's agents and its size is that agent's. `ProcessRegistrationCandidates` destroys one it
did not take. The game's agents name the game's six classes, so a mesh of the engine's own class,
`RecastNavMesh-Default`, is discarded when the level loads.

That is what a level made by New level shipped before 2026-11-29: the editor ran the engine's navigation system for
it, which built one mesh for a radius of 35. In the game (1.1.1, 2026-11-29) Pikmin told to work on a gate or a
treasure more than a few metres away did not go, and Pikmin following the captain did not pass a gate they had broken.
That the mesh was discarded is read from the engine's source. In the game the area was seen with no mesh of the game's
classes, and the day ended before the engine's one could be looked for again.

## What Kadan does

- **New level** and **Set up level** call `P4BuildGameNavigation`. It names `CarrotNavigationSystem` in the level's
  World Settings, with the three sizes other than the Olimar-mode ones as the agents the level has (the config's
  `SupportedAgentsMask`) and `bStrictlyStatic` off, since a static system builds nothing. It takes out the meshes that
  system has no agent for, starts it for the open level in place of the engine's, and builds. The level then has the
  three actors under the game's names, and the editor builds them again as the level changes.
- **Export** of such a level calls `P4LevelGameNavigation` before the level is cooked. A level open in the editor is
  built again there, with its placed objects still in the scene. A level without a mesh for one of the three sizes is
  refused, with what to do. Export says how many polygons each size has.
- Both builds run with the editor's previews of the game's objects in (`FP4ResumeNativePreviews`), though an export
  otherwise reads the map without them: a gate's wall is as long as its options make it, and a climbing wall as high,
  with its two links at its foot and top (`build_wall.h`).
- While the level is cooked, `FP4CookGameNavigationSettings` makes its navigation config read as the game's levels'
  do: `bStrictlyStatic` on and no agent mask.
- The cooked level's meshes get the game's flags (`GameFlagsCook`, called from `CookObject`). The editor writes a
  polygon's flags from its area's class, and Kadan's declarations of the game's area classes carry no flags, so every
  polygon has 1 and every link 0x8001. The area numbers need no change: the editor gives the game's areas the numbers
  the game's maps have. Ground of an area whose flags are not known is refused by name. A mesh of the engine's class
  is left as it is, and so is an empty one.

## Links

The game's navigation is static, so a way up a climbing wall is a link in the level's baked meshes or it is not there.
A wall's two links are its child actors of `CarrotNavLinkProxy`; the game's own construction sets their ends from the
wall's height (`build_wall.h`), and Kadan's preview of the wall does the same before the navigation is built. Before
2026-11-30 the preview left them as the class has them, both from the wall's origin to 50 cm behind it along the
ground. In the game (1.1.1, 2026-11-30) a wall Pikmin had built to 24 of 24 then had no path from its foot to the
platform behind it (`world.path` gave none), and ten Pikmin sent to a treasure on the platform stayed at the foot.

With the links placed (the same area exported again, 2026-11-30): the cooked meshes have the way down from
(0, 80, 170) to the ground before the wall, of `NavArea_DefaultLowCost`, and the way up from (0, -80, 50) to the
ledge, of `NavArea_Branch`, as Area001's wall has them, and the ground at both ends is `NavArea_Off` in all three
meshes there and here. In the game (1.1.1 and 2.0.0) the captain climbed the built wall and the Pikmin following
him came up after him (24 of 26 called from the foot on 1.1.1, 29 of 30 on 2.0.0). A treasure on the ledge was
lifted by three Pikmin and not carried down, and the same happened on the ledge over Area001's own wall, so that is
the game's.

The links are part of the wall's preview, so they are the map's own again while the previews are out. An import
compares a level with the game's file then: when they were left in, the wall of Cave033_F00 differed from its file
and the level came in without its objects (`P4MapKit.Editor.BuildWallPreviewCave033`, 2026-11-30).

## Where a gate stands

A gate marks only its wall's stretch of ground (its `Nav_Box`, `gate_wall.h`), not its pillars. The first test area's
dividing wall ended at the pillars' outer faces, and the navigation had a strip about 20 cm wide beside each closed
gate, through the pillar: the game's path from one room to the other ran there (1.1.1, 2026-11-29). The walls beside a
gate have to reach past its pillars, as the rock does in the game's levels. The guide says so.

## Test status

- `navigation_cook_test.cpp` is a host test of the flags.
- `GameFlagsCook` was run over the 128 game maps on 2026-11-29 (381 meshes, 266,545 polygons) and changed no flag
  and no byte, so the table is the game's. That run is not in `tools/check.py`: the maps are private.
- Editor automation tests, in a test project given the game's three agents for the test
  (`P4GameNavigationTestSupport.h`): `P4MapKit.Kadan.NewLevel` checks that a new level without the game's navigation
  is told to be set up, and that building it leaves one mesh of each of the three classes and none of the engine's.
  `P4MapKit.Export.NewArea` checks that an area whose level has no navigation of the game's is refused, and that
  with it export says the level ships its navigation. `P4MapKit.Export.NewAreaPlacements`, `NewAreaNights`,
  `DandoriStage` and `DandoriChallenge` export levels with it, through the cook's flags step.
- Read from an exported test area's cooked level (two gates, a climbing wall; 2026-11-29): three meshes of the
  game's classes with the three properties the game's have, the config static with no agent mask, and
  `NavArea_Off` polygons with flags 3.
- Played in the game (1.1.1 and 2.0.0 in Eden, 2026-11-30), the same area with a climbing wall of three columns
  and its ledge: Links, above. Both gates were broken on 1.1.1 (two and five added lengths) and one on 2.0.0; the
  captain walked through each with every follower (24, 24 and 30), and on 1.1.1 three Pikmin carried a treasure
  from the far room through an opening to the ship, which took it.
- Played in the game (1.1.1 in Eden, 2026-11-29), an exported test area with two dirt gates and a dividing wall:
  the three meshes were in the world and no other; Pikmin told to fetch a treasure behind a closed gate walked to the
  gate and attacked it of their own accord, as in the game's areas; once it broke, the squad followed through the
  opening, and three Pikmin carried the treasure from behind it back through the opening to the ship, which took it.
