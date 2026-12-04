#pragma once
#include "CoreMinimal.h"
#include "P4DandoriStage.h"
#include "P4GeneratedScene.h"
#include "GameFramework/Actor.h"
#include "UObject/UnrealType.h"

class UDataTable;

// The game assets a Dandori stage needs and the creator never makes: its parent and floor scenes, the floor's
// placement counts, the level's own list of placement lists, the starting Pikmin table and, for a hub stage, its
// menu table. They exist only in memory, at the paths the plan names, until export cooks them, and are released
// when this object goes. docs/internals/game-levels.md says why.
class KADAN_API FP4DandoriStageAssets
{
public:
    // CountsVersion is the format version of the game's placement counts assets. A hub stage's menu row is written
    // whole from the form (core/cave_info.h); a title battle has none.
    bool Create(const UP4DandoriStage* Form, const FP4DandoriStagePlan& Plan, uint64 CountsVersion, FString& Error);
    void Release()
    {
        Generated.Release();
        FloorCounts = nullptr;
        Medals = nullptr;
        Rule.Reset();
    }

    // The generated objects, in the order: parent scene, floor, counts, list of placement lists, starting Pikmin,
    // menu (hub stages), medals (a challenge with medal scores).
    TArray<UObject*> Objects() const { return Generated.Objects(); }
    // The floor's placement counts, which export fills from the level's placement list.
    UObject* CountsAsset() const { return FloorCounts; }
    // A challenge with medal scores: its medal table, and the level's game rule, which export points at the table
    // while it cooks the level. Null otherwise.
    UDataTable* MedalTable() const { return Medals; }
    AActor* GameRule() const { return Rule.Get(); }
    // The packages of the generated objects, the ones export cooks.
    TArray<FString> Packages() const { return Generated.Packages(); }

private:
    FP4GeneratedPackages Generated;
    UObject* FloorCounts = nullptr;
    UDataTable* Medals = nullptr;
    TWeakObjectPtr<AActor> Rule;
};

// The game rule of a stage's level: the first actor of the game's CarrotGameRule in the level or its sublevels, or
// null. It holds the stage's clock and the medal table the game reads.
KADAN_API AActor* P4DandoriStageGameRule(const FString& World, const TArray<FString>& Sublevels);
// The menu's time in seconds from a game rule's clock, or -1 when it has none (core/dandori_stage.h, MenuSeconds).
KADAN_API int32 P4DandoriStageMenuSeconds(const AActor* Rule);
// The game rule's field that names the medal table (CarrotGameRule.CaveOtakaraCollectRankTable), or null.
KADAN_API FObjectPropertyBase* P4GameRuleMedalField(const AActor* Rule);

// Points a game rule at a medal table while it lives, and back to what it named after, so a save made inside the
// scope writes the table and the creator's level keeps its own. Nothing happens for a null rule or table.
class KADAN_API FP4PointRuleAtMedals
{
public:
    FP4PointRuleAtMedals(AActor* InRule, UObject* Table)
    {
        Field = Table ? P4GameRuleMedalField(InRule) : nullptr;
        if (!Field)
            return;
        Rule = InRule;
        void* Value = Field->ContainerPtrToValuePtr<void>(InRule);
        Before = Field->GetObjectPropertyValue(Value);
        Field->SetObjectPropertyValue(Value, Table);
    }
    ~FP4PointRuleAtMedals()
    {
        if (Field && Rule.IsValid())
            Field->SetObjectPropertyValue(Field->ContainerPtrToValuePtr<void>(Rule.Get()), Before);
    }
    FP4PointRuleAtMedals(const FP4PointRuleAtMedals&) = delete;
    FP4PointRuleAtMedals& operator=(const FP4PointRuleAtMedals&) = delete;

private:
    FObjectPropertyBase* Field = nullptr;
    TWeakObjectPtr<AActor> Rule;
    UObject* Before = nullptr;
};

// The Pikmin types of a list, one bit each in the game's order (core/cave_info.h).
KADAN_API uint32 P4AreaPikminMask(const TArray<EP4AreaPikmin>& Types);
// Writes a UICaveInfoTable row given as UE's data table JSON (core/cave_info.h, Row) into a table of the mod's own.
KADAN_API bool P4WriteCaveInfoRow(UDataTable* Table, const FString& Json, FString& Error);
// The menu row's FixedNum for a stage key: the same for a key on every export, and kept apart from the game's
// stages, which use -1 or their cave number.
KADAN_API int32 P4DandoriStageFixedNum(const FString& Key);
// The game's path of the stock scene a stage's parent names.
KADAN_API FString P4DandoriStockParentPath(EP4DandoriMenu Menu);
// Writes a PresetPikminDataTable row with both players' Pikmin, every one of the ten colors a key. A Dandori stage
// uses camp -1 and no night points.
KADAN_API bool P4WriteStartingPikmin(UDataTable* Table, const FString& Row, const FP4StagePikmin& First,
    const FP4StagePikmin& Second, int32 Camp, int32 Points, FString& Error);
// The same for several rows, which become all the table's rows. An area's nights name their base and give points.
struct KADAN_API FP4StartingPikminRow
{
    FString Row;
    FP4StagePikmin First, Second;
    int32 Camp;
    int32 Points;
};
KADAN_API bool P4WriteStartingPikminRows(UDataTable* Table, const TArray<FP4StartingPikminRow>& Rows, FString& Error);
