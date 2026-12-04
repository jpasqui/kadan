#pragma once
#include "CoreMinimal.h"
#include "P4KadanImport.h"
#include "P4MapKitCore/material_not_drawn.h"

class AActor;
class FP4ExportGameInventory;
class FP4KadanContainerIndex;
class UBlueprint;
class UMaterialInterface;
class UStaticMeshComponent;
class UWorld;

// Finds the creator's static meshes the game will not draw whole: those with a LOD that has a material whose draw
// order is GroundSoft beside one whose order is not (core/material_not_drawn.h; docs/internals/materials.md says how
// that is known). They ship as they are, and the creator is told. A component counts where it is set: one that keeps
// its template's mesh and materials is checked in the Blueprint that sets them, or not at all when that is one of the
// game's.
class KADAN_API FP4MaterialNotDrawn
{
public:
    // The editor's check reads only what the project holds: each master's C4 settings. It says nothing of a LOD with a
    // master it holds no settings for, which export reads.
    FP4MaterialNotDrawn();
    // Export's check reads each material of the game's that the mod does not ship from the game's own cooked
    // package, and says so of one it cannot read. The mod's own materials are read as Kadan cooks them.
    FP4MaterialNotDrawn(const FP4KadanImportSettings& Containers, const FP4ExportGameInventory& Inventory);
    ~FP4MaterialNotDrawn();

    // One sentence for each static mesh component of a level's actors, an actor or a Blueprint that has such a LOD.
    // Name starts each sentence; leave it empty where the asset is named already.
    void LevelIssues(UWorld* World, const FString& Name, TArray<FString>& Out);
    void ActorIssues(AActor* Actor, const FString& Name, TArray<FString>& Out);
    void BlueprintIssues(UBlueprint* Blueprint, const FString& Name, TArray<FString>& Out);

    // The draw order of one material, as this check decides it. No material draws with the engine's default one.
    P4MapKit::MaterialNotDrawn::FResult Decide(UMaterialInterface* Material);
    // The first of the sentences, and how many more there are. Empty when there are none.
    static FString Summary(TArray<FString> Issues);
    // What the list of what ships says on the row of a creator's level or Blueprint, from the project's copies
    // alone: the summary of its sentences, or empty.
    static FString ReviewNote(UObject* Asset);

private:
    void ObjectsIssues(UObject* Root, const FString& Name, bool Templates, TArray<FString>& Out);
    void ComponentIssues(
        UStaticMeshComponent* Component, const FString& Name, const FString& Actor, TArray<FString>& Out);
    P4MapKit::MaterialNotDrawn::FResult DecidePackage(const FString& Key);
    bool ReadLink(const FString& Key, P4MapKit::MaterialNotDrawn::FLink& Out, FString& Why);
    bool ReadCooked(const FString& Package, P4MapKit::MaterialNotDrawn::FLink& Out, FString& Why);
    bool IsGameLink(const FString& Package);
    FString PlainFor(const FString& Material);

    TOptional<FP4KadanImportSettings> Containers;
    const FP4ExportGameInventory* Inventory = nullptr;
    TUniquePtr<FP4KadanContainerIndex> Index;
    FString IndexError;
    // Materials by their key: an asset's package, or the object path of a material inside another asset.
    TMap<FString, UMaterialInterface*> Known;
    TMap<FString, P4MapKit::MaterialNotDrawn::FResult> Decided;
    TMap<FString, TPair<P4MapKit::MaterialNotDrawn::FLink, FString>> Cooked;
    TMap<FString, bool> GameLinks;
};
