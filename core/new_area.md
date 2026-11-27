# New areas and caves

How the game builds its story areas and caves, and what Kadan generates for a creator's area. `new_area.h`
names the generated assets and writes the `new_maps` entry. Tsuchi's side is `tsuchi/framework/game/new_maps.cpp`.
Read from the game's 1.1.1 files and an imported copy, 2026-11-26.

## Areas

- `SD_Area001` (`/Game/Carrot4/GameScene/Game/Area/`) names `SD_Area` as its parent, runs `SPDefault`, opens
  `/Game/Carrot4/Maps/Main/Area/Area001/Area001_P` by a fixed selection, preloads the area's arrival demos
  (`DemoPlayParamList_Area001`) and names its counts, `APN_Area001_P`, beside the world.
- A mod area is built for one to four of the free area numbers 5, 7, 8 and 9. Each build's world, scene,
  sublevels and placements use its number (`Area005_P`, `SD_Area005`). Tsuchi gives the mod one of them.
- An added area opens in Explore and `story.travel` only after the story opens its first base. A quest has
  to run the `UnlockArea` end action with the build's number. The game's `DT_QuestEtc` (listed in
  `DT_QuestList` as `QuestEtc`, row type `QuestEtcData`) has `UnlockArea001` and `UnlockArea002`.
  `UnlockArea002` triggers `OnFirstGame`, judges `QuestEndAnd` on `JudgeEventNames` `[Main_02_Kira_Child_01, 0]`
  and ends with `EndEventType` `Area500Start` and `EndEventNames` `[UnlockArea, 2]`. A mod adds a copy of it to
  `DT_QuestEtc` through a table override, waiting for the quest the creator chooses and naming its build.
  Tsuchi holds a map field whole as `{"entries": {...}}` while the mod runs, registers the added row with the
  quest manager as the game does at boot, and subscribes it at the player's next arrival in a level, on 1.1.1
  only. Kadan writes `<mod>:unlock_<area>_area<NNN>` (`NewArea::Quests`) only for an area with one build: every
  row of the manifest runs, so a quest per build would open numbers the area was not given.
- Kadan's scratch-level Play already makes a creator's level into a playable area for a free number. It clones
  the level under the area's names, builds its navigation, prepares its World Settings, writes a root world from
  the game's template with the first base, player stream and arrival demo, and makes the scene and counts
  (`P4CookGamePreviewContent`). Area export makes each build the same way and declares the area under `new_maps`.
- A build's gameplay objects go into a placement list of the build level's own (`<area folder>/Placements/
  Area005_P_Objects`), which a `maps` entry gives that level, and the cooked level leaves them out. Tsuchi's
  `add-a-map.md` names this route (a `maps` entry for the map's world), and the list's mark row lets the save keep
  what becomes of them. Test status: `P4MapKit.Export.NewAreaPlacements` is an editor automation test.
- Each row of that list names what it counts for in the area's exploration, and the build's counts are what the
  list makes: its rows' kinds, its creatures and what its objects always drop (`explore_counts.md`). Test status:
  `P4MapKit.Export.NewAreaPlacements` and `P4MapKit.Export.PlacementCounts` are editor automation tests, and
  `explore_counts_test.cpp` is a host test.

## Caves

- Story caves are `CaveNNN`, grouped by area: `/Game/Carrot4/GameScene/Game/Cave/SD_CaveAreaNNN` (parent `SD_Cave`),
  `CaveAreaNNN/SD_CaveNNN` (parent `SD_CaveAreaNNN`), and floors `CaveAreaNNN/CaveNNN/SD_CaveNNN_FXX` (parent
  `SD_CaveNNN`, a fixed `OpenLevel`, counts `APN_CaveNNN_FXX_P` beside the floor's world). `SD_AreaNNN` does not
  name its cave group, so the two are presumably matched by number.
- CaveArea001 has Cave001, 002, 004, 005 and 033; 002 has 006, 007, 009 and 010; 003 has 011 to 014; 004 has 024
  to 026; 006 has 016, 018 and 019; 010 has 021 to 023. `SD_CaveArea500` exists too. Hub stages sit beside them.
- A floor's hole is a `GDownPortal` (`/Game/Carrot4/Placeables/Gimmicks/Portal/GDownPortal`) placed in the floor's
  `Objects` sublevel. Its `PortalTrigger` has `PortalType` `DownPortal` (4), `PortalNumber` 1, `ToLevelName`
  `Cave033_F01` (the next floor's scene key without `SD_`), `ToSubLevelName` none and `ToPortalNumber` 0.
- An area's entrances are in its `Objects` sublevel. In `Area001_Objects` their `ToLevelName`s are the floors
  `Cave001_F00`, `Cave002_F00`, `Cave002_F02`, `Cave004_F00`, `Cave004_F01`, `Cave005_F00`, `Cave033_F00`, and the
  stages `CaveSP001_F00` and `CaveVS000_F00`.
- `DT_UICaveInfo` has a row per story cave (`Cave033`: picture, treasures, castaways, rule, log book).
- The runtime side of new caves (a `new_caves` manifest section, the save record, entrance travel, the cave
  list) is the Tsuchi session's. The manifest's shape is to be settled with it.
