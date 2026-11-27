#if P4_MAPKIT_TESTS
#include "P4DandoriStage.h"
#include "P4DandoriStageAssets.h"
#include "P4AuthoringRows.h"
#include "P4GameNames.h"
#include "Engine/DataTable.h"
#include "UObject/StructOnScope.h"
#include "P4ModDescriptor.h"
#include "AssetRegistryModule.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

namespace
{
// A level of the stage in memory, removed again when the test ends.
struct FStageLevel
{
    UPackage* Package = nullptr;
    UWorld* World = nullptr;

    explicit FStageLevel(const FString& PackageName)
    {
        Package = CreatePackage(*PackageName);
        World = UWorld::CreateWorld(EWorldType::Editor, false, *FPackageName::GetShortName(PackageName), Package);
        if (World)
            World->SetFlags(RF_Public | RF_Standalone);
    }
    ~FStageLevel()
    {
        if (World)
            World->DestroyWorld(false);
        Package->ClearFlags(RF_Public | RF_Standalone);
        Package->SetDirtyFlag(false);
        Package->MarkPendingKill();
    }
    void Stream(const FString& Sublevel)
    {
        ULevelStreamingAlwaysLoaded* Streaming = NewObject<ULevelStreamingAlwaysLoaded>(World, NAME_None, RF_Transactional);
        Streaming->SetWorldAssetByPackageName(FName(*Sublevel));
        World->AddStreamingLevel(Streaming);
    }
};
} // namespace

// The Dandori stage form: what export would generate for a complete form, and what Review says of incomplete ones.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4DandoriStageFormTest, "P4MapKit.Kadan.DandoriStageForm",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4DandoriStageFormTest::RunTest(const FString&)
{
    FP4ModDescriptor Mod;
    Mod.Id = TEXT("test.stage");
    Mod.Name = TEXT("Stage test");
    Mod.Version = TEXT("1.0.0");
    FP4ModNames Names;
    FString Error;
    if (!TestTrue(TEXT("The mod has a content folder"), P4ModDerivedNames(Mod, Names, Error)))
        return false;
    const FString WorldName = Names.PackageRoot / TEXT("Stages/Riverbank_P");
    FStageLevel Level(WorldName);
    if (!TestNotNull(TEXT("The stage's level is created"), Level.World))
        return false;
    Level.Stream(Names.PackageRoot / TEXT("Stages/Riverbank_Player"));
    UPackage* FormPackage = CreatePackage(*(Names.PackageRoot / TEXT("Stages/DS_Riverbank")));
    UP4DandoriStage* Form = NewObject<UP4DandoriStage>(FormPackage, TEXT("DS_Riverbank"), RF_Public | RF_Standalone);
    Form->Menu = EP4DandoriMenu::Challenge;
    Form->ShortName = TEXT("riverbank");
    Form->DisplayName = TEXT("Riverbank");
    Form->Level = Level.World;
    Form->From = TEXT("CaveSP003");
    Form->Area = TEXT("Area001_P");

    FP4DandoriStagePlan Plan;
    const bool Planned = P4PlanDandoriStage(Form, Mod, Plan, Error);
    TestTrue(TEXT("A complete form plans its stage: ") + Error, Planned);
    TestEqual(TEXT("The key joins the mod's and the stage's IDs"), Plan.Key, FString(TEXT("CaveSP_test_stage_riverbank")));
    TestEqual(TEXT("The floor adds _F00 to the scene"), Plan.FloorPackage, Plan.ScenePackage + TEXT("_F00"));
    TestEqual(TEXT("A challenge's parent scene inherits from SD_Cave"), Plan.StockParent, FString(TEXT("SD_Cave")));
    TestEqual(TEXT("The plan names the level's one sublevel"), Plan.Sublevels.Num(), 1);
    TestTrue(TEXT("The entry is a challenge with a menu row and its area"),
        Plan.Entry.Contains(TEXT("\"kind\":\"challenge\"")) && Plan.Entry.Contains(TEXT("\"ui\":{")) &&
            Plan.Entry.Contains(TEXT("\"area\":\"Area001_P\"")));

    FString Json;
    TArray<FP4DandoriStagePlan> Plans;
    TestTrue(TEXT("The section declares the stage"), P4DandoriStageSection({Form}, Mod, Json, Plans, Error));
    TestTrue(TEXT("The section's key is the stage's ID"), Json.StartsWith(TEXT("{\"riverbank\":{")));
    TestFalse(TEXT("A stage counted twice is refused"), P4DandoriStageSection({Form, Form}, Mod, Json, Plans, Error));

    auto Refused = [&](const TCHAR* What, TFunction<void()> Change, TFunction<void()> Undo)
    {
        Change();
        FP4DandoriStagePlan Ignored;
        FString Why;
        const bool Accepted = P4PlanDandoriStage(Form, Mod, Ignored, Why);
        TestFalse(What, Accepted);
        TestFalse(FString(What) + TEXT(" says what to change"), Why.IsEmpty());
        Undo();
    };
    Refused(TEXT("A stage from a battle's donor is refused for a challenge"),
        [&] { Form->From = TEXT("CaveVS001"); }, [&] { Form->From = TEXT("CaveSP003"); });
    Refused(TEXT("A hub stage without an area is refused"), [&] { Form->Area.Empty(); },
        [&] { Form->Area = TEXT("Area001_P"); });
    Refused(TEXT("A stage with no donor is refused"), [&] { Form->From = NAME_None; }, [&] { Form->From = TEXT("CaveSP003"); });
    Refused(TEXT("An uppercase ID is refused"), [&] { Form->ShortName = TEXT("Riverbank"); },
        [&] { Form->ShortName = TEXT("riverbank"); });
    Refused(TEXT("A stage without a name is refused"), [&] { Form->DisplayName.Empty(); },
        [&] { Form->DisplayName = TEXT("Riverbank"); });
    Refused(TEXT("More than 100 starting Pikmin are refused"),
        [&] { Form->StartingPikmin.Red = 60; Form->StartingPikmin.Blue = 41; },
        [&] { Form->StartingPikmin = FP4StagePikmin(); });
    Refused(TEXT("A stage without a level is refused"), [&] { Form->Level.Reset(); }, [&] { Form->Level = Level.World; });
    Refused(TEXT("A sublevel whose name does not contain the level's is refused"),
        [&] { Level.Stream(Names.PackageRoot / TEXT("Stages/Lighting")); },
        [&] { Level.World->RemoveStreamingLevel(Level.World->GetStreamingLevels().Last()); });
    Form->Menu = EP4DandoriMenu::TitleBattle;
    Form->From = TEXT("CaveLVS000");
    TestTrue(TEXT("A title-screen battle plans: ") + Error, P4PlanDandoriStage(Form, Mod, Plan, Error));
    TestTrue(TEXT("A title-screen battle has no menu row"), Plan.MenuTable.IsEmpty() && !Plan.Entry.Contains(TEXT("\"ui\"")));
    TestEqual(TEXT("A title-screen battle inherits from SD_CaveLVS"), Plan.StockParent, FString(TEXT("SD_CaveLVS")));

    Form->ClearFlags(RF_Public | RF_Standalone);
    FormPackage->MarkPendingKill();
    return true;
}
// What export generates for a stage, in memory: the two scenes Tsuchi admits, the floor's counts, the starting
// Pikmin and a menu row copied from the stock stage. All of it goes again on release.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4DandoriStageAssetsTest, "P4MapKit.Kadan.DandoriStageAssets",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4DandoriStageAssetsTest::RunTest(const FString&)
{
    const FString Game = TEXT(P4_GAME_SCRIPT_PACKAGE ".");
    UClass* SceneClass = FindObject<UClass>(nullptr, *(Game + TEXT("GameSceneData")));
    UScriptStruct* MenuRow = FindObject<UScriptStruct>(nullptr, *(Game + TEXT("UICaveInfoTable")));
    UScriptStruct* PresetRow = FindObject<UScriptStruct>(nullptr, *(Game + TEXT("PresetPikminDataTable")));
    if (!SceneClass || !MenuRow || !PresetRow)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    FP4ModDescriptor Mod;
    Mod.Id = TEXT("test.stageassets");
    Mod.Name = TEXT("Stage assets test");
    Mod.Version = TEXT("1.0.0");
    FP4ModNames Names;
    FString Error;
    if (!TestTrue(TEXT("The mod has a content folder"), P4ModDerivedNames(Mod, Names, Error)))
        return false;
    FStageLevel Level(Names.PackageRoot / TEXT("Stages/Pond_P"));
    if (!TestNotNull(TEXT("The stage's level is created"), Level.World))
        return false;
    // The level's game rule, with the clock the menu shows.
    UClass* RuleClass = FindObject<UClass>(nullptr, *(Game + TEXT("CarrotGameRule")));
    AActor* Rule = RuleClass ? Level.World->SpawnActor(RuleClass) : nullptr;
    FStructProperty* Settings = RuleClass ? FindFProperty<FStructProperty>(RuleClass, TEXT("GameSettings")) : nullptr;
    FFloatProperty* Minutes = Settings ? FindFProperty<FFloatProperty>(Settings->Struct, TEXT("Minutes")) : nullptr;
    if (!TestTrue(TEXT("A game rule with a clock is placed"), Rule && Minutes))
        return false;
    Minutes->SetPropertyValue_InContainer(Settings->ContainerPtrToValuePtr<void>(Rule), 7.f);
    UPackage* FormPackage = CreatePackage(*(Names.PackageRoot / TEXT("Stages/DS_Pond")));
    UP4DandoriStage* Form = NewObject<UP4DandoriStage>(FormPackage, TEXT("DS_Pond"), RF_Public | RF_Standalone);
    Form->Menu = EP4DandoriMenu::Challenge;
    Form->ShortName = TEXT("pond");
    Form->DisplayName = TEXT("Pond");
    Form->Level = Level.World;
    Form->From = TEXT("CaveSP003");
    Form->Area = TEXT("Area001_P");
    Form->StartingPikmin.Red = 0;
    Form->StartingPikmin.Blue = 15;
    Form->StartingPikmin.Bloom = EP4PikminBloom::Flower;
    Form->RecommendedPikmin = 30;
    FP4DandoriStagePlan Plan;
    if (!TestTrue(TEXT("The form plans its stage: ") + Error, P4PlanDandoriStage(Form, Mod, Plan, Error)))
        return false;

    // The game's menu table, with one stock row.
    UDataTable* Menu = NewObject<UDataTable>(GetTransientPackage(), NAME_None, RF_Transient);
    Menu->RowStruct = MenuRow;
    {
        FStructOnScope Row(MenuRow);
        Menu->AddRow(TEXT("CaveSP003"), *reinterpret_cast<const FTableRowBase*>(Row.GetStructMemory()));
    }
    const bool ProjectHasStock =
        FindObject<UObject>(nullptr, TEXT("/Game/Carrot4/GameScene/Game/SD_Cave.SD_Cave")) ||
        FPackageName::DoesPackageExist(TEXT("/Game/Carrot4/GameScene/Game/SD_Cave"));
    {
        FP4DandoriStageAssets Assets;
        if (!TestTrue(TEXT("The assets are made: ") + Error, Assets.Create(Form, Plan, 1, Menu, Error)))
            return false;
        const TArray<UObject*> Made = Assets.Objects();
        if (!TestEqual(TEXT("Five assets for a hub stage"), Made.Num(), 5))
            return false;
        UObject* Scene = Made[0];
        UObject* Floor = Made[1];
        UObject* Counts = Made[2];
        UDataTable* Preset = Cast<UDataTable>(Made[3]);
        UDataTable* MenuTable = Cast<UDataTable>(Made[4]);
        TestEqual(TEXT("The scene is at its planned path"), Scene->GetPathName(), Plan.Scene);
        TestEqual(TEXT("The floor is at its planned path"), Floor->GetPathName(), Plan.Floor);
        auto Object = [&](UObject* Owner, const TCHAR* Field) -> UObject*
        {
            FObjectPropertyBase* Property = FindFProperty<FObjectPropertyBase>(Owner->GetClass(), Field);
            return Property ? Property->GetObjectPropertyValue_InContainer(Owner) : nullptr;
        };
        UObject* Stock = Object(Scene, TEXT("ParentScene"));
        TestTrue(TEXT("A challenge's parent names the game's SD_Cave"),
            Stock && Stock->GetPathName() == TEXT("/Game/Carrot4/GameScene/Game/SD_Cave.SD_Cave"));
        TestTrue(TEXT("The floor names the parent"), Object(Floor, TEXT("ParentScene")) == Scene);
        TestTrue(TEXT("Both scenes run the game's SPDefault"),
            Object(Scene, TEXT("SceneProc")) == FindObject<UClass>(nullptr, *(Game + TEXT("SPDefault"))) &&
                Object(Floor, TEXT("SceneProc")) == Object(Scene, TEXT("SceneProc")));
        FSoftObjectProperty* OpenLevel = FindFProperty<FSoftObjectProperty>(SceneClass, TEXT("OpenLevel"));
        FBoolProperty* Variable = FindFProperty<FBoolProperty>(SceneClass, TEXT("bVariableOpenLevel"));
        TestTrue(TEXT("The floor opens the stage's level"),
            OpenLevel && OpenLevel->GetPropertyValue_InContainer(Floor).ToSoftObjectPath() == FSoftObjectPath(Level.World));
        TestTrue(TEXT("The floor's level is a fixed selection"), Variable && !Variable->GetPropertyValue_InContainer(Floor));
        FStructProperty* Info = FindFProperty<FStructProperty>(SceneClass, TEXT("GameSceneInfo"));
        FObjectPropertyBase* CountsField =
            Info ? FindFProperty<FObjectPropertyBase>(Info->Struct, TEXT("ActorPlacedNumAsset")) : nullptr;
        TestTrue(TEXT("The floor names its counts"),
            CountsField && CountsField->GetObjectPropertyValue(CountsField->ContainerPtrToValuePtr<void>(
                               Info->ContainerPtrToValuePtr<void>(Floor))) == Counts);

        TestTrue(TEXT("The starting Pikmin table has one row"), Preset && Preset->GetRowMap().Num() == 1 &&
            Preset->GetRowMap().Contains(FName(*Plan.PresetRow)));
        const FString Rows = Preset ? UP4AuthoringTools::NativeTableRowsJson(Preset) : FString();
        TestTrue(TEXT("Both players' maps hold the ten colors"),
            Rows.Contains(TEXT("\"NightStartCampId\":-1")) && Rows.Contains(TEXT("EPikminColor::Photon")) &&
                Rows.Contains(TEXT("EPikminColor::Bean")));
        TestTrue(TEXT("The blue Pikmin start as flowers"), Rows.Contains(TEXT("\"EPikminColor::Blue\",{\"Num\":[0,0,15]}")));
        const FString MenuRows = MenuTable ? UP4AuthoringTools::NativeTableRowsJson(MenuTable) : FString();
        TestTrue(TEXT("The menu row is the stage's key"), MenuRows.Contains(TEXT("\"Name\":\"") + Plan.MenuRow + TEXT("\"")));
        TestTrue(TEXT("The menu row has the stage's FixedNum"),
            MenuRows.Contains(FString::Printf(TEXT("\"FixedNum\":%d"), P4DandoriStageFixedNum(Plan.Key))));
        TestTrue(TEXT("The menu recommends the form's Pikmin"), MenuRows.Contains(TEXT("\"RecommendPikmin\":30")));
        TestTrue(TEXT("The menu shows the level's clock"), MenuRows.Contains(TEXT("\"Timer\":420")));
        TestTrue(TEXT("The menu shows the form's difficulty"), MenuRows.Contains(TEXT("\"Difiiculity\":1")));
        FP4DandoriStageAssets Again;
        FString Busy;
        TestFalse(TEXT("A second set can't take the same paths"), Again.Create(Form, Plan, 1, Menu, Busy));
    }
    TestNull(TEXT("Release frees the scene's path"), FindPackage(nullptr, *Plan.ScenePackage));
    TestNull(TEXT("Release frees the menu's path"), FindPackage(nullptr, *Plan.MenuPackage));
    if (!ProjectHasStock)
        TestNull(TEXT("Release frees the stand-in for SD_Cave"),
            FindObject<UObject>(nullptr, TEXT("/Game/Carrot4/GameScene/Game/SD_Cave.SD_Cave")));
    Form->ClearFlags(RF_Public | RF_Standalone);
    FormPackage->MarkPendingKill();
    return true;
}

// A challenge's clock, difficulty and medals: the menu row takes its time from the level's game rule and the form's
// difficulty, and the medal table holds one row named after the level, which the rule names only while a scope lives.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4DandoriStageMedalsTest, "P4MapKit.Kadan.DandoriStageMedals",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4DandoriStageMedalsTest::RunTest(const FString&)
{
    const FString Game = TEXT(P4_GAME_SCRIPT_PACKAGE ".");
    UScriptStruct* MenuRow = FindObject<UScriptStruct>(nullptr, *(Game + TEXT("UICaveInfoTable")));
    UClass* RuleClass = FindObject<UClass>(nullptr, *(Game + TEXT("CarrotGameRule")));
    if (!MenuRow || !RuleClass || !FindObject<UScriptStruct>(nullptr, *(Game + TEXT("CaveOtakaraCollectRank"))))
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    FP4ModDescriptor Mod;
    Mod.Id = TEXT("test.stagemedals");
    Mod.Name = TEXT("Stage medals test");
    Mod.Version = TEXT("1.0.0");
    FP4ModNames Names;
    FString Error;
    if (!TestTrue(TEXT("The mod has a content folder"), P4ModDerivedNames(Mod, Names, Error)))
        return false;
    FStageLevel Level(Names.PackageRoot / TEXT("Stages/Meadow_P"));
    if (!TestNotNull(TEXT("The stage's level is created"), Level.World))
        return false;
    UPackage* FormPackage = CreatePackage(*(Names.PackageRoot / TEXT("Stages/DS_Meadow")));
    UP4DandoriStage* Form = NewObject<UP4DandoriStage>(FormPackage, TEXT("DS_Meadow"), RF_Public | RF_Standalone);
    ON_SCOPE_EXIT
    {
        Form->ClearFlags(RF_Public | RF_Standalone);
        FormPackage->MarkPendingKill();
    };
    Form->Menu = EP4DandoriMenu::Challenge;
    Form->ShortName = TEXT("meadow");
    Form->DisplayName = TEXT("Meadow");
    Form->Level = Level.World;
    Form->From = TEXT("CaveSP003");
    Form->Area = TEXT("Area001_P");
    Form->Difficulty = 4;
    Form->BronzeScore = 100;
    Form->SilverScore = 150;
    Form->GoldScore = 200;
    FP4DandoriStagePlan Plan;
    if (!TestTrue(TEXT("The form plans its stage: ") + Error, P4PlanDandoriStage(Form, Mod, Plan, Error)))
        return false;
    TestEqual(TEXT("The medal row is the level's name"), Plan.MedalsRow, FString(TEXT("Meadow_P")));
    UDataTable* Menu = NewObject<UDataTable>(GetTransientPackage(), NAME_None, RF_Transient);
    Menu->RowStruct = MenuRow;
    {
        FStructOnScope Row(MenuRow);
        Menu->AddRow(TEXT("CaveSP003"), *reinterpret_cast<const FTableRowBase*>(Row.GetStructMemory()));
    }

    // Without a game rule in the level there is nothing to name the medals.
    {
        FP4DandoriStageAssets Assets;
        FString Why;
        TestFalse(TEXT("Medals need the level's game rule"), Assets.Create(Form, Plan, 1, Menu, Why));
        TestTrue(TEXT("The refusal says so: ") + Why, Why.Contains(TEXT("game rule")));
    }

    // The game's rule, with a clock of 6:30.
    AActor* Rule = Level.World->SpawnActor(RuleClass);
    if (!TestNotNull(TEXT("A game rule is placed"), Rule))
        return false;
    FStructProperty* Settings = FindFProperty<FStructProperty>(RuleClass, TEXT("GameSettings"));
    FFloatProperty* Minutes = Settings ? FindFProperty<FFloatProperty>(Settings->Struct, TEXT("Minutes")) : nullptr;
    FFloatProperty* Seconds = Settings ? FindFProperty<FFloatProperty>(Settings->Struct, TEXT("Seconds")) : nullptr;
    if (!TestTrue(TEXT("The rule has a clock"), Minutes && Seconds))
        return false;
    Minutes->SetPropertyValue_InContainer(Settings->ContainerPtrToValuePtr<void>(Rule), 6.f);
    Seconds->SetPropertyValue_InContainer(Settings->ContainerPtrToValuePtr<void>(Rule), 30.f);
    TestEqual(TEXT("The level's clock in seconds"), P4DandoriStageMenuSeconds(Rule), 390);
    TestTrue(TEXT("The level's rule is found"), P4DandoriStageGameRule(Plan.World, Plan.Sublevels) == Rule);
    FObjectPropertyBase* Field = P4GameRuleMedalField(Rule);
    if (!TestNotNull(TEXT("The rule names a medal table"), Field))
        return false;
    {
        FP4DandoriStageAssets Assets;
        if (!TestTrue(TEXT("The assets are made: ") + Error, Assets.Create(Form, Plan, 1, Menu, Error)))
            return false;
        const TArray<UObject*> Made = Assets.Objects();
        if (!TestEqual(TEXT("Six assets for a challenge with medals"), Made.Num(), 6))
            return false;
        const FString MenuRows = UP4AuthoringTools::NativeTableRowsJson(Cast<UDataTable>(Made[4]));
        TestTrue(TEXT("The menu's time is the level's clock: ") + MenuRows, MenuRows.Contains(TEXT("\"Timer\":390")));
        TestTrue(TEXT("The menu's difficulty is the form's"), MenuRows.Contains(TEXT("\"Difiiculity\":4")));
        UDataTable* Medals = Assets.MedalTable();
        TestTrue(TEXT("The medal table is the last asset, at its planned path"),
            Medals && Made[5] == Medals && Medals->GetPathName() == Plan.Medals);
        const FString MedalRows = Medals ? UP4AuthoringTools::NativeTableRowsJson(Medals) : FString();
        TestTrue(TEXT("One row, the level's, with the form's scores: ") + MedalRows,
            Medals && Medals->GetRowMap().Num() == 1 && MedalRows.Contains(TEXT("\"Name\":\"Meadow_P\"")) &&
                MedalRows.Contains(TEXT("\"Gold\":200")) && MedalRows.Contains(TEXT("\"Silver\":150")) &&
                MedalRows.Contains(TEXT("\"Copper\":100")));
        TestTrue(TEXT("The assets keep the level's rule"), Assets.GameRule() == Rule);
        UObject* Before = Field->GetObjectPropertyValue_InContainer(Rule);
        {
            FP4PointRuleAtMedals Point(Rule, Medals);
            TestTrue(TEXT("Inside the scope the rule names the stage's medals"),
                Field->GetObjectPropertyValue_InContainer(Rule) == Medals);
        }
        TestTrue(TEXT("After it the rule names what it did"), Field->GetObjectPropertyValue_InContainer(Rule) == Before);
    }
    TestNull(TEXT("Release frees the medals' path"), FindPackage(nullptr, *Plan.MedalsPackage));

    // A battle has no medals: the form's scores, which it greys out, are left out.
    Form->Menu = EP4DandoriMenu::HubBattle;
    Form->From = TEXT("CaveVS001");
    TestTrue(TEXT("A battle plans: ") + Error, P4PlanDandoriStage(Form, Mod, Plan, Error));
    TestTrue(TEXT("A battle has no medal table"), Plan.MedalsPackage.IsEmpty());
    Rule->Destroy();
    return !HasAnyErrors();
}
#endif
