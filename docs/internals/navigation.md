# Navigation

There are two routes. A **new level** ships its own navigation meshes
(`P4ExportNavigation.cpp`, `core/navigation_cook.h`). For an **edited stock map**, Kadan exports a
`.nav` file that Tsuchi swaps in (`core/navigation_map_export.h`).

## What the game accepts

These facts come from 128 cooked 1.1.1 maps: areas, cave floors and stages.

- Each persistent level has a static mesh for each of three agents: `Pikmin` (radius 12),
  `SmallOtakara` (34) and `BigOtakara` (70). Four areas also have the three Olimar-mode `Hero`
  meshes. No tile has a compressed cache.
- **The game discards Unreal's own mesh.** `RegisterNavData` takes a mesh only when both its class
  and its size match an agent, and the game's agents use the game's classes.
  `RecastNavMesh-Default` matches none. The discard was read from the engine's source. On 1.1.1, a
  level that shipped that mesh had none of the game's classes, and Pikmin wouldn't walk far to work.
- The navigation config has `bStrictlyStatic` and `bAutoSpawnMissingNavData` on and no
  `SupportedAgentsMask`. A static system builds nothing, so Kadan turns that setting off and limits
  the agents while it builds, then uses the game's values while it cooks.

Build with the placed objects in the scene, because each one marks the ground under it. The
editor's object previews must be on too: they set a gate's length, a wall's height and links, and
a geyser's link. Turn them off before comparing an import with the game's file, or the preview
links look like changes.

## Polygon flags

Each area class has the same flags in every map, and a link also has `0x8000`. The editor takes
flags from Kadan's area classes, which have none, so `GameFlagsCook` sets the game's values:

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

`NavArea_Null` and the engine's `NavArea_LowHeight` are 0. The flags for `NavArea_AmeBozu`,
`NavArea_AvatarOff`, `NavArea_LowCeiling` and `NavArea_Pankuzu` are **unknown**, because no map uses
them. Export refuses ground with unknown flags rather than guess. Running this table over all 128
maps changed no bytes. The maps are private, so `tools/check.py` can't repeat that check.

## Links and gates

The navigation is static, so Pikmin can climb a wall only if its links are in the baked meshes. The
game's construction sets the ends of a wall's two `CarrotNavLinkProxy` children from its height, so
the preview must do the same before the build. With the class's default ends, a finished wall had
no path up it on 1.1.1. With the correct ends, the captain and Pikmin could climb it on 1.1.1 and
2.0.0.

A geyser has two links in the game's navigation: the first point link of its `CarrotNavLinkProxy`
child, and the first link of its NavLink component, which ends where the geyser lands. In
Cave011_F00 both are `NavArea_Work` (read from the game's navigation by the geyser editor test; the
version of its game files isn't recorded). The proxy class's link is 50 cm long. The game's levels
have it from the proxy to the landing: all 38 of their geysers, read from the cooked maps (game
version not recorded). A geyser Kadan imported (Cave011_F00), added or copied has the class's link,
so the preview puts it at the landing (`core/geyser_link.h`).

In Kadan's test project the proxy class's link is `NavArea_Default`, where the game's class has
`NavArea_Work` (1.1.1, cooked Blueprint); why isn't known. A geyser added to a stock map gets that
link and no NavLink link, since the stock bake leaves the geyser out as gameplay. Whether Pikmin use
these links, or need `NavArea_Work`, hasn't been checked in the game.

Export builds every stock map, and each level of the mod's own that isn't open, in a copy
(`FP4ExportNavigationWorld`). A copy makes its child actors again from their templates, and so does
a sublevel that is hidden and shown again, so the link proxies there have their class's links. The
previews run in the copy before each build, and are forgotten with it. A level that isn't open then
holds the copy's tiles, which its cook writes.

On the test ledge, Pikmin lifted a treasure but didn't carry it down. They did the same at Area001's
own wall, so this isn't an export fault.

A gate marks only the ground under its wall, not its pillars. If a dividing wall stops at the
pillars' outer faces, it leaves a narrow path through them. Extend the wall past the pillars, as the
game's levels do.

## Swapping a stock map's navigation

- Pass the persistent `_P` map. Sublevels have no Recast actors.
- Olimar's meshes need a second bake with the `*_Hero_*` sublevels loaded. Without one, the exporter
  uses the normal bake for them, so the caller must decide whether that's acceptable.
- A stock mesh with no baked mesh of the same radius keeps the game's navigation.
- Area IDs must match Unreal's fixed values: `NavArea_Default` is 63 and `NavArea_Null` is 0. Other
  areas are matched by class name.
- Don't export `dtLink` data. The game makes those links again when it adds each tile. This is
  separate from the game's jump and drop links, which `CarryStockLinks` copies.
- The game's own walls and geysers have their links in the bake and in the game's navigation. A
  carried link with both ends within its reach of a baked one gives that one its area, flags and id
  instead of being added again (`MatchBakedLinks`; mapkit.convert adds it twice). A stock object
  that was moved still gets its old link from the game's navigation.
