#pragma once
#include "CoreMinimal.h"
class AActor;
class UStaticMeshComponent;
class UWorld;
// A wall Pikmin build from fragments (BuildWallFlexibleAIComponent: GWallFlexible, GWallFlexibleCave) as the game
// builds it when the wall begins play (core/build_wall.h): as many columns of pieces as its height option
// (NeedColumnNum) asks, the top on the last, its navigation box under the top, its climbing collision as tall. The
// wall's Blueprint holds one column as a template, and the stand-in AI class runs none of the game's code, so the
// editor showed one column of a wall of any height. The preview adds the other columns' pieces as transient
// components that no save holds, drawn built (in play the game shows only the pieces Pikmin have put), and moves the
// map's own components with the map's values kept: a save or an export (FP4SuspendNativePreviews) sees the map as it
// is. A wall is drawn again when its options change, when it is moved or placed, and after an undo.

// Every wall of the world; how many are drawn.
KADAN_API int32 P4ApplyBuildWallPreviews(UWorld* World);
// One wall; false when it is not a wall of columns, or while previews are suspended.
KADAN_API bool P4ApplyBuildWallPreview(AActor* Wall);
// The pieces the preview gave the wall, column by column from the second.
KADAN_API TArray<UStaticMeshComponent*> P4BuildWallPreviewPieces(AActor* Wall);
// Whether the actor has the game's wall build AI (BuildWallFlexibleAIComponent) or one of its kind.
KADAN_API bool P4IsBuildWall(const AActor* Actor);
KADAN_API void P4StartBuildWallPreviews();
KADAN_API void P4StopBuildWallPreviews();
