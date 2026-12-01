# New levels

What Kadan's **New level** puts in a creator's level, and what **Set up level** adds to one that lacks it
(`new_level.h`, `P4NewLevel.cpp`). Read from the game's 1.1.1 files on 2026-11-27, with retoc's legacy
conversion and `package_reader.h`: every export of the levels below, and the tagged properties of their
startup actors.

## What the game's levels hold

| Level | Persistent level | Player sublevel | Objects sublevel |
| --- | --- | --- | --- |
| `Area001_P` (area) | `BP_CarrotGameRuleStory` (`bSuckWasurena`), `BP_EnvController` (`EP_Area001_Day`, `EP_Area001_Night`), `BP_CarrotSkySphere`, `MyWorldSettings` (`CameraClassOverride` `BP_CarrotPlayerCamera_Dither`) | `GAvatar`, `MyPlaceActor` | placement lists |
| `Cave003_F00_P` (Dandori Day Care) | `BP_CarrotGameRuleStoryCaveOtakaraCollect` (`GameRule` `StoryCaveOtakaraCollection`, `Minutes` 5, `Seconds` 0, `CaveThemeType` `Blocks`, `CaveLightMode` `Bright`), `BP_EnvController` (`EP_Cave_Blocks_Bright`), sky, `MyWorldSettings` (`PresetStartName` `Poko2`) | `GAvatar` at (-201.75, -37.75, 60), yaw -90 | `GPod` and `GPodCampSimple` at (-201.75, -37.75, 50), yaw -90; treasures, creatures |
| `DDB_AI001_P`, `DDB_AI002_P` (battles) | `BP_CarrotGameRuleVsYYB` (`CaveThemeType` `Blocks`, `CaveLightMode` `Bright`, `bSeijinAiTeamB`, `GenseiVSDifficulty`; AI002 `Minutes` 5), `BP_EnvController` (`EP_Cave_VS_Blocks_Bright`), sky, `MyWorldSettings` (`PresetStartName` `YYB2`) | `GAvatar` (team A) and `GAvatarOlimar` (team B) | `GOnyonVS` and `GOnyonCampSimple` per team, at its captain's place 10 cm lower; `GPopPlaceActor` item spots |

`Cave033_F00_P` (a story cave's floor; an imported copy read on 2026-11-29) has:

- In the persistent level, `BP_CarrotGameRuleStory`, whose `GameSettings` differ from the class's in two values:
  `bDisableTimer` is true and `CaveThemeType` is `Soil`. Also `BP_EnvController` (`EP_Cave_Soil_Bright`, no night)
  and the sky, with `M_Black_Master`.
- In `Player`, `GAvatar`, and in `Objects`, `GPod` and `GPodCampCave01`, all at one spot. Its `GDownPortal` is in
  `Objects`.
- World settings with no `CameraClassOverride`. `PresetStartName` is `Cave033_F00`, which is no row of
  `DT_PresetPikmin`, so a new floor leaves it unset.

Its second floor was not read. In the game's placement lists, all 91 story cave floors with an `Objects` list have a
`GPod`. 72 have a `GDownPortal` and 28 a `GDungeonExit`: in nearly every cave of several floors each floor but the
last has a hole, and the last has the exit. `EPortalType` has `DungeonExit` as 2 and `DownPortal` as 4.

Every level's world settings are `MyWorldSettings` with `bEnableNavigationSystem` off; a Kadan project's setup
makes that the project's world settings class, so a new level has it. Every level has a navigation mesh of the game's
classes for each of its three agents, and its settings name the game's navigation system (`navigation_cook.md`). All share the sublevel set Background, Demo,
Effects, Foliage, GameArea, NPC, Objects, Player, Sound, SoundOption and Teki; title battles add `LVS_Objects` and
`LVS_Demo`.

## What New level makes

- `<base>_P` and the sublevels `<base>_Ground`, `<base>_Objects`, `<base>_Player` (always loaded), in the mod's
  `Maps` (area) or `Stages` folder. An area's base is `AreaNNN` for the first number the mod's areas do not use; a
  stage's is its ID with a capital letter.
- The recipe's actors with their values (Unreal property text), a 20 m square starter platform with game terrain
  collision, navigation bounds of 40 by 40 m, the world settings, and the navigation: the game's three meshes, built
  under the game's navigation system (`P4BuildGameNavigation`, `navigation_cook.md`). **Set up level** builds them in
  a level that has the engine's mesh, which the game discards.
- The base stands on the starter floor. The floor's top is at 0 (`kGround`), the ship and its camp, or each team's
  Onion and camp, are at 0, and the captain is 10 cm above, as the game's levels have the captain above the camp. A
  camp's own ground is at its origin: placed in the editor on 2026-12-01, `GPodCampSimple`'s ground collision spans
  0.5 cm to either side of it and its mesh starts 0.5 cm above. Up to 0.4.1 the recipe had the heights of the game's
  own levels (Day Care: 50 and 60; `DDB_AI001`: 25 and 35) over a floor at 0, so the base hung 50 cm above the floor,
  or 25 cm in a battle.
- The form: `NA_<Id>`, `DS_<Id>` or `NC_<Id>`, its levels set.
- **New area with a Night Expedition** is an area whose form has one night. It also has the sublevel
  `AreaNNN_Objects_Night`, with one Lumiknoll and four glow sources (`new_area.md`, Night Expeditions). **Set up
  level** adds that sublevel to a saved level that lacks it, and never puts the night's objects in another.
- **New cave** makes 1 to 16 floors in `Maps` (`Grotto_F00_P` and on) and one **New cave** form that lists them, and
  leaves the first open. Each floor but the last has a hole and the last has `GDungeonExit`. Export points the holes
  (`new_cave.md`). The creator places the entrance. Set up level sets up either kind of floor.
- Missing classes are imported from the game's files through the Import page's settings (best effort). So are the
  game's objects the recipe's values name (`Assets`): the environments, the sky's material and an area's camera class.
  New level makes nothing while one is missing. Set up level tells which value it could not set.
- A captain (`GAvatar` or a child) is never put into a new area's placement list: the game's levels keep it in
  their Player sublevel (`P4IsCaptain`).

## An environment controller without its environment

Unreal sets an object property from text that names an object the project lacks to nothing, and reports no error
(4.26's `FObjectPropertyBase::ImportText_Internal` stores what `ParseObjectPropertyValue` found and returns as on
success, whether or not it found anything). A project that had Cave033's environments but not Area001's so got a new
area whose `BP_EnvController` had neither `EnvParamSceneDay` nor `EnvParamSceneNight`, and the export shipped it that
way.

In the game (2.0.0 in Eden, 2026-11-29, read with Tsuchi's reflection) such a controller keeps its components as the
class has them, where Area001's has the values of `EP_Area001_Day` at the time of day:

| Component | Without an environment | Area001 |
| --- | --- | --- |
| `HeightFog` | Unreal's own: density 0.02, falloff 0.2, color (0.447, 0.638, 1), no cutoff | density 0.0898, falloff 0.5448, color (0.127, 0.156, 0.139), cutoff 150000 |
| `PostProcess` focus | `DepthOfFieldFocalDistance` 0, `C4DepthOfFieldParam0` and `3` not overridden | focal distance 300, focal region 3700, `C4DepthOfFieldParam0` (1, 0.88), `Param3` (2000, 3000) |
| `PostProcess` bloom | intensity 0 | intensity 1, threshold 10, fringe 1.3 |
| `SunLight` | intensity 9, white | intensity 14.94, color (255, 254, 239), light function `MI_stg_Area001_ProjectionShadow01` |
| `SkyLight` | intensity 1 | intensity 1.35 |

The level is drawn pale and out of focus: the fog's light blue lies over everything and nothing sets where the
picture is sharp.

Two more things kept a new area from Area001's look, both found the same day:

- **The import brought nothing.** New level asks whether the project has each object with `LoadObject`, and Unreal
  leaves an empty package in memory for one that is not there (`ResolveName` ends in `CreatePackage`). The import
  library took a package in memory for an asset the project had (`FP4KadanLibrary::InProject`), so the import that
  followed reported the object as kept and built nothing. A package in memory now counts by the asset it holds. The
  library is off in automation tests unless a test asks for it, which is why no test met this.
- **The sun and the focus were not the controller's.** In the editor the controller's two sun lights and its
  post-process component are Kadan's storage classes (`P4RecoveredDirectionalLightComponent`,
  `P4RecoveredPostProcessComponent`). The cook of a game map translates them to the engine's classes
  (`P4LevelCook.cpp`); the cook of a creator's own package (`CookObject`) translated only the foliage and particle
  classes. The game cannot load a component of a class it lacks, so the controller's `SunLight`, `StaticSunLight` and
  `PostProcess` were empty in the game, and it set neither the sun (intensity, color, angle, the light function that
  draws an area's large shadows) nor the post-process settings from its environment. `CookObject` now translates
  both. A placed component whose game-only post-process settings were changed is refused by name: writing those takes
  the order of the game's file, which a new level has none of.

With all three, a new area made from a project that had neither environment read in the game (1.1.1 in Eden), at
0.26 of the day: sun intensity 14.16, color (255, 253, 241), the light function `MI_stg_Area001_ProjectionShadow01`,
static sun 1, focal distance 300 and region 3700, bloom 1, fog cutoff 150000. Area001 read 14.85 and (255, 254, 240)
at 0.32 of the day (2.0.0). The new area's sun stands at another angle: Area001's own controller also sets
`DirectionalLightAltitudeAngleOffset` (-7) and `DirectionalLightAzimuthAngleOffset` (29), which the recipe does not
copy.

## Test status

- `new_level_test.cpp` is a host test; `P4MapKit.Kadan.NewLevel` and `P4MapKit.Kadan.NewLevelKinds`
  (a cave and an area with a night) are editor automation tests with stand-in classes. Neither new kind has been made
  with the game's classes, nor played. `P4MapKit.Kadan.NewLevel` also checks the new level's navigation meshes.
- `P4MapKit.Kadan.LibraryEmptyPackage` is the editor automation test of the library's empty package. The cook of the
  storage classes in a creator's package has no automation test: it was read from the cooked level of an exported new
  area and seen in the game (2026-11-29).
- In a project with the game's classes (a copy of the bw-cave033 fixture), New level made a Dandori Challenge and an
  area with every recipe actor, the floor and the navigation, and both exported together (2026-11-27). Not played in
  the game yet, and the battle kinds have not been made with the game's classes yet.
