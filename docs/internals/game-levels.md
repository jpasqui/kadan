# Areas, caves and Dandori stages

How the game builds its levels, and the limits that shape what Kadan generates. Unless a line says
otherwise, these facts were read from the game's 1.1.1 files. "Seen in the game" means someone ran
it there. The code that writes each kind is `core/new_area.h`, `new_cave.h`, `dandori_stage.h` and
`new_level.h`.

## Scenes need Tsuchi

The game finds a scene only through its asset registry, under `/Game/Carrot4/GameScene`. It loads
that list once (`0x1F45030`), and a mounted container never adds to it. Seen on 1.1.1: copies of a
stock scene inside and outside that folder were both missing, though the container had mounted.

The list of areas isn't data either. About 40 menus and other readers use one array (`0x93754C8`),
and only a static initializer fills it. So without Tsuchi, a mod can replace a stock area or stage
at its own path, but can't add one.

## What the game's own levels and scenes hold

Kadan's recipes and generated scenes follow these examples:

- **Scenes.** `SD_Area001` has `SD_Area` as its parent, runs `SPDefault`, opens its level by a fixed
  selection, preloads the area's arrival demos and names its counts. A stage's parent scene sets
  only `SceneProc` (`SPDefault`), plus its own parent. `GameSceneInfo` holds only
  `ActorPlacedNumAsset`.
- **Stage examples.** `CaveSP003_F00` opens `Cave029_F00_P`, `CaveVS001_F00` opens `DDB_AI002_P` and
  `CaveLVS000_F00` opens `DDB_AI001_P`. Stage scenes are in `/Game/Carrot4/GameScene/Game/Cave/`:
  hub stages under their cave area, and title battles under `CaveLVS/`.
- **Preset Pikmin.** `DT_PresetPikmin` holds story nights and stage presets. Stage presets have camp
  -1 and no points.
- **Sublevels.** Stock levels stream `GameArea`, `Background`, `Foliage`, `Plants`, `Effects`,
  `Player` and `SoundOption` as `LevelStreamingAlwaysLoaded`, and `Objects`, `Teki`, `NPC`, `Demo`
  and `Sound` (plus `*_Day`, `*_Night`, `Hero_*`, `LVS_Objects`, `LVS_Demo`) as
  `LevelStreamingDynamic` with `bShouldBeLoaded=false, bShouldBeVisible=false` (read from 1.1.1
  `Area001_P`, `Cave000_F00_P`, `Cave003_F00_P`, and confirmed live on 1.1.1). New level follows
  the same split: `Ground` and `Player` are `LevelStreamingAlwaysLoaded`; `Objects` and
  `Objects_Night` are `LevelStreamingDynamic` (visible in the editor, not auto-loaded at runtime).
- **Folders.** From the container listing: each level has a folder named for it, with `Sublevels`
  inside. Areas are under `Carrot4/Maps/Main/Area` (`Area003/Area003_P`), cave floors under their
  cave's folder (`Maps/Madori/Cave/Cave003/Cave003_F00`, which also holds `ActorPlacementInfo` and
  `ActorPlacedNum`), and the battles of both menus under `Maps/Madori/Ddb` (`DDB_AI001`). A challenge
  is a one-floor cave: the twelve `CaveSP` scenes open `CaveNNN_F00_P` levels. New level uses the
  same folders in the mod's content folder. A challenge's level is named without a floor, so it gets
  no cave folder around it. Nothing finds a level by its folder, so levels made before stay in the
  shared `Maps` or `Stages` folder.

| Level | Game rule | Environment | Start |
| --- | --- | --- | --- |
| `Area001_P` | `BP_CarrotGameRuleStory` with `bSuckWasurena` | `EP_Area001_Day` and `_Night` | `CameraClassOverride` is `BP_CarrotPlayerCamera_Dither` |
| `Cave003_F00_P` (challenge) | `BP_CarrotGameRuleStoryCaveOtakaraCollect`: `StoryCaveOtakaraCollection`, 5:00, `Blocks`, `Bright` | `EP_Cave_Blocks_Bright` | `Poko2`, `MaxUndilatedFrameTime = 0.03`; captain 10 units above the ship and camp |
| `DDB_AI001_P`, `DDB_AI002_P` (battles) | `BP_CarrotGameRuleVsYYB`: `Blocks`, `Bright`; AI002 is 5 minutes | `EP_Cave_VS_Blocks_Bright` | `YYB2`, `bSplitScreen = True`, `VsPopParameterAsset` (`VPP_AI01` on AI001, `VPP_06` on AI002; all 6 stock battles set a `VPP_*` table for Bonus Finds/roulette), `MaxUndilatedFrameTime = 0.03`; each captain 10 units above that team's Onion and camp |
| `Cave033_F00_P` (cave floor) | `BP_CarrotGameRuleStory` with no timer, `Soil` | `EP_Cave_Soil_Bright`, no night | `MaxUndilatedFrameTime = 0.03`; captain, ship and `GPodCampCave01` share one spot |

Each captain is in the Player sublevel, and the ship, camps and Onions are in Objects. Every stock persistent map (134/134 in 1.1.1) wires `BP_EnvController.CarrotSkySphere` to its `BP_CarrotSkySphere` actor, and every stock cave, challenge and battle (110/110) sets `MyWorldSettings.MaxUndilatedFrameTime = 0.03`.

## Areas

- **Numbers.** An area is built for a number the game doesn't use: 5, 7, 8, 9 or 13 to 31. Tsuchi
  may give it another and rename its files as they load. Two areas in one mod need different built
  numbers. Where a table needs the number, write the map's ID, as Kadan's unlock quest does.
- **Unlocking.** A new area is listed once its first base is open. A quest does that with the
  `UnlockArea` end action. The game doesn't start a quest row that a save has never had, so Tsuchi
  queues it when a story world loads. Seen on 1.1.1, on a story-complete save only.
- **Quest names.** Tsuchi allows 47 bytes after the colon, which limits an area ID to 40 characters.

### Placed objects need a list

The game makes none of a level's placed objects when
`MyWorldSettings.ActorPlacementInfoListAssets` is empty (`FUN_01c034a0`). It never marks the
object generators as built either, so Tsuchi's lists would never be added. Every new area, cave
floor and Dandori stage therefore names its own `APL_` asset, but only in the cooked copy.

**That asset is named after the level** (`APL_Area005_P`, `APL_Grotto_F00_P`), as the game's are
(`APL_Cave003_F00_P`). The game names each object it makes from a level's lists by the `APL_`
asset's name, less `APL_` and `_P` (1.1.1 code at `0x1C02960`). It puts to sleep (hidden, without
collision, frozen where placed) the objects whose name isn't the current sublevel's (`0x1ECDEB0`).
The ship is exempt. Kadan 0.4.4 named a stage's and a cave floor's after their scene keys
(`APL_CaveSP_<mod>_<stage>`, `APL_Cave_<mod>_<cave>_F00`). On 2.0.0 a challenge then showed only its
ship and Pikmin, and a cave floor's treasures, camp and hole were hidden at their placed height.
Named after the level, both showed and fell to the floor, seen in the game on 2.0.0. So the current
sublevel is presumably the level's name less `_P`, on a cave floor too. That would also be why a
stage's sublevels' names must contain it.

Objects used both day and night must be in **the level's own list**, not one Tsuchi gives through
`maps`. Tsuchi's lists arrive after the world starts. Seen on 1.1.1, with the base moved away from
the origin:

| What Tsuchi's later list held | First visit |
| --- | --- |
| Every object | The captain started at the origin, the camp wasn't `Current`, and Pikmin couldn't build a wall |
| Everything but the base | The start was right, but Pikmin still couldn't build the wall |
| Nothing: all in the level's own list | Everything worked, on 2.0.0 too |

A base at the origin hides the starting-point problem, so don't test with one. Keep each row's
placement number the same whichever list holds it, because saves use those numbers.

A placed object's child actors, such as gate pillars, the ends of a climbing wall or the ship's box,
are made by their parent. Giving them rows or leaving them in the cooked level makes duplicates.

Unreal 4.26 doesn't save where a component stands in the world. It works that out when it registers
the component. The editor registers nothing in a sublevel it hides, so those parts read as standing
at the origin. A level export loads without its map is registered in a world of its own, without the
transform the map streams it with. Read placed objects' places inside `FP4PlaceInMap`. Seen in the
editor test `P4MapKit.Export.ClosedLevelPlacements`. Whether the game's maps stream any level with a
transform other than the identity is unknown.

A captain belongs in the Player sublevel, never in a placement list.

### Night expeditions

- In all six stock areas with nights, the base is in `Objects`, which has no day or night suffix.
  `Objects_Day` holds the day's objects. `Objects_Night` holds the Lumiknoll (`GWasurenagusa`),
  `GWasurenagusaMini` and 55 to 91 `GHikariStation`. Nothing else uses the first two.
- Tsuchi gives a `maps` entry without a mode by day only, and one with `"mode": "night"` only at
  night. Objects for both stay in the level's own list. Each list makes its placement numbers from
  its own name, because Tsuchi skips a number the map already has.
- A preset row needs all ten color keys for both players, `NightStartCampId` 0 and a
  `MaxNightPoint` above 0. The points of every unlocked night share one 32-bit total.
- Apart from demo rows, almost every stock night row uses `AlwaysRebirth`. None counts for
  exploration.
- Tsuchi runs areas with nights only at 5, 7, 8 and 9. This is a precaution, not a known limit of
  the game. **Adding nights to a released area can stop it loading** for players whose progress is
  saved under 13 to 31. Its built number doesn't show who is affected, since Tsuchi may have given
  it another.

Still unknown: whether the game reads the level's own list at night, what picks the Lumiknolls for
each night, and what `WasurenagusaID` and `GWasurenagusaMini` do. `GHikariStation` is taken to be
the glow source from its name and number.

## Caves

- Scenes go from `SD_Cave` to `SD_CaveAreaNNN`, `SD_CaveNNN` and then `SD_CaveNNN_FXX`. A new cave's
  parent is `SD_Cave` itself, so the story's setup, which walks each area's stock caves, skips it.
- Entrances (`GMadoriRuins_C`) and holes (`GDownPortal`) name a floor's **scene key without `SD_`**,
  not its world. A stock hole has `PortalType` `DownPortal` (4), `PortalNumber` 1 and
  `ToPortalNumber` 0. `DungeonExit` is 2.
- Kadan changes portal targets only during export, then restores the creator's own.
- The screen before a cave reads a copy of `DT_UICaveInfo` made at startup. With no row, the screen
  is empty and the player can't pick Pikmin. See [game data](game-data.md).
- The area list shows seven caves and **crashes with more**. A cave's record goes in `Area500_P`
  unless its entry names a mod's own map, which can hold seven.
- All 91 stock cave floors with an `Objects` list have a `GPod`. In nearly every cave with several
  floors, each has a hole except the last, which has the exit.

## Dandori stages

- Stock stage keys start with `CaveSP` (challenges), `CaveVS` (hub battles) or `CaveLVS` (title
  battles). A new hub stage's parent is `SD_Cave`, for the same reason as a cave's. A title
  battle's is `SD_CaveLVS`.
- A floor must set `bVariableOpenLevel` to false. Stock floors set it to true, so the game picks
  their level from a table, but Tsuchi refuses that. A journey names the floor's scene key without
  `SD_`, not its world.
- **Store results in `Area500_P`.** On 1.1.1, twenty stage records in Area001 overflowed the same
  seven-cave list and crashed the game. Area500's records are never in it.
- Corgwin and Jin list a stage once its record is cleared.
- The rule and clock belong to the level's `ACarrotGameRule` actor, not its scene. A hub stage needs
  a clock.
- Stock time and difficulty are in a row named after the world, not the stage. Tsuchi uses a mod
  stage's one row for both names, so Kadan puts both values there.
- Medals are also found by the world's name, and they are read as the stage starts. A mod can't add
  a row with that name, so the cooked level's rule names a medal table of its own. Whether the game
  uses the placed rule's table or the class default is **still unknown**. On 1.1.1, changing the
  stock row changed the goal, but clearing the actor's table after loading was too late to tell.
- **Stages name their own placement lists.** `Cave029_F00_P` names `APL_Cave029_F00_P`, whose
  lists hold its creatures, objects and NPC, one per sublevel. The ship, camps and Onions have rows;
  the captains don't. The stock cooked `LevelStreamingDynamic` sublevels (`Objects`, `Teki`, `NPC`)
  also keep every listed object as a level actor, and because they aren't auto-loaded at runtime
  everything spawns once from the lists (confirmed on 1.1.1 and 2.0.0). Kadan keeps gameplay actors
  in cooked `LevelStreamingDynamic` sublevels to match stock, and still strips any gameplay actor
  placed in an `AlwaysLoaded` level (`_P`, `Ground`, or legacy `AlwaysLoaded` `Objects` sublevels)
  from the cooked `.umap` so it doesn't spawn twice. The list of lists is named after the level, as
  above.
- **Battle camps are numbered.** In `DDB_AI001_P` and `DDB_AI002_P` (1.1.1 files), the camp under
  team A's Onion has `AreaBaseCamp.BaseCampId` 0 and team B's has 1. The camp class
  (`GOnyonCampBase`) gives 0, and the component's own default isn't 0. On 2.0.0, a Kadan battle
  with both camps at 0 started team A's captain and both Onions at team B's camp. New level gives
  the second camp 1. A creator who places camps by hand has to number them.
- **Title battles have a second list.** `DDB_AI001_P` and `DDB_AI002_P` also name
  `ActorPlacementInfoListAssetForLVS`, a copy of their objects with other placement numbers. When a
  flag, presumably the title-screen battle's, is set, `FUN_01bff640` reads that list alone if it is
  named, else `ActorPlacementInfoListAssets`. Kadan names only the latter. Two more single-list
  fields work the same way under flags nobody has identified.
- **Stage counts aren't zero.** They count treasures and gold nuggets but no creatures, as caves
  do: `Cave029_F00` counts 10 treasures and 143 nuggets, and none of its 11 creatures. What the game
  reads them for is **unknown**. `SD_CaveLVS000_F00` opens `DDB_AI001_P` but names AI002's counts.

## Level setup

- Every stock level turns off `bEnableNavigationSystem` in `MyWorldSettings` but brings its own
  navigation meshes. See [navigation](navigation.md).
- `Cave033_F00`'s `PresetStartName` isn't a row of `DT_PresetPikmin`, so don't copy that pattern.
  A new cave floor leaves it unset.
- `GPodCampSimple`'s ground is at its origin, so the base stands on the starter floor at 0 with the
  captain 10 cm above it. Stock base heights only suit stock floors and leave the base floating
  here.
- Area001's controller also sets sun angle offsets (altitude -7, azimuth 29). The built-in default
  recipe leaves them at 0; basing a level on a stock map copies its offsets and sky settings.
- **Lightmass.** A stock map's World Settings hold none of its Lightmass settings. Its day
  environment's `EnvParamWorldSettings` section does, and the sections read all turn on ambient
  occlusion and its material mask. Stock lightmaps have the mask, and the terrain master materials
  read `PrecomputedAOMask`. A creator's own build makes the mask only when the persistent level's
  World Settings turn both on, so New level and Set up level copy the section there and turn them
  on, and export counts lightmaps without the mask. What a missing mask changes in the game is
  **still unknown**.

### Traps that cook without an error

- **A missing object becomes empty.** In Unreal 4.26, setting an object property from text clears
  it when the object isn't in the project, and still reports success. An environment controller
  left this way makes the level pale and out of focus. Check that each object exists first.
- **A package in memory may be empty.** `LoadObject` leaves an empty package behind for a missing
  asset. Check for the asset, not its package, or the import is skipped as already done.
- **The game can't load Kadan's storage classes.** In the editor, the sun and post-process
  components are `P4Recovered…` classes. Both the game map cook and `CookObject` must change them to
  the engine's classes, or those components are empty in the game.
- **Unset `SkyLight.SourceType` turns shadows black once control starts.** `BP_EnvController`'s
  default `SkyLight.SourceType` is `SLS_SpecifiedCubemap` with no cubemap. On arrival (seen on
  1.1.1 and 2.0.0 in Eden, and read in 1.1.1 `mod_EnvController_ApplyLevelEnvironment` /
  `FUN_01f663a0`), the game builds its nine sky-light cache snapshots before applying
  `EnvParamSceneDay`, so a level that doesn't save `SLS_CapturedScene` captures nine empty snapshots
  and loses sky fill light when the clock starts. Every stock area (`Area001_P`–`Area500_P`),
  `Cave003_F00_P`, `DDB_AI001_P` and `DDB_AI002_P` save `SkyLight.SourceType = SLS_CapturedScene`;
  soil/brick caves (`Cave033_F00_P`, `Cave029_F00_P`, 1.1.1 files) keep `SLS_SpecifiedCubemap` and
  save `SkyLight.Cubemap`. New level saves the matching setting, and export's
  `FP4CookEnvSkyLightSource` supplies it from `EnvParamSceneDay` when a level left the default.
