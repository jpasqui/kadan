#pragma once
#include "CoreMinimal.h"
class AActor;
class UStaticMeshComponent;
class UWorld;
// Climbing walls and flexible bridges hold one template column each. NeedColumnNum tells the game how many
// columns to build when play starts. The editor adds transient columns, reveals completed valve tops and
// picks each material pile's mesh for its starting count. It puts a wall's two links where the game's construction
// puts them (core/build_wall.h), and a geyser's link where the game's editor saved it (core/geyser_link.h).
// Saves and exports (FP4SuspendNativePreviews) use the map's original component values.

// Draw the supported build objects and geysers in this world and return the number drawn.
KADAN_API int32 P4ApplyBuildObjectPreviews(UWorld* World);
KADAN_API bool P4ApplyBuildObjectPreview(AActor* Actor);
KADAN_API TArray<UStaticMeshComponent*> P4BuildObjectPreviewPieces(AActor* Actor);
// Whether Pikmin build the actor: a geyser has a preview but is not one.
KADAN_API bool P4IsPreviewBuildObject(const AActor* Actor);
KADAN_API void P4StartBuildObjectPreviews();
KADAN_API void P4StopBuildObjectPreviews();
