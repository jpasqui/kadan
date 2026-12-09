#pragma once
#include "CoreMinimal.h"

class AActor;
class ALandscapeProxy;
class UStaticMesh;
class UStaticMeshComponent;

// This engine mesh is in the game's asset registry and has simple box collision.
inline constexpr TCHAR P4TerrainCubePath[] = TEXT("/Engine/BasicShapes/Cube.Cube");
// The game's terrain tag for soil, which New level's starter floor has.
inline constexpr uint32 P4SoilGroundTag = 0x80400022u;

struct KADAN_API FP4GroundType
{
    FString Name;
    uint32 Tag = 0;
};

// Choices come from actual imported game collision components and their mesh material slots.
KADAN_API TArray<FP4GroundType> P4ImportedGroundTypes();
KADAN_API bool P4ReadGroundTags(UStaticMeshComponent* Component, TArray<uint32>& Out);
// Added scenery keeps the game's native collision component and one terrain tag per material slot.
// Game actors already present in an original level are left to the supported map-change routes.
KADAN_API bool P4SetCreatorGroundType(AActor* Actor, const FP4GroundType& Type, FString& Error);

// Native per-slot collision tag, collision profile, separate collision mesh, visual dither, and landscape APIs.
KADAN_API UClass* P4StaticCollisionComponentClass();
KADAN_API bool P4IsStaticCollisionComponent(const UStaticMeshComponent* Component);
KADAN_API bool P4AutoDetectMeshSlotTags(UStaticMesh* Mesh, TArray<uint32>& OutTags, int32& OutMatchedCount);
KADAN_API bool P4SetComponentCollisionTags(
    UStaticMeshComponent* Component, const TArray<uint32>& SlotTags, FName CollisionProfile, FString& Error);
KADAN_API bool P4SetComponentCollisionMesh(
    UStaticMeshComponent* Component, UStaticMesh* CollisionMesh, FString& Error);
KADAN_API bool P4AttachCreatorCollisionComponent(AActor* Actor, UStaticMesh* CollisionMesh, FName CollisionProfile,
    const TArray<uint32>& SlotTags, UStaticMeshComponent*& OutComponent, FString& Error);
KADAN_API bool P4RemoveCreatorCollisionComponent(UStaticMeshComponent* Component, FString& Error);
KADAN_API bool P4SetCreatorVisualDither(UStaticMeshComponent* VisualComponent, bool bEnableDither, FString& Error);
KADAN_API bool P4ReadLandscapeTags(ALandscapeProxy* Landscape, TArray<uint32>& OutTags);
KADAN_API bool P4SetLandscapeTags(ALandscapeProxy* Landscape, const TArray<uint32>& Tags, FString& Error);
