#pragma once
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Factories/Factory.h"
#include "P4NewArea.h"
#include "P4NewCave.generated.h"

class AActor;
class UTexture2D;
class UWorld;
struct FP4ModDescriptor;

UCLASS(BlueprintType, meta = (DisplayName = "New cave",
    ToolTip = "Settings for a custom story cave (floors, overworld entrance, and cave screen info)."))
class KADAN_API UP4NewCave : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category = "Cave",
        meta = (ToolTip = "A short lowercase ID for the cave, unique in this mod, such as hollow."))
    FString ShortName;
    UPROPERTY(EditAnywhere, Category = "Cave", meta = (ToolTip = "The cave's name, as the cave screen and the results show it."))
    FString DisplayName;
    UPROPERTY(EditAnywhere, Category = "Cave",
        meta = (ToolTip = "The cave's floors from the top down, one to sixteen, each a level of this mod's own. Export points any unset GDownPortal on each floor (except the last) at the next floor."))
    TArray<TSoftObjectPtr<UWorld>> Floors;
    UPROPERTY(EditAnywhere, Category = "Cave",
        meta = (NoCreate = "true",
            ToolTip = "Optional custom area (created via New Level) whose story record holds this cave (up to 7 caves per area). Leave empty to keep its record in the Rescue Command Post."))
    TSoftObjectPtr<UP4NewArea> Area;

    UPROPERTY(EditAnywhere, Category = "Cave screen",
        meta = (DisplayName = "Pikmin shown",
            ToolTip = "The Pikmin types the cave screen shows for the cave, as the game's own caves show the types that suit them."))
    TArray<EP4AreaPikmin> PikminShown;
    UPROPERTY(EditAnywhere, Category = "Cave screen",
        meta = (DisplayName = "Pikmin found here", ToolTip = "The Pikmin types the cave screen marks as found in the cave."))
    TArray<EP4AreaPikmin> PikminFound;
    UPROPERTY(EditAnywhere, Category = "Cave screen", meta = (DisplayName = "Dark", ToolTip = "The cave screen shows the cave as dark."))
    bool bDark = false;
    UPROPERTY(EditAnywhere, Category = "Cave screen",
        meta = (ToolTip = "One to three pictures of this mod's own for the top of the cave's screen. With fewer than three they repeat."))
    TArray<TSoftObjectPtr<UTexture2D>> Pictures;
};

UCLASS(HideCategories = Object, CollapseCategories)
class KADAN_API UP4NewCaveFactory : public UFactory
{
    GENERATED_BODY()
public:
    UP4NewCaveFactory();
    virtual UObject* FactoryCreateNew(UClass* Class, UObject* Parent, FName Name, EObjectFlags Flags, UObject* Context,
        FFeedbackContext* Warn) override;
    virtual bool ShouldShowInNewMenu() const override { return true; }
    virtual FText GetDisplayName() const override;
    virtual uint32 GetMenuCategories() const override;
};

// One floor of a cave: the creator's level, its sublevels, and what export makes for it.
struct KADAN_API FP4NewCaveFloor
{
    FString World;
    TArray<FString> Sublevels;
    FString Key; // what an entrance's or a hole's ToLevelName names: <cave key>_F00
    FString ScenePackage, CountsPackage, ListFolder;
    FString ListsPackage; // the floor's own list of placement lists, empty, which its cooked World Settings name
};

struct KADAN_API FP4NewCavePlan
{
    FString Id, Key;
    FString ScenePackage;
    TArray<FP4NewCaveFloor> Floors;
    FString MenuPackage, MenuRow;
    // The cave screen's settings (core/cave_info.h): the types shown and found, one bit each, and darkness.
    uint32 Shown = 0, Found = 0;
    bool bDark = false;
    FString Entry; // the cave's entry under "new_caves", JSON
};

// The plan for one cave: the names of what export makes and the cave's manifest entry. False, with a reason that
// says what to change.
KADAN_API bool P4PlanNewCave(const UP4NewCave* Cave, const FP4ModDescriptor& Mod, FP4NewCavePlan& Out, FString& Error);
// The "new_caves" section of the mod's caves, JSON, with each cave's plan.
KADAN_API bool P4NewCaveSection(const TArray<const UP4NewCave*>& Caves, const FP4ModDescriptor& Mod, FString& Json,
    TArray<FP4NewCavePlan>& Plans, FString& Error);
// Whether a level is a floor of one of the mod's caves, or one of a floor's sublevels.
KADAN_API bool P4IsNewCaveLevel(const UWorld* World, const FString& PackageRoot);
// The game's path of the scene a cave's parent scene inherits from (SD_Cave).
KADAN_API FString P4NewCaveStockParentPath();
