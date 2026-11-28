# New areas and caves

How the game builds its story areas and caves, and what Kadan generates for a creator's area. `new_area.h`
names the generated assets and writes the `new_maps` entry. Tsuchi's side is `tsuchi/framework/game/new_maps.cpp`.
Read from the game's 1.1.1 files and an imported copy, 2026-11-26.

## Areas

- `SD_Area001` (`/Game/Carrot4/GameScene/Game/Area/`) names `SD_Area` as its parent, runs `SPDefault`, opens
  `/Game/Carrot4/Maps/Main/Area/Area001/Area001_P` by a fixed selection, preloads the area's arrival demos
  (`DemoPlayParamList_Area001`) and names its counts, `APN_Area001_P`, beside the world.
- A mod area is one level built for one number the game has no area of: 5, 7, 8, 9 or 13 to 31. Its world,
  scene, sublevels and placements use the number (`Area005_P`, `SD_Area005`). Tsuchi gives the area that
  number when no other area has it, and otherwise another, renaming the files as they load (`Area005_P` loads
  as `Area013_P`). `new_maps` takes `world` and `scene` for the map and refuses `builds` (Tsuchi's working
  tree, 2026-11-27). Two areas of one mod are built for different numbers.
- An added area opens in Explore and `story.travel` only after the story opens its first base. A quest has
  to run the `UnlockArea` end action with the area's number. The game's `DT_QuestEtc` (listed in
  `DT_QuestList` as `QuestEtc`, row type `QuestEtcData`) has `UnlockArea001` and `UnlockArea002`.
  `UnlockArea002` triggers `OnFirstGame`, judges `QuestEndAnd` on `JudgeEventNames` `[Main_02_Kira_Child_01, 0]`
  and ends with `EndEventType` `Area500Start` and `EndEventNames` `[UnlockArea, 2]`. A mod adds a copy of it to
  `DT_QuestEtc` through a table override, waiting for the quest the creator chooses.
  Tsuchi holds a map field whole as `{"entries": {...}}` while the mod runs, registers the added row with the
  quest manager as the game does at boot, and subscribes it at the player's next arrival in a level, on 1.1.1
  only. Kadan writes `<mod>:unlock_<area>` (`NewArea::Quests`) with `"UnlockArea": "<mod>:<area>"`, the map's ID
  where the number goes; Tsuchi puts in the number it gave the area. The row's name is at most 47 bytes after
  the colon (Tsuchi's ID rule), so an area ID is at most 40 characters.
- A mod's quest row does not run on a save that has never had it, whatever its `TriggerTypes`: the quest save keeps
  `ActiveQuests` and `EndList` by name, and an unknown row is neither. Seen by the Tsuchi session (1.1.1, fixture 4,
  a story-complete save, 2026-11-28): a registered row judging `TalkNpc` on Yonny opened area 7's first base only
  after Lua called `SequenceEvent:SeqEventCreateQuest`. Tsuchi now does that step itself (its local main, not yet
  committed; DESIGN.md "A quest starts listening in saves made before the mod"): when a story world loads, it puts
  each `OnFirstGame` row a manifest added that the save has neither active nor ended on the save's
  `ReservedCreateNames`, once per save, as `SeqEventCreateQuest` does. Seen in the game (1.1.1, fixture 4, the same
  save, nothing created by hand): a row of Kadan's shape, judging `QuestEndAnd` on `TriggerUI_Area002_Complete_Area`,
  which that save had long ended, opened its area by the time the hub loaded. A quest waiting on an ended quest fires
  as soon as the game takes it on. Kadan's row needs no change. A brand-new save, other builds and Olimar's quest
  tables are not checked.
- Kadan's scratch-level Play already makes a creator's level into a playable area for a free number. It clones
  the level under the area's names, builds its navigation, prepares its World Settings, writes a root world from
  the game's template with the first base, player stream and arrival demo, and makes the scene and counts
  (`P4CookGamePreviewContent`). Area export makes the area the same way and declares it under `new_maps`.
- The area's gameplay objects go into a placement list of the level's own (`<area folder>/Placements/
  Area005_P_Objects`), which a `maps` entry gives that level, and the cooked level leaves them out. Tsuchi's
  `add-a-map.md` names this route (a `maps` entry for the map's world), and the list's mark row lets the save keep
  what becomes of them. Test status: `P4MapKit.Export.NewAreaPlacements` is an editor automation test.
- Each row of that list names what it counts for in the area's exploration, and the area's counts are what the
  list makes: its rows' kinds, its creatures and what its objects always drop (`explore_counts.md`). Test status:
  `P4MapKit.Export.NewAreaPlacements` and `P4MapKit.Export.PlacementCounts` are editor automation tests, and
  `explore_counts_test.cpp` is a host test. The rows of a game map's list count for nothing: the game's counts
  asset for that map is not changed.

## Without Tsuchi

The game's menus of areas (Explore, Night Expeditions, Olimar's tale and about 40 other readers) take their area
numbers from one array at `0x93754C8`, which only a static initializer (`_INIT_235`) writes. No table or asset adds
a number to it, so a mod cooked without Tsuchi cannot add an area. Its New area form still ships the levels and
scene, and export says the game will not list them. Replacing one of the game's areas is an edit of its level, which
ships whole. The game also finds an area's scene only through its asset registry, which a mod's container is not in
(`dandori_stage.md`, Without Tsuchi). Read in the 1.1.1 binary, 2026-11-28.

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
