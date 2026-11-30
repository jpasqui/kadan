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
  Area005_P_Objects`), and the cooked level leaves them out. The objects that are there by day and by night are in
  the list the level's own `APL_Area005_P` names, which the game reads itself as the world starts (below). Only the
  lists of a day's or a night's objects are given by a `maps` entry, Tsuchi's route for a map's world
  (`add-a-map.md`), with a mark row that lets the save keep what becomes of them. Test status:
  `P4MapKit.Export.NewAreaPlacements` is an editor automation test.
- The game makes none of a level's placed objects when the level's World Settings name no list of placement lists.
  In the 1.1.1 binary, the function that builds a world's object generators (`FUN_01c034a0`) returns before building
  any when `MyWorldSettings.ActorPlacementInfoListAssets` is empty, and the game then never marks them built. Tsuchi
  gives a `maps` entry's lists only once they are built, so a new area had no ship, camp or any other object. Every
  area of the game's names one such asset, `APL_AreaNNN_P`. Kadan generates one (`APL_Area005_P`, of the
  game's `ActorPlacementInfoListAsset` class) beside the area's scene, and the level names it in its cooked copy only
  (`FP4NameOwnPlacementLists`); the creator's level keeps what it had. Seen in the game (1.1.1, 2026-11-29): with it,
  a new area's ship and camp are there and its four generators are built. Test status: `new_area_test.cpp` is a host
  test of the name, and `P4MapKit.Export.NewArea` an editor automation test that the cooked level names the list.
- A child actor of a placed object (a gate's pillars, a climbing wall's two ends, the ship's box) is made by its
  parent's own component when the game places the parent. So it has no row of its own and is not in the cooked
  level. Before 2026-11-29 both happened: a level with two gates and a climbing wall had 11 rows for 8 objects and
  the children a second time in the level. Seen in the game since (1.1.1, 2026-11-29): the same level has 8 rows,
  four pillars for two gates, and one of each end of the wall. `P4MapKit.Export.NewAreaPlacements` is an editor
  automation test of it. The first test export also shipped the game's `BP_NavLinkProxyForObjTest` whole: the
  wall's two link proxies are child actors, and the cooked level named their class while it held them.
- **The level's own list.** The objects that are there by day and by night (`Area005_P_Objects`) are the level's
  own list: an `ActorPlacementInfoAsset` with no mark row, which `APL_Area005_P` names, so the game makes its
  generators as the world starts. No `maps` entry names it. Tsuchi gives a `maps` entry's lists later, at its first
  look at the world once the game has made its generators, and that is too late for two things. Seen in the game
  (1.1.1, 2026-11-29 and 30) on a test area whose base was moved to (-1200, 0):
  - With every object in the list Tsuchi gives: on the first visit the ship and camp were at (-1200, 0), but the
    captain and Oatchi started 15 cm from the map's origin, the camp read `CampState` `Active` and not `Current`,
    and Pikmin told to build a climbing wall went to the ship for material and stayed in `Build/TakeOut` with the
    wall at 0 of 24. On the second visit of the same session (`story.travel` to the area again) the save had the
    area's generators and the game made them as the world started: the captain started at (-1200, -15), the camp
    read `Current`, and 30 Pikmin built the wall to 24 of 24.
  - With only the base in the level's own list: the first visit started at the base with the camp `Current`, but
    the wall again stayed at 0 of 24 with the Pikmin in `Build/TakeOut`.
  - With every such object in the level's own list: the first visit started at the base, each object was there
    once, and 30 Pikmin built the wall to 24 of 24 in 20 seconds. The same on 2.0.0.
  An area whose base stays at the origin starts the player at the base either way, which is why the first test area
  did not show it.
  - The rows keep the placement numbers they would have in a list with a mark row (`P4BuildPlacementList`, `Own`),
    so a save that got these objects from a list Tsuchi gave has their generators under the same numbers.
  - A day's or a night's objects (`..._Objects_Day`, `..._Objects_Night`) are still given by Tsuchi: how the game
    picks its own lists by the time of day has not been read. Export tells of a base object or an object Pikmin build
    in such a sublevel, and of an area with no base among the objects for day and night (`P4IsBaseObject`: an actor
    with the game's `PodAIComponent`, `AreaBaseCampComponent` or `OnyonAIComponent`).
  - Area001's bases are `GPodCamp01`, `GPodCamp` and `GPodCamp02` with a `GOnyonCamp` each, numbered 0 to 3, the
    first `Current` and the others `Active`. The game's table of bases (`DT_AreaBaseCampTransition`) has rows for 1 to
    3 only, and Tsuchi's row for a new area names base 1. `story.travel`'s second argument is the base's number.
  - Test status: `P4MapKit.Export.NewAreaPlacements` and `NewAreaNights` are editor automation tests of the list,
    its rows, what the cooked list of placement lists names and what the manifest's `maps` gives. The game checks
    are the ones above; no night has been played.
- The level brings its own navigation, built in it for the game's three sizes (`navigation_cook.md`).
- Each row of that list names what it counts for in the area's exploration, and the area's counts are what the
  list makes: its rows' kinds, its creatures and what its objects always drop (`explore_counts.md`). Test status:
  `P4MapKit.Export.NewAreaPlacements` and `P4MapKit.Export.PlacementCounts` are editor automation tests, and
  `explore_counts_test.cpp` is a host test. The rows of a game map's list count for nothing: the game's counts
  asset for that map is not changed.

## Night Expeditions

Tsuchi's side is its DESIGN.md, "Added stage routes" and "Night expeditions at the free numbers". Read there and in
its source on 2026-11-29, and from the game's 442 placement lists on 1.1.1.

- An entry's `night` lists one to three expeditions, each with a preset table, its row and a difficulty from 0 to 5.
  `camp_name` names the first base in the night list. The row is a `PresetPikminDataTable` row: all ten color keys
  for both players, `NightStartCampId` 0 (an added area's nights start at its first base) and a `MaxNightPoint` above
  0. Tsuchi refuses a row that differs, and the points of every unlocked night add up in one 32-bit total.
- Kadan makes the table: `DT_AreaNNN_Nights` beside the area's scene, with rows `Night1` to `Night3` from the form.
  Only the first player's map has Pikmin, as in all 16 of the game's nights. Those nights give 250 or 500 points,
  and 13 of them start with ten Glow Pikmin (`Photon`) (`DT_PresetPikmin`, read 2026-11-29). Nothing is copied from
  one of the game's rows.
- Tsuchi currently runs an area with nights only at areas 5, 7, 8 and 9. That is a precaution of Tsuchi's, not a
  known limit of the game. One night at area 15 never started, the only one tried at 13 or above, and its map had a
  faulty captain, so the fault may be the map's, Tsuchi's or the game's (Tsuchi session, 2026-11-29). An area built
  for another number is given one of the four, and a fifth area with nights is refused. Export tells both.
- When a save has progress in the area under a number from 13 to 31, Tsuchi refuses the area once it has nights
  (`pick` in Tsuchi's `new_maps.cpp`, its working tree of 2026-11-29). So adding nights to a released area can stop
  it loading for its players. Without saved progress, it gets one of the four numbers instead. Tsuchi's tests cover
  both with stand-ins, and neither has been tried in the game. Export warns of it for an area built for 13 to 31. It
  can also happen to one built for 5, 7, 8 or 9, since Tsuchi may have given it another number, so the guide warns of it
  for every area.
- The game splits its lists by the sublevels' names. In all six areas with nights, `Objects` holds the base (`GPod`
  and the camps) and has no day or night in its name, `Objects_Day` has the day's, and `Objects_Night` has
  `GWasurenagusa` and `GWasurenagusaMini`, which nothing else has, and 55 to 91 `GHikariStation`. `GWasurenagusa`
  is the Lumiknoll: the 1.1.1 binary has `NightWasurenagusaHPWidget`, `WasurenagusaAlert` and `WasurenagusaBreak`, and
  its `WasurenagusaAIParameter` has the Glow Pikmin it makes (`PhotonPikminName`, `MaxBirthExtractNum`).
  `GHikariStation` is taken to be the glow source by its name and number, and what the Mini is has not been found.
  None of the three has been checked in the game.
- `WasurenagusaAIParameter.WasurenagusaID` stands beside two sets of colors, and the binary names two HP animations
  (`PA_WasurenagusaHP_000` and `_001`), so it probably tells two Lumiknolls of one night apart. That is not proved.
  Kadan's placement rows cannot hold it yet, so each Lumiknoll has its class's value. What picks an area's
  Lumiknolls for each of its nights has not been found either.
- Tsuchi gives a `maps` entry without a mode by day only, and one with `"mode": "night"` at night only. So an area
  with nights has up to three lists, by its levels' names (`TimeOf`): `AreaNNN_P_Objects` for day and night,
  `..._Objects_Day` and `..._Objects_Night`. The first is the level's own list, which the game reads itself (Areas,
  above), so it holds the base in the story and at night. The story's entry names the day's list and the night's
  entry the night's. Each list makes its placement numbers from its own name, as Tsuchi passes over a row whose
  number the map already has. An area without nights has one list and no `maps` entry. That the game reads the
  level's own list at night too has not been checked in the game.
- Apart from the demo rows, almost every row of the game's night lists has the rebirth type `AlwaysRebirth`, and none
  counts for exploration. Kadan's night list does the same, unless the creator changed an object's `RebirthInfo`.
- `night_message`, Yonny's line, has no field: on 1.1.1 the game did not pick it over its shared night lines
  (Tsuchi's `add-a-map.md`).
- Test status: `new_area_test.cpp` and `export_contract_test.cpp` are host tests. `P4MapKit.Export.NewAreaNights` is
  an editor automation test. No exported night has been played in the game, so whether the shared list works in both
  entries is still to be checked there.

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
- Tsuchi's `new_caves` section adds a cave of a mod's own, and Kadan's New cave form exports one (`new_cave.md`).
