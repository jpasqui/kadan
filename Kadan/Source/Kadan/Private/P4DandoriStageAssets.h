#pragma once
#include "CoreMinimal.h"
#include "P4DandoriStage.h"
#include "P4GeneratedScene.h"

class UDataTable;

// The game assets a Dandori stage needs and the creator never makes: its parent and floor scenes, the floor's
// placement counts, the starting Pikmin table and, for a hub stage, its menu table. They exist only in memory,
// at the paths the plan names, until export cooks them, and are released when this object goes.
// core/dandori_stage.md says what each holds.
class KADAN_API FP4DandoriStageAssets
{
public:
    // CountsVersion is the format version of the game's placement counts assets. Menu is the game's
    // DT_UICaveInfo, from which a hub stage's menu row is copied; a title battle needs none.
    bool Create(const UP4DandoriStage* Form, const FP4DandoriStagePlan& Plan, uint64 CountsVersion,
        UDataTable* Menu, FString& Error);
    void Release() { Generated.Release(); }

    // The generated objects, in the order: parent scene, floor, counts, starting Pikmin, menu (hub stages).
    TArray<UObject*> Objects() const { return Generated.Objects(); }
    // The packages of the generated objects, the ones export cooks.
    TArray<FString> Packages() const { return Generated.Packages(); }

private:
    FP4GeneratedPackages Generated;
};

// The menu row's FixedNum for a stage key: the same for a key on every export, and kept apart from the game's
// stages, which use -1 or their cave number.
KADAN_API int32 P4DandoriStageFixedNum(const FString& Key);
// The game's path of the stock scene a stage's parent names.
KADAN_API FString P4DandoriStockParentPath(EP4DandoriMenu Menu);
// Writes a PresetPikminDataTable row with both players' Pikmin, every one of the ten colors a key. A Dandori stage
// uses camp -1 and no night points.
KADAN_API bool P4WriteStartingPikmin(UDataTable* Table, const FString& Row, const FP4StagePikmin& First,
    const FP4StagePikmin& Second, int32 Camp, int32 Points, FString& Error);
