# Cave screen rows

What each field of a `DT_UICaveInfo` row (`UICaveInfoTable`) holds, and what Kadan writes in it. `cave_info.h`
writes a row whole for a new cave's screen and a Dandori stage's menu; no field is copied from one of the game's
rows. Read from the game's 96 rows on 1.1.1 (an import of `/Game/Carrot4/Core/Cave/DT_UICaveInfo`, 2026-11-28).

| Field | What the game's rows hold | What Kadan writes |
| --- | --- | --- |
| `FeatureIcon01` to `08` | The Pikmin types the screen shows, one flag each in the order of `EPikminColor` (Red, Blue, Yellow, Rock, Wing, Purple, White, Ice). Every Dandori battle shows exactly the type it is played with (`DDB_AI002_P` and `CaveLVS001` Ice, `DDB_AI004_P` Rock). | A cave: the form's **Pikmin shown**. A stage: its starting types and the form's **Other Pikmin**. |
| `GetColorIcon01` to `08` | The types marked as found there, in the same order. `Cave033`, where Ice Pikmin are found, marks Ice. A battle marks its one type, a challenge its starting types. | A cave: the form's **Pikmin found here**. A stage: its starting types. |
| `TargetPikminColor` | A stage's suggested Pikmin, which the pick offers: a battle's one type, a challenge's starting types. Empty for story caves. | A stage's starting types, in the game's order. Empty for a cave. |
| `Otakara`, `SURVIVOR` | A story cave's treasures and castaways on each floor from the top: `Cave033`, of two floors, has `[2, 1]` and `[0, 1]`. Empty for stages. | A cave: each floor's counts of treasures, and of castaways and leaflings, from its placement list. |
| `Rule` | `Normal` for story caves (and `Aisle` for two), `Poko` for challenges, `WaiwaiSeijin` for battles. | `Normal`, `Poko` or `WaiwaiSeijin`. |
| `IsDarkness` | True for two story caves. | The cave form's **Dark**. |
| `Difiiculity`, `Timer`, `RecommendPikmin` | A stage's difficulty and time in seconds, in the row named after its level; 0 for caves. `RecommendPikmin` is 0 in every row. | A stage's difficulty, the level's clock and the form's recommended Pikmin. 0 for a cave. |
| `CaveImageId`, `TextureIndex` | Which of the game's picture sheets, and which picture on it, the screen shows. | `None` and 0: a cave's or stage's pictures come from its manifest entry's `pictures`. |
| `FixedNum` | -1 in every row. | -1 for a cave; a number of its own for a stage (`P4DandoriStageFixedNum`). |
| `bUnlock` | True for the caves the story has opened. | True. |
| `ActiveLogBook`, `ContentsName`, `LabelName` | Olimar's log entry for a story cave (`OrimarMemo`, `OrimarMemo_Cave033`). | Off and empty: a new cave has no entry in the log. |
| `SpawnPikminColor` | A mask of `EPikminColor` bits, set for 8 story caves. It mostly matches the types found there, but not always (`Cave010` has four types to two found). What reads it is not found. | 0, as 22 of the 30 story caves have it. |
| `HeroFeaturePikminColor` | Types for the areas' rows in Olimar's tale. Empty for caves and stages. | Empty. |
| `bFixedMap`, `SceneNpcInfoKey`, `VPPRAsset` | False, `None` and empty in every cave and stage row. | The same. |

Test status: `cave_info_test.cpp` is a host test. The rows Kadan writes have not been read by the game yet.
