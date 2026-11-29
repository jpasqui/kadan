# Dandori stages

How the game builds its Dandori stages, and what Kadan generates for a creator's stage.
`dandori_stage.h` names the generated assets and writes the `new_stages` entry. Tsuchi's side is
`tsuchi/framework/game/new_stages.cpp` and `give_stage_scenes` in `new_maps.cpp`.

## The game's stages

Read from the game's containers and from an imported copy (game 1.1.1, 2026-11-26).

| Menu | Stock keys | Parent scene's parent |
| --- | --- | --- |
| Jin's Dandori Challenge | `CaveSP001` to `CaveSP012` | `SD_CaveAreaNNN` (`CaveSP003`: `SD_CaveArea002`) |
| Corgwin's Dandori Battle | `CaveVS000` to `CaveVS005` | `SD_CaveAreaNNN` |
| Title screen Dandori Battle | `CaveLVS000` to `CaveLVS005` | `SD_CaveLVS` |

- Scenes are in `/Game/Carrot4/GameScene/Game/Cave/`. Hub stages are under their cave area:
  `CaveArea010/SD_CaveSP003` and `CaveArea010/CaveSP003/SD_CaveSP003_F00`. Title battles are under
  `CaveLVS/`. `SD_Cave` is `/Game/Carrot4/GameScene/Game/SD_Cave`, and `SD_CaveLVS` is
  `/Game/Carrot4/GameScene/Game/Cave/SD_CaveLVS`.
- A parent scene sets `SceneProc` to `/Script/Carrot4.SPDefault` and nothing else.
- A floor scene sets `ParentScene`, `SceneProc` (`SPDefault`), `OpenLevel` and
  `GameSceneInfo.ActorPlacedNumAsset`. `GameSceneInfo` has no other member. Stock floors set
  `bVariableOpenLevel`, and the game picks their level from `DT_CaveSPLevels` or `DT_CaveVSLevels`.
  `CaveSP003_F00` opens `Cave029_F00_P`, `CaveVS001_F00` opens `DDB_AI002_P` and `CaveLVS000_F00`
  opens `DDB_AI001_P`.
- The rule and its clock are not in a scene. A level holds an `ACarrotGameRule` actor whose
  `GameSettings` has `GameRule`, `Minutes`, `Seconds`, `HurryUpSeconds`, `bDisableTimer` and the rest.
- `DT_UICaveInfo` (`/Game/Carrot4/Core/Cave/DT_UICaveInfo`) has a row per stock stage key, with its
  picture (`CaveImageId`, `TextureIndex`), `Rule`, `Difiiculity`, `Timer`, `RecommendPikmin`, the
  feature icons and `FixedNum` (-1 for stock rows). It also has rows named after worlds.
- `DT_PresetPikmin` has 53 rows: the story's night presets (`Area001_0` and so on), and presets named for the
  Dandori stages (`CaveSP_0`, `CaveVS_0`, `CaveLVS_0`), the floors of `CaveESP000` and two `TMCave` levels, with
  camp -1 and no points. These notes said it held only the nights, until it was read whole (2026-11-29).

## What Kadan generates

All in `<mod content>/Stages/<stage ID>/`:

- `SD_<Key>`: the parent scene. Its `ParentScene` is `SD_Cave` for a hub stage, so the game's story
  initializer skips it when it scans an area's caves, or `SD_CaveLVS` for a title battle. `SceneProc`
  is `SPDefault`.
- `SD_<Key>_F00`: the floor. It names the parent, opens the creator's level with
  `bVariableOpenLevel` false (Tsuchi refuses variable selection), and names the counts.
- `APN_<Key>`: the floor's placement counts, with every explore category present.
- `DT_<Key>_Pikmin`, row `Start`: the starting Pikmin, a `PresetPikminDataTable` row with all ten
  color keys in both players' maps, `NightStartCampId` -1 and `MaxNightPoint` 0.
- `DT_<Key>_Menu`, row `<Key>`: for hub stages, a `DT_UICaveInfo` row written whole from the form
  (`cave_info.md`): the rule of its menu, the starting types shown, marked found and suggested, the form's other
  types shown beside them, the level's clock, the form's difficulty and recommended Pikmin, and a `FixedNum` of
  its own. Nothing is copied from a stock stage's row.
- `DT_<Key>_Medals`, row `<world>`: for a challenge with medal scores, its bronze, silver and gold scores
  (see Menu time, difficulty and medals).

The key is the menu's prefix (`CaveSP_`, `CaveVS_`, `CaveLVS_`), then the mod's ID and the stage's ID
with dots and hyphens as underscores. So two mods' stages never share a scene name.

A hub stage's entry has eight members: the title battle's six, `ui`, and `area`. `area` names the
area whose story record keeps the stage's results. Tsuchi takes only `Area500_P` (the Rescue Command Post) or
none: twenty stage records in Area001 overflowed the Explore menu's cave list (seven per area) and crashed the game on
1.1.1, and Area500's records are never in that list (Tsuchi session, 2026-11-27). Kadan writes `Area500_P`.
Corgwin and Jin list a stage once its record is cleared; before that a mod starts it with
`story.play_stage`. A journey names a floor by its scene key without `SD_` (`CaveSP_..._F00`), not its
world, and the game opens the floor scene's fixed level (agreed with the Tsuchi session, 2026-11-26).

## Menu time, difficulty and medals

- The game's stage rows (`CaveSP003`) leave `Timer` and `Difiiculity` at 0. They are in rows named after each
  stage's world: `Cave029_F00_P` (the level `CaveSP003_F00` opens) has `Timer` 420 and difficulty 2. Tsuchi's
  `ui_lookup` gives a mod stage's one row for both its key and its world's name, so Kadan writes both values
  into that row: `Timer` from the level's game rule (`GameSettings.Minutes` times 60 plus `Seconds`), and
  `Difiiculity` from the form, 1 to 5. A hub stage whose level has no game rule with a clock (`bDisableTimer`
  set, or minutes at -1 as the game's rule Blueprints have them) is refused.
- Medals are rows of `/Game/Carrot4/Core/Cave/CaveOtakaraCollectRankTable` (`CaveOtakaraCollectRank`: `Gold`,
  `Silver`, `Copper`), named after the world: `Cave029_F00_P` takes 220, 190 and 160. 106 rows, gold from 30 to
  1800. `BP_CarrotGameRuleStoryCaveOtakaraCollect` names the table in its `CaveOtakaraCollectRankTable`, a field
  of `CarrotGameRule` that a placed actor can set. Tsuchi's added rows take the mod's ID in their name, so a mod
  cannot add a row by a world's name there. Kadan makes `DT_<Key>_Medals` with one row named after the stage's
  world, and points the level's game rule at it while the level cooks (`FP4PointRuleAtMedals`). The creator's
  saved level keeps the game's table. A challenge with medal scores needs a game rule in its level.
- Test status: `P4MapKit.Kadan.DandoriStageMedals` is an editor automation test, and `dandori_stage_test.cpp` a
  host test. Read from the game's 1.1.1 files, 2026-11-27.

## Export

`FP4ExportRun` reads the forms with the other declarations (`ReadDeclarations`), makes each stage's
assets after the placement lists (`BuildStages`), and cooks them after the lists (`CookStages`). The
stage's level and its sublevels ship whole and are not attached to a game map. A stage's level may
hold gameplay objects, which a creator's level otherwise may not. They stay in the cooked level. A
new area's go into a placement list given through a `maps` entry, but Tsuchi gives those lists only
while the game runs one of the story's rules (`placement_mode.h`, story_rules 1, 2, 3, 4, 5 and 7), and a
stage runs under a cave or battle rule. The manifest gets the `new_stages` section.

Test status: `P4MapKit.Kadan.DandoriStageForm`, `P4MapKit.Kadan.DandoriStageAssets` and
`P4MapKit.Export.DandoriStage` are editor automation tests. No exported stage has been played in the game.

## Without Tsuchi

A mod cooked without Tsuchi is a container in the game's `Paks` folder with no manifest. Its new stage ships,
but the game does not find its scenes:

- `GameSceneMgr` keeps its scenes in `GameSceneLib` (+0x90), which it fills the first time a scene is looked up
  (`0x1F44A50`). It makes an object library of `GameSceneData` and loads every asset the asset registry lists under
  `/Game/Carrot4/GameScene` (`0x1F45030`; the path is the literal `Carrot4/GameScene` at `0x80C2F9C`). A scene
  outside that folder is never in it.
- Eden (1.1.1, fixture 3, 2026-11-28): a container in a LayeredFS mod's `romfs/Carrot4/Content/Paks` held two copies
  of `SD_CaveSP003`, at `/Game/Carrot4/GameScene/Game/Cave/KadanProbe/SD_KadanProbeIn` and
  `/Game/Mods/kadan_probe/SD_KadanProbeOut`. The game mounted it (the first package loaded by its path), and
  `GameSceneLib` held 205 scenes with the stock `SD_CaveSP003` and neither copy. The cooked asset registry does not
  learn a mounted container's packages, so a new scene reaches the list only through Tsuchi, which adds it.
- Replacing a stock stage is an edit of its level (or of a stock scene at its own path), which ships whole and is
  found as the game's own.
- The hub menus list cleared cave records, which the game makes from scenes; the title battles list rows of
  `DT_DDBLocalLevelTable` with an unlock entry in the config save. Both need the scene in the list.

## Open

- The creator's level needs a game-rule actor and start points. **Kadan > New level** places both.
- The game's own stages place their gameplay objects through placement lists in the level's World
  Settings. Whether the game runs objects placed directly in a stage's level is to be checked in Eden.
  If it doesn't, Kadan either names a list in the cooked level's World Settings or Tsuchi extends its rule
  check for `maps` placements to the stage rules.
- Eden (1.1.1, Tsuchi's working tree, 2026-11-27): with the row `Cave003_F00_P` of the game's medal table
  overridden to 33, 22 and 11 before entering Dandori Day Care, the stage's HUD showed "Goal 11". So the game finds
  a challenge's medals by its world's name in that table, and reads them as the stage starts. The level's placed
  `BP_CarrotGameRuleStoryCaveOtakaraCollect` names the table and has a clock of 5:00, which the menu shows.
  Clearing the placed actor's table at the first Lua step after the level loaded left "Goal 90": the medals are
  read before then. So whether the game reads the table from the placed actor or from the class default is still
  open; an exported challenge whose cooked rule names another table will tell.
