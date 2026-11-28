#pragma once
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Factories/Factory.h"
#include "P4DandoriStage.generated.h"

class UTexture2D;
class UWorld;
struct FP4ModDescriptor;

UENUM()
enum class EP4DandoriMenu : uint8
{
    Challenge UMETA(DisplayName = "Jin's Dandori Challenge"),
    HubBattle UMETA(DisplayName = "Corgwin's Dandori Battle"),
    TitleBattle UMETA(DisplayName = "Title screen Dandori Battle"),
};

UENUM()
enum class EP4PikminBloom : uint8
{
    Leaf,
    Bud,
    Flower,
};

// How many Pikmin of each color a player starts the stage with.
USTRUCT()
struct KADAN_API FP4StagePikmin
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 Red = 10;
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 Blue = 0;
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 Yellow = 0;
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 Rock = 0;
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 Winged = 0;
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 Purple = 0;
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 White = 0;
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 Ice = 0;
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 Glow = 0;
    UPROPERTY(EditAnywhere, Category = "Pikmin") EP4PikminBloom Bloom = EP4PikminBloom::Leaf;

    int32 Total() const { return Red + Blue + Yellow + Rock + Winged + Purple + White + Ice + Glow; }
};

// A creator's Dandori stage. The creator fills in this form and builds the stage's level. Export makes the
// game's scene data, placement counts, starting Pikmin table and menu row from it, and declares the stage
// under "new_stages" in mod.json. This asset itself is never cooked.
UCLASS(BlueprintType, meta = (DisplayName = "Dandori stage"))
class KADAN_API UP4DandoriStage : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category = "Stage", meta = (ToolTip = "The menu the stage joins."))
    EP4DandoriMenu Menu = EP4DandoriMenu::Challenge;
    UPROPERTY(EditAnywhere, Category = "Stage",
        meta = (ToolTip = "A short lowercase ID for the stage, unique in this mod, such as riverbank."))
    FString ShortName;
    UPROPERTY(EditAnywhere, Category = "Stage", meta = (ToolTip = "The name the menu shows."))
    FString DisplayName;
    UPROPERTY(EditAnywhere, Category = "Stage",
        meta = (ToolTip = "The stage's persistent level, named with _P at the end. Name each of its sublevels so it contains the level's name without _P."))
    TSoftObjectPtr<UWorld> Level;
    UPROPERTY(EditAnywhere, Category = "Stage",
        meta = (ToolTip = "The game's stage whose menu entry this one starts from, such as CaveSP003 for a challenge. Its picture, rule icon and the menu settings you leave unchanged are copied. Import that stage's map to copy its game rule and start points into your level."))
    FName From;

    UPROPERTY(EditAnywhere, Category = "Starting Pikmin", meta = (ToolTip = "The Pikmin the player starts with."))
    FP4StagePikmin StartingPikmin;
    UPROPERTY(EditAnywhere, Category = "Starting Pikmin",
        meta = (EditCondition = "Menu != EP4DandoriMenu::Challenge",
            ToolTip = "Give the second player other Pikmin. Otherwise both players start with the same."))
    bool bOpponentDiffers = false;
    UPROPERTY(EditAnywhere, Category = "Starting Pikmin",
        meta = (EditCondition = "bOpponentDiffers && Menu != EP4DandoriMenu::Challenge"))
    FP4StagePikmin OpponentStartingPikmin;

    UPROPERTY(EditAnywhere, Category = "Menu",
        meta = (ToolTip = "The number of Pikmin the menu recommends. Leave it at 0 to keep the stage you start from.", ClampMin = "0", ClampMax = "100",
            EditCondition = "Menu == EP4DandoriMenu::Challenge"))
    int32 RecommendedPikmin = 0;
    UPROPERTY(EditAnywhere, Category = "Menu",
        meta = (ToolTip = "The difficulty the menu shows, from 1 to 5. The menu's time is the clock of your level's game rule.",
            ClampMin = "1", ClampMax = "5", EditCondition = "Menu != EP4DandoriMenu::TitleBattle"))
    int32 Difficulty = 1;
    UPROPERTY(EditAnywhere, Category = "Menu",
        meta = (DisplayName = "Unlocked from the start",
            ToolTip = "List the stage at once. Otherwise Corgwin and Jin list it once the player has won it, and a title-screen battle unlocks after the battle before it is won. A save that already has the stage keeps its state."))
    bool bUnlocked = false;
    UPROPERTY(EditAnywhere, Category = "Menu",
        meta = (MultiLine = "true", EditCondition = "Menu != EP4DandoriMenu::Challenge",
            ToolTip = "The text under the battle's name in Corgwin's or the title screen's list, up to 600 characters. Jin's list shows none. Leave it empty for none."))
    FString Description;
    UPROPERTY(EditAnywhere, Category = "Menu",
        meta = (ToolTip = "One to three pictures of this mod's own for the stage's panel. With fewer than three they repeat. Leave it empty to keep the picture of the stage you start from."))
    TArray<TSoftObjectPtr<UTexture2D>> Pictures;

    UPROPERTY(EditAnywhere, Category = "Medals",
        meta = (ToolTip = "The score that earns the bronze medal. Leave all three at 0 to give the challenge no medal scores of its own.",
            ClampMin = "0", ClampMax = "100000", EditCondition = "Menu == EP4DandoriMenu::Challenge"))
    int32 BronzeScore = 0;
    UPROPERTY(EditAnywhere, Category = "Medals",
        meta = (ToolTip = "The score that earns the silver medal, at least the bronze one's.", ClampMin = "0", ClampMax = "100000",
            EditCondition = "Menu == EP4DandoriMenu::Challenge"))
    int32 SilverScore = 0;
    UPROPERTY(EditAnywhere, Category = "Medals",
        meta = (ToolTip = "The score that earns the gold medal, at least the silver one's. The game's challenges take 120 to 300.",
            ClampMin = "0", ClampMax = "100000", EditCondition = "Menu == EP4DandoriMenu::Challenge"))
    int32 GoldScore = 0;
};

UCLASS(HideCategories = Object, CollapseCategories)
class KADAN_API UP4DandoriStageFactory : public UFactory
{
    GENERATED_BODY()
public:
    UP4DandoriStageFactory();
    virtual UObject* FactoryCreateNew(UClass* Class, UObject* Parent, FName Name, EObjectFlags Flags, UObject* Context,
        FFeedbackContext* Warn) override;
    virtual bool ShouldShowInNewMenu() const override { return true; }
    virtual FText GetDisplayName() const override;
    virtual uint32 GetMenuCategories() const override;
};

// What export makes for a stage and where, from the form and the mod. Every path is a package or object path.
struct KADAN_API FP4DandoriStagePlan
{
    FString Id, Key;
    FString World;
    TArray<FString> Sublevels;
    FString ScenePackage, Scene, FloorPackage, Floor, CountsPackage, Counts;
    FString PresetPackage, Preset, PresetRow, MenuPackage, MenuTable, MenuRow;
    FString MedalsPackage, Medals, MedalsRow; // a challenge with medal scores; empty otherwise
    FString StockParent; // the game's scene the stage's parent scene inherits from
    FString Entry;       // the stage's entry under "new_stages", JSON
};

// Checks the form and plans the stage. Error says what the creator should change.
KADAN_API bool P4PlanDandoriStage(
    const UP4DandoriStage* Stage, const FP4ModDescriptor& Mod, FP4DandoriStagePlan& Out, FString& Error);
// The "new_stages" section of a mod's stages, checked together: no two share an ID or a level.
KADAN_API bool P4DandoriStageSection(const TArray<const UP4DandoriStage*>& Stages, const FP4ModDescriptor& Mod,
    FString& Json, TArray<FP4DandoriStagePlan>& Plans, FString& Error);
// Whether World is the level of one of the mod's Dandori stages, or a sublevel that level streams. Its gameplay
// objects stay in the level: Tsuchi gives placement lists only under the story's game rules.
KADAN_API bool P4IsDandoriStageLevel(const UWorld* World, const FString& PackageRoot);
