#pragma once
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Factories/Factory.h"
#include "P4StartingPikmin.h"
#include "P4NewArea.generated.h"

class UTexture2D;
class UWorld;
struct FP4ModDescriptor;

UENUM()
enum class EP4AreaPikmin : uint8
{
    Red,
    Blue,
    Yellow,
    Rock,
    Winged,
    Purple,
    White,
    Ice,
};

// One of an area's Night Expeditions. It starts at the area's first base.
USTRUCT()
struct KADAN_API FP4AreaNight
{
    GENERATED_BODY()
    FP4AreaNight()
    {
        StartingPikmin.Red = 0;
        StartingPikmin.Glow = 10;
    }
    UPROPERTY(EditAnywhere, Category = "Night", meta = (ToolTip = "The Pikmin the player starts the night with."))
    FP4StagePikmin StartingPikmin;
    UPROPERTY(EditAnywhere, Category = "Night",
        meta = (ToolTip = "The difficulty the Night Expedition list shows.", ClampMin = "0", ClampMax = "5"))
    int32 Difficulty = 1;
    UPROPERTY(EditAnywhere, Category = "Night",
        meta = (ToolTip = "The most points the night can give. The game's own nights give 250 or 500, and its story quests add up the points of every unlocked night.",
            ClampMin = "1", ClampMax = "1000000"))
    int32 MaxPoints = 250;
};

// A creator's new area for the story. The creator builds a level for each free area the map is built for (5, 7,
// 8, 9), places its ground, first base and objects, and fills in this form. Export makes each build's scene and
// placement counts and declares the area under "new_maps" in mod.json. This asset itself is never cooked.
UCLASS(BlueprintType, meta = (DisplayName = "New area"))
class KADAN_API UP4NewArea : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category = "Area",
        meta = (ToolTip = "A short lowercase ID for the area, unique in this mod, such as course. Other mods and story.travel name the area by your mod's ID and this one."))
    FString ShortName;
    UPROPERTY(EditAnywhere, Category = "Area", meta = (ToolTip = "The name the area list and travel screens show."))
    FString DisplayName;
    UPROPERTY(EditAnywhere, Category = "Area",
        meta = (ToolTip = "The area's level, named for one number the game has no area of: Area005_P, Area007_P, Area008_P, Area009_P, or Area013_P to Area031_P. Name each sublevel so it contains the area's name, such as Area005_Ground. When another area has the number, Tsuchi gives yours another one as the game loads it."))
    TSoftObjectPtr<UWorld> Level;

    UPROPERTY(EditAnywhere, Category = "Pictures", meta = (ToolTip = "The area's picture in the area list."))
    TSoftObjectPtr<UTexture2D> Preview;
    UPROPERTY(EditAnywhere, Category = "Pictures", meta = (ToolTip = "The radar's picture of the area, seen from above."))
    TSoftObjectPtr<UTexture2D> Radar;
    UPROPERTY(EditAnywhere, Category = "Pictures",
        meta = (ToolTip = "The width of the world the radar shows, in centimeters. Leave it at 0 for 12000.", ClampMin = "0"))
    float RadarSize = 0.f;
    UPROPERTY(EditAnywhere, Category = "Pictures", meta = (ToolTip = "Set where the radar's picture sits and how it turns."))
    bool bPlaceRadar = false;
    UPROPERTY(EditAnywhere, Category = "Pictures", meta = (EditCondition = "bPlaceRadar"))
    FVector2D RadarOffset = FVector2D::ZeroVector;
    UPROPERTY(EditAnywhere, Category = "Pictures", meta = (EditCondition = "bPlaceRadar", ClampMin = "-360", ClampMax = "360"))
    float RadarAngle = -90.f;
    UPROPERTY(EditAnywhere, Category = "Pictures", meta = (EditCondition = "bPlaceRadar", ClampMin = "0.01", ClampMax = "100"))
    float RadarScale = 3.75f;

    UPROPERTY(EditAnywhere, Category = "Area list", meta = (ToolTip = "The Pikmin icons the area list shows."))
    TArray<EP4AreaPikmin> Pikmin;
    UPROPERTY(EditAnywhere, Category = "Area list",
        meta = (ToolTip = "The treasures the area list counts. Leave it at -1 to leave it out.", ClampMin = "-1", ClampMax = "10000"))
    int32 Treasures = -1;
    UPROPERTY(EditAnywhere, Category = "Area list", meta = (ClampMin = "-1", ClampMax = "10000"))
    int32 Castaways = -1;
    UPROPERTY(EditAnywhere, Category = "Area list", meta = (ClampMin = "-1", ClampMax = "10000"))
    int32 Flarlic = -1;

    UPROPERTY(EditAnywhere, Category = "Area list",
        meta = (MultiLine = "true",
            ToolTip = "Collin's line beside the area in the Explore list before the player's first visit, up to 600 characters. Kadan breaks it into lines of about 45 characters, as the game's own are. Leave it empty for none."))
    FString Message;

    UPROPERTY(EditAnywhere, Category = "Story", meta = (ToolTip = "Offer the area in daytime Explore and story.travel."))
    bool bExplore = true;
    UPROPERTY(EditAnywhere, Category = "Story", meta = (ToolTip = "Offer the area in Olimar's Shipwreck Tale."))
    bool bOlimar = false;
    UPROPERTY(EditAnywhere, Category = "Story",
        meta = (ToolTip = "The game's quest that opens the area when it ends. The game's second area opens after Main_02_Kira_Child_01."))
    FName OpensAfter = TEXT("Main_02_Kira_Child_01");
    UPROPERTY(EditAnywhere, Category = "Story",
        meta = (DisplayName = "Unlocked from the start",
            ToolTip = "Open the area's first base from the start, so the area is listed at once without waiting for the quest above. A save that already has the area keeps its state."))
    bool bUnlocked = false;

    UPROPERTY(EditAnywhere, Category = "Night Expeditions",
        meta = (ToolTip = "The area's one to three Night Expeditions, in order. They start at the area's first base. Put Lumiknolls and the night's other objects in a sublevel with _Night in its name, such as Area005_Objects_Night. Objects in a _Day sublevel are there by day only, and all others by day and night."))
    TArray<FP4AreaNight> Nights;
    UPROPERTY(EditAnywhere, Category = "Night Expeditions",
        meta = (ToolTip = "The first base's name in the Night Expedition list, up to 160 characters. Leave it empty for the area's name."))
    FString CampName;
    UPROPERTY(EditAnywhere, Category = "Night Expeditions",
        meta = (MultiLine = "true",
            ToolTip = "Line shown beside the area in Night Expeditions, up to 600 characters. Wrapped at 45 characters. Leave empty for none."))
    FString NightMessage;
};

UCLASS(HideCategories = Object, CollapseCategories)
class KADAN_API UP4NewAreaFactory : public UFactory
{
    GENERATED_BODY()
public:
    UP4NewAreaFactory();
    virtual UObject* FactoryCreateNew(UClass* Class, UObject* Parent, FName Name, EObjectFlags Flags, UObject* Context,
        FFeedbackContext* Warn) override;
    virtual bool ShouldShowInNewMenu() const override { return true; }
    virtual FText GetDisplayName() const override;
    virtual uint32 GetMenuCategories() const override;
};

// One build of an area: the creator's level for one free area, its sublevels, and what export makes for it.
struct KADAN_API FP4NewAreaBuild
{
    int32 Area = 0;
    FString Token; // Area005
    FString World;
    TArray<FString> Sublevels;
    FString ScenePackage, Scene, CountsPackage, Counts;
    // The level's own list of placement lists (APL_Area005_P), which its cooked World Settings name. It holds none:
    // the game makes a map's placed objects only when its settings name such a list (docs/internals/game-levels.md).
    FString ListsPackage;
    FString NightsPackage; // the table of the area's nights, or empty
};

// A quest row that opens the area: its ID and its override, JSON, under the game's DT_QuestEtc in "tables".
struct KADAN_API FP4NewAreaQuest
{
    FString Row, Json;
};

struct KADAN_API FP4NewAreaPlan
{
    FString Id;
    TArray<FP4NewAreaBuild> Builds;
    FString Entry; // the area's entry under "new_maps", JSON
    TArray<FP4NewAreaQuest> Quests;
    TArray<FP4AreaNight> Nights;
    bool bOlimar = false;
};

// The object path of the game's DT_QuestEtc, the table an area's quest goes into.
KADAN_API FString P4NewAreaQuestTablePath();

// Checks the form and plans the area. Error says what the creator should change.
KADAN_API bool P4PlanNewArea(const UP4NewArea* Area, const FP4ModDescriptor& Mod, FP4NewAreaPlan& Out, FString& Error);
// The "new_maps" section of a mod's areas, checked together.
KADAN_API bool P4NewAreaSection(const TArray<const UP4NewArea*>& Areas, const FP4ModDescriptor& Mod, FString& Json,
    TArray<FP4NewAreaPlan>& Plans, FString& Error);
// Whether World is one of the mod's area levels, or a sublevel one of them streams.
KADAN_API bool P4IsNewAreaLevel(const UWorld* World, const FString& PackageRoot);
// The game's scene every area's scene inherits from.
KADAN_API FString P4NewAreaStockParentPath();
