#pragma once
#include "CoreMinimal.h"
#include "P4NewArea.h"
#include "P4GeneratedScene.h"

// The game assets each build of a new area needs and the creator never makes: its scene, inheriting the game's
// SD_Area and opening the build's level by a fixed selection, and the scene's placement counts. They exist only in
// memory until export cooks them. docs/internals/game-levels.md says what the game's own area scenes hold.
class KADAN_API FP4NewAreaAssets
{
public:
    bool Create(const FP4NewAreaPlan& Plan, uint64 CountsVersion, FString& Error);
    void Release() { Generated.Release(); }
    // Per build in plan order: its scene, its counts, then its own list of placement lists.
    TArray<UObject*> Objects() const { return Generated.Objects(); }
    TArray<FString> Packages() const { return Generated.Packages(); }

private:
    FP4GeneratedPackages Generated;
};
