#pragma once
#include "CoreMinimal.h"
#include "P4NativeConstructionPreview.h"
#include "UObject/StrongObjectPtr.h"
class AActor;
class UActorComponent;
class USceneComponent;
class UStaticMeshComponent;
class UWorld;
// A gate's wall as the game builds it when the gate begins play (core/gate_wall.h): the pieces its length option
// (AddWallNum) adds, and the far side, pillars, boxes and collisions moved and stretched to that length. The
// stand-in gate class runs none of the game's code, so the editor shows a gate as its level was saved, or as its
// class has it. The preview adds the pieces as transient components that no save holds, and moves the map's own
// components with the map's values kept: a save or an export (FP4SuspendNativePreviews) sees the map as it is.
// The editor's navigation sees the moved collisions and boxes. A gate is drawn again when its options change, when
// it is moved or placed, and after an undo.

// Every gate of the world; how many are drawn.
KADAN_API int32 P4ApplyGateWallPreviews(UWorld* World);
// One gate; false when it is not a gate whose class adds walls (bAddWall), or while previews are suspended.
KADAN_API bool P4ApplyGateWallPreview(AActor* Gate);
// The pieces the preview gave the gate, in the order the game adds them.
KADAN_API TArray<UStaticMeshComponent*> P4GateWallPreviewPieces(AActor* Gate);
// Whether the actor's native class is the game's gate (VarGateBaseActor) or one of its kind.
KADAN_API bool P4IsGateWall(const AActor* Actor);
KADAN_API void P4StartGateWallPreviews();
KADAN_API void P4StopGateWallPreviews();

// While one is alive, the gates saved in the world's own level are as the game's wall build leaves them (gate_wall.h),
// for a cook of the level. The game builds no wall for a gate that no placement list made, so its own levels hold the
// built pieces with the far side, the pillars and the boxes in place, and a cooked level has to as well. What the
// gate's AI does is left to the game, which does it for every gate and adds to where it finds the physics component.
// A gate's saved pieces stay when they are the ones its length builds. The level is as it was afterwards, without
// unsaved changes of this. Make one after FP4LeaveOutOfSave, whose actors it leaves alone.
class KADAN_API FP4CookGateWalls
{
public:
    explicit FP4CookGateWalls(UWorld* World);
    ~FP4CookGateWalls();
    FP4CookGateWalls(const FP4CookGateWalls&) = delete;
    FP4CookGateWalls& operator=(const FP4CookGateWalls&) = delete;

private:
    struct FPart
    {
        TWeakObjectPtr<USceneComponent> Part;
        FVector Location, Extent;
    };
    struct FBuilt
    {
        TWeakObjectPtr<AActor> Gate;
        TArray<FPart> Parts;
        TArray<TWeakObjectPtr<UStaticMeshComponent>> Pieces;
        // The saved pieces left out, what was marked transient for it, and the gate's own list of components.
        TArray<TStrongObjectPtr<USceneComponent>> LeftOut;
        TArray<TWeakObjectPtr<UObject>> Marked;
        TArray<TWeakObjectPtr<UActorComponent>> Created;
        bool bPieces = false;
    };
    // The values written are the level's own, not a preview's.
    FP4SuspendNativePreviews Previews;
    TArray<FBuilt> Gates;
};
