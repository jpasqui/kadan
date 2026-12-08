#pragma once
#include "CoreMinimal.h"
#include "P4NewCave.h"
#include "P4GeneratedScene.h"
#include "GameFramework/Actor.h"
#include "UObject/UnrealType.h"

class UDataTable;

// The game assets a new cave needs and the creator never makes: its parent scene (the game's SD_Cave its parent), a
// scene and placement counts for each floor, and its cave screen entry, a DT_UICaveInfo row of its own under the
// cave's key, written whole from the form. They exist only in memory until export cooks them.
// docs/internals/game-levels.md says why.
class KADAN_API FP4NewCaveAssets
{
public:
    bool Create(const FP4NewCavePlan& Plan, uint64 CountsVersion, FString& Error);
    // The cave's screen entry, written whole once its floors are counted: the treasures and castaways on each floor
    // from the top, beside the form's settings.
    bool WriteScreenEntry(
        const FP4NewCavePlan& Plan, const TArray<int32>& Treasures, const TArray<int32>& Castaways, FString& Error);
    void Release()
    {
        Generated.Release();
        FloorCounts.Reset();
        Menu = nullptr;
    }
    // The parent scene, then each floor's scene and counts, then the menu table.
    TArray<UObject*> Objects() const { return Generated.Objects(); }
    TArray<FString> Packages() const { return Generated.Packages(); }
    // A floor's placement counts, by the floor's place from the top.
    UObject* Counts(int32 Floor) const { return FloorCounts.IsValidIndex(Floor) ? FloorCounts[Floor] : nullptr; }

private:
    FP4GeneratedPackages Generated;
    TArray<UObject*> FloorCounts;
    UDataTable* Menu = nullptr;
};

// The component of an actor that leads elsewhere when the player goes through it (an entrance's or a hole's
// PortalTrigger): the first with a ToLevelName, or null.
KADAN_API UActorComponent* P4PortalTrigger(AActor* Actor);
// Whether the actor is a hole down to a cave's next floor: its PortalTrigger's PortalType is DownPortal (4), as a
// GDownPortal's is.
KADAN_API bool P4IsDownPortal(AActor* Actor);

// Points portals at a floor's key while it lives, and back to what they named after, so the placement lists and cooked
// levels export makes name the floors and the creator's levels keep their own. An entrance names a cave's first floor
// and a hole the next floor, by its key without SD_ (Cave_<mod>_<id>_F01).
class KADAN_API FP4PointPortals
{
public:
    FP4PointPortals() = default;
    FP4PointPortals(const FP4PointPortals&) = delete;
    FP4PointPortals& operator=(const FP4PointPortals&) = delete;
    ~FP4PointPortals();
    // False when the actor has no PortalTrigger.
    bool Point(AActor* Actor, FName To);
    // Points the actor only when its PortalTrigger ToLevelName is currently empty (NAME_None),
    // preserving custom destinations authored by the creator (e.g. branching holes).
    bool PointIfUnset(AActor* Actor, FName To);

private:
    struct FBefore
    {
        TWeakObjectPtr<UObject> Component;
        FNameProperty* Field = nullptr;
        FName Was;
    };
    TArray<FBefore> Before;
};
