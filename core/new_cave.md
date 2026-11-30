# New caves

What Kadan generates for a creator's story cave, and how the game takes it. `new_cave.h` names the generated assets
and writes the `new_caves` entry. Tsuchi's side is its DESIGN.md, "Added caves" (2026-11-28); `new_area.md`, Caves,
records how the game builds its own.

## What the game needs

From the Tsuchi session, in the game on 1.1.1 (2026-11-28):

- An entrance (`GMadoriRuins_C`) leads to the floor its `PortalTrigger.ToLevelName` names: a floor scene's key
  without `SD_`, whichever area the cave belongs to. A hole (`GDownPortal`) names the next floor the same way.
  Leaving brings the player back out at the entrance they used, with the results titled with the cave's name.
- The cave's scenes in the game's scene list, its record in the story, its name (`MapName.<key>`) and its row of
  `DT_UICaveInfo`. Tsuchi does all four. The cave screen before the entrance looks the row up in the UI manager's
  startup copy of `DT_UICaveInfo` by the cave's key, so without a row the screen is an empty box and the player
  goes in without picking Pikmin.
- The record is in the hub's area, `Area500_P`, unless `area` names a map of the mod's own or of a mod it depends
  on, which holds at most seven: the list of areas shows seven caves of an area and crashes past them.
- `pictures`, one to three textures, fill the row of `DT_UICaveInfoItem_2048_512_Table` under the cave's key, where
  the game's own caves' screen pictures are (`Cave011` has three `T_ui_Thumbnail_Cave011_FNN`).

## What Kadan generates

All in `<mod content>/Caves/<cave ID>/`, with the key `Cave_<mod ID>_<cave ID>` (dots and hyphens as underscores):

- `SD_<key>`: the parent scene. Its `ParentScene` is the game's `SD_Cave`, so the story's initializer, which walks
  an area's stock caves (`SD_CaveAreaNNN`), passes over it. `SceneProc` is `SPDefault`.
- `SD_<key>_F00` to `_F15`: a floor each, naming the parent, opening the floor's level with `bVariableOpenLevel`
  false, and naming its counts `APN_<key>_FNN`.
- `DT_<key>_Menu`, row `<key>`: a `DT_UICaveInfo` row written whole (`cave_info.md`): the form's Pikmin shown and
  found and darkness, and each floor's treasures and castaways as its placement list counts them. Nothing is
  copied from a stock cave's row, whose counts and Olimar log entry are that cave's.
- A placement list for each floor that holds gameplay objects (`F00/`, `F01/`). It is the floor's own list, as an
  area's is (`new_area.md`, The level's own list): the floor's `APL_<key>_FNN` names it and the game makes its
  objects as the floor starts, the ship and camp among them. The cooked floor leaves the objects out, and the
  creator's level keeps them. A floor's counts are what its list makes, without creatures, which the game's caves
  count none of (`explore_counts.md`).
- `APL_<key>_FNN` for each floor: the list of placement lists the floor's cooked level names. The game makes none
  of a level's placed objects without one (`new_area.md`, Areas). The cave's floors have not been played with it.
- Each floor's level brings its own navigation (`navigation_cook.md`).

## Portals

For the length of the export, Kadan points the form's entrance at the first floor and every hole of each floor but
the last at the next floor (`FP4PointPortals`), then gives them back what they named. So the placement lists of the
area and of the floors, and the cooked levels, name the floors, and the creator's levels keep their own. A hole is an
actor whose PortalTrigger's `PortalType` is `DownPortal` (4). Export tells a floor but the last without a hole, and a
last floor with one. A form with no entrance chosen is told the key to set by hand.

## Test status

`new_cave_test.cpp` and `new_level_test.cpp` are host tests. `P4MapKit.Kadan.NewLevelKinds` is an editor automation
test: with stand-in classes, New level makes a cave's floors, and the form it makes plans. No editor test exports a
cave yet, and no exported cave has been played in the game.
