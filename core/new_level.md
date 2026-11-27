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

Every level's world settings are `MyWorldSettings` with `bEnableNavigationSystem` off; a Kadan project's setup
makes that the project's world settings class, so a new level has it. All share the sublevel set Background, Demo,
Effects, Foliage, GameArea, NPC, Objects, Player, Sound, SoundOption and Teki; title battles add `LVS_Objects` and
`LVS_Demo`.

## What New level makes

- `<base>_P` and the sublevels `<base>_Ground`, `<base>_Objects`, `<base>_Player` (always loaded), in the mod's
  `Maps` (area) or `Stages` folder. An area's base is `AreaNNN` for the first number the mod's areas do not use; a
  stage's is its ID with a capital letter.
- The recipe's actors with their values (Unreal property text), the starter floor (`CMA_T02_CF_1x1_001` tiled to
  cover 20 m), navigation bounds of 40 by 40 m, the world settings, and the navigation (`P4BakeWorldNavigation`).
- The form: `NA_<Id>` or `DS_<Id>`, its level set. A stage's `From` is `CaveSP000`, `CaveVS001` or `CaveLVS000`.
- Missing classes are imported from the game's files through the Import page's settings (best effort).
- A captain (`GAvatar` or a child) is never put into a new area's placement list: the game's levels keep it in
  their Player sublevel (`P4IsCaptain`).

## Test status

- `new_level_test.cpp` is a host test; `P4MapKit.Kadan.NewLevel` is an editor automation test with stand-in classes.
- In a project with the game's classes (a copy of the bw-cave033 fixture), New level made a Dandori Challenge and an
  area with every recipe actor, the floor and the navigation, and both exported together (2026-11-27). Not played in
  the game yet, and the battle kinds have not been made with the game's classes yet.
