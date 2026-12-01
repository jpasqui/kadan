#if P4_MAPKIT_TESTS
#include "P4ExportDriverTestShared.h"
#include "P4DandoriStage.h"
#include "P4DandoriStageAssets.h"
#include "P4ExportWork.h"
#include "P4GameNames.h"
#include "P4GameNavigationTestSupport.h"
#include "Engine/DataTable.h"
#include "HAL/FileManager.h"
#include "Misc/ScopeExit.h"
#include "UObject/StructOnScope.h"

namespace
{
// A level of the stage in memory, registered as a saved one would be, removed again when the test ends.
struct FStageWorld
{
    UPackage* Package = nullptr;
    UWorld* World = nullptr;

    explicit FStageWorld(const FString& PackageName)
    {
        Package = CreatePackage(*PackageName);
        World = UWorld::CreateWorld(EWorldType::Editor, false, *FPackageName::GetShortName(PackageName), Package);
        if (!World)
            return;
        World->SetFlags(RF_Public | RF_Standalone);
        FAssetRegistryModule::AssetCreated(World);
    }
    ~FStageWorld()
    {
        if (World)
        {
            FAssetRegistryModule::AssetDeleted(World);
            World->DestroyWorld(false);
        }
        Package->ClearFlags(RF_Public | RF_Standalone);
        Package->SetDirtyFlag(false);
        Package->MarkPendingKill();
    }
};
} // namespace

// A title-screen Dandori Battle exported from its form alone: its level and sublevel ship whole, beside the scenes,
// counts and starting Pikmin export makes, and mod.json declares the stage under new_stages. No game map loads it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ExportDandoriStageTest, "P4MapKit.Export.DandoriStage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ExportDandoriStageTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    FP4ExportModRequest RequestData;
    FP4ModNames Names;
    if (!Request(*this, TEXT("test.dandoristage"), TEXT("Dandori stage"), RequestData, Names))
        return false;
    const FString WorldName = Names.PackageRoot / TEXT("Stages/Arena_P");
    const FString PlayerName = Names.PackageRoot / TEXT("Stages/Arena_Player");
    FStageWorld Level(WorldName);
    FStageWorld Player(PlayerName);
    if (!TestTrue(TEXT("The stage's levels are created"), Level.World && Player.World))
        return false;
    P4GameNavigationTest::FAgents GameAgents;
    if (!P4GameNavigationTest::Build(*this, Level.World))
        return false;
    ULevelStreamingAlwaysLoaded* Streaming = NewObject<ULevelStreamingAlwaysLoaded>(Level.World, NAME_None, RF_Transactional);
    Streaming->SetWorldAssetByPackageName(FName(*PlayerName));
    Level.World->AddStreamingLevel(Streaming);

    const FString FormName = Names.PackageRoot / TEXT("Stages/DS_Arena");
    UPackage* FormPackage = CreatePackage(*FormName);
    UP4DandoriStage* Form = NewObject<UP4DandoriStage>(FormPackage, TEXT("DS_Arena"), RF_Public | RF_Standalone);
    Form->Menu = EP4DandoriMenu::TitleBattle;
    Form->ShortName = TEXT("arena");
    Form->DisplayName = TEXT("Arena");
    Form->Level = Level.World;
    FAssetRegistryModule::AssetCreated(Form);
    ON_SCOPE_EXIT
    {
        FAssetRegistryModule::AssetDeleted(Form);
        Form->ClearFlags(RF_Public | RF_Standalone);
        FormPackage->SetDirtyFlag(false);
        FormPackage->MarkPendingKill();
    };

    const FP4ExportAvailability Declared = P4ExportAssetAvailability(Form, RequestData.Mod);
    TestTrue(TEXT("Review declares the stage: ") + Declared.Reason, Declared.Route == EP4ExportAssetRoute::CreatorContent);
    const FP4ExportAvailability Stage = P4ExportAssetAvailability(Level.World, RequestData.Mod);
    TestTrue(TEXT("Review ships the stage's level whole: ") + Stage.Reason,
        Stage.Route == EP4ExportAssetRoute::CreatorLevel && Stage.Reason.Contains(TEXT("Dandori")));
    TestTrue(TEXT("The level is the stage's"), P4IsDandoriStageLevel(Level.World, Names.PackageRoot));
    TestTrue(TEXT("Its sublevel is the stage's"), P4IsDandoriStageLevel(Player.World, Names.PackageRoot));

    FP4DandoriStagePlan Plan;
    FString Error;
    if (!TestTrue(TEXT("The stage plans: ") + Error, P4PlanDandoriStage(Form, RequestData.Mod, Plan, Error)))
        return false;
    FP4ExportRoot Root;
    Root.Path = FormName;
    RequestData.Roots.Add(Root);
    FP4ExportModResult Exported;
    if (!TestTrue(TEXT("The stage exports from its form alone"), P4ExportMod(RequestData, Exported, Error)))
    {
        AddError(Error);
        for (const FString& Refused : Exported.Refused)
            AddError(Refused);
        return false;
    }
    TArray<FString> Expected{WorldName, PlayerName, Plan.ScenePackage, Plan.FloorPackage, Plan.CountsPackage,
        Plan.PresetPackage};
    Expected.Sort();
    TArray<FString> Shipped = Exported.Packages;
    Shipped.Sort();
    TestTrue(TEXT("The levels and the generated assets ship, and nothing else: ") + FString::Join(Shipped, TEXT(", ")),
        Shipped == Expected);
    TestFalse(TEXT("The form is not shipped"), Shipped.Contains(FormName));

    const auto Manifest = ReadJson(Exported.Directory / TEXT("romfs/tsuchi/mods") / RequestData.Mod.Id / TEXT("mod.json"));
    if (!TestTrue(TEXT("The manifest is written"), Manifest.IsValid()))
        return false;
    TestFalse(TEXT("No game map loads the stage"), Manifest->HasField(TEXT("maps")));
    const TSharedPtr<FJsonObject>* Stages = nullptr;
    const TSharedPtr<FJsonObject>* Entry = nullptr;
    if (!TestTrue(TEXT("The manifest declares new_stages"), Manifest->TryGetObjectField(TEXT("new_stages"), Stages)) ||
        !TestTrue(TEXT("The stage is under its ID"), (*Stages)->TryGetObjectField(TEXT("arena"), Entry)))
        return false;
    TestEqual(TEXT("A title battle is a local battle"), (*Entry)->GetStringField(TEXT("kind")), FString(TEXT("local_battle")));
    TestEqual(TEXT("The entry names the scene"), (*Entry)->GetStringField(TEXT("scene")), Plan.Scene);
    TestEqual(TEXT("The entry names the floor"), (*Entry)->GetStringField(TEXT("floor")), Plan.Floor);
    TestEqual(TEXT("The entry names the level"), (*Entry)->GetStringField(TEXT("world")), WorldName);
    TestEqual(TEXT("Six members, as Tsuchi takes for a title battle"), (*Entry)->Values.Num(), 6);
    TestNull(TEXT("The generated scene is released after export"), FindPackage(nullptr, *Plan.ScenePackage));

    // A hub stage's menu entry is written whole from the form, so it needs no table of the game's. Its menu shows the
    // level's clock, and this level has no game rule.
    {
        Form->Menu = EP4DandoriMenu::Challenge;
        FP4ExportModRequest Hub;
        FP4ModNames HubNames;
        if (Request(*this, TEXT("test.dandoristage"), TEXT("Dandori stage"), Hub, HubNames))
        {
            Hub.Roots.Add(Root);
            FP4ExportModResult Refused;
            FString Why;
            TestFalse(TEXT("A challenge whose level has no clock is refused"), P4ExportMod(Hub, Refused, Why));
            TestTrue(TEXT("The refusal says to give the level a clock: ") + Why, Why.Contains(TEXT("clock")));
            TestFalse(TEXT("It does not ask for the game's menu table"), Why.Contains(TEXT("DT_UICaveInfo")));
            // The tables it made are dropped cleanly: Unreal reports one destroyed without its row type.
            CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
        }
    }
    return !HasAnyErrors();
}

// A Jin's Dandori Challenge exported with medal scores: the menu row takes the level's clock and the form's
// difficulty, the medal table ships with one row named after the level, the cooked level's game rule names that
// table, and the creator's level keeps the table its rule named before.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ExportDandoriChallengeTest, "P4MapKit.Export.DandoriChallenge",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ExportDandoriChallengeTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    const FString Game = TEXT(P4_GAME_SCRIPT_PACKAGE ".");
    UScriptStruct* MenuRow = FindObject<UScriptStruct>(nullptr, *(Game + TEXT("UICaveInfoTable")));
    UClass* RuleClass = FindObject<UClass>(nullptr, *(Game + TEXT("CarrotGameRule")));
    if (!MenuRow || !RuleClass)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    FP4ExportModRequest RequestData;
    FP4ModNames Names;
    if (!Request(*this, TEXT("test.dandorichallenge"), TEXT("Dandori challenge"), RequestData, Names))
        return false;

    // The game's menu table: the project's, or one made here at the game's path with the stock row.
    const FString MenuPackageName = TEXT("/Game/Carrot4/Core/Cave/DT_UICaveInfo");
    UPackage* MadeMenuPackage = nullptr;
    UDataTable* MadeMenu = nullptr;
    if (!FPackageName::DoesPackageExist(MenuPackageName) && !FindPackage(nullptr, *MenuPackageName))
    {
        MadeMenuPackage = CreatePackage(*MenuPackageName);
        MadeMenu = NewObject<UDataTable>(MadeMenuPackage, TEXT("DT_UICaveInfo"), RF_Public | RF_Standalone);
        MadeMenu->RowStruct = MenuRow;
        FStructOnScope Row(MenuRow);
        MadeMenu->AddRow(TEXT("CaveSP003"), *reinterpret_cast<const FTableRowBase*>(Row.GetStructMemory()));
    }
    ON_SCOPE_EXIT
    {
        if (!MadeMenu)
            return;
        MadeMenu->ClearFlags(RF_Public | RF_Standalone);
        MadeMenuPackage->SetDirtyFlag(false);
        MadeMenuPackage->MarkPendingKill();
    };

    const FString WorldName = Names.PackageRoot / TEXT("Stages/Grove_P");
    FStageWorld Level(WorldName);
    if (!TestNotNull(TEXT("The stage's level is created"), Level.World))
        return false;
    P4GameNavigationTest::FAgents GameAgents;
    if (!P4GameNavigationTest::Build(*this, Level.World))
        return false;
    AActor* Rule = Level.World->SpawnActor(RuleClass);
    FStructProperty* Settings = FindFProperty<FStructProperty>(RuleClass, TEXT("GameSettings"));
    FFloatProperty* Minutes = Settings ? FindFProperty<FFloatProperty>(Settings->Struct, TEXT("Minutes")) : nullptr;
    FFloatProperty* Seconds = Settings ? FindFProperty<FFloatProperty>(Settings->Struct, TEXT("Seconds")) : nullptr;
    FObjectPropertyBase* MedalField = P4GameRuleMedalField(Rule);
    if (!TestTrue(TEXT("A game rule with a clock and a medal table is placed"), Rule && Minutes && Seconds && MedalField))
        return false;
    Minutes->SetPropertyValue_InContainer(Settings->ContainerPtrToValuePtr<void>(Rule), 5.f);
    Seconds->SetPropertyValue_InContainer(Settings->ContainerPtrToValuePtr<void>(Rule), 0.f);
    UObject* RuleTableBefore = MedalField->GetObjectPropertyValue_InContainer(Rule);

    const FString FormName = Names.PackageRoot / TEXT("Stages/DS_Grove");
    UPackage* FormPackage = CreatePackage(*FormName);
    UP4DandoriStage* Form = NewObject<UP4DandoriStage>(FormPackage, TEXT("DS_Grove"), RF_Public | RF_Standalone);
    Form->Menu = EP4DandoriMenu::Challenge;
    Form->ShortName = TEXT("grove");
    Form->DisplayName = TEXT("Grove");
    Form->Level = Level.World;
    Form->Difficulty = 3;
    Form->BronzeScore = 90;
    Form->SilverScore = 120;
    Form->GoldScore = 150;
    FAssetRegistryModule::AssetCreated(Form);
    ON_SCOPE_EXIT
    {
        FAssetRegistryModule::AssetDeleted(Form);
        Form->ClearFlags(RF_Public | RF_Standalone);
        FormPackage->SetDirtyFlag(false);
        FormPackage->MarkPendingKill();
    };
    FP4DandoriStagePlan Plan;
    FString Error;
    if (!TestTrue(TEXT("The challenge plans: ") + Error, P4PlanDandoriStage(Form, RequestData.Mod, Plan, Error)))
        return false;
    FP4ExportRoot Root;
    Root.Path = FormName;
    RequestData.Roots.Add(Root);
    FP4ExportModResult Exported;
    if (!TestTrue(TEXT("The challenge exports"), P4ExportMod(RequestData, Exported, Error)))
    {
        AddError(Error);
        for (const FString& Refused : Exported.Refused)
            AddError(Refused);
        return false;
    }
    for (const FString& Package : {WorldName, Plan.MenuPackage, Plan.MedalsPackage})
        TestTrue(TEXT("Ships ") + Package, Exported.Packages.Contains(Package));
    TestTrue(TEXT("The creator's level keeps its rule's table"),
        MedalField->GetObjectPropertyValue_InContainer(Rule) == RuleTableBefore);

    // The cooked level names the medal table; the cooked menu row names nothing new.
    const FString Working = P4ExportWorkingDirectory(RequestData.OutputDirectory, RequestData.WorkDirectory,
        RequestData.Mod.Id, {FPaths::ProjectSavedDir(), FPaths::ProjectContentDir()});
    TArray<FString> Found;
    IFileManager::Get().FindFilesRecursive(Found, *(Working / TEXT("cooked")), TEXT("Grove_P.umap"), true, false);
    std::vector<std::string> Cooked;
    if (TestEqual(TEXT("The level is cooked once"), Found.Num(), 1) && TestTrue(TEXT("Its names read"), CookedNames(Found[0], Cooked)))
    {
        const std::string Table = TCHAR_TO_UTF8(*Plan.MedalsPackage);
        TestTrue(TEXT("The cooked level names the stage's medal table"), Has(Cooked, Table.c_str()));
    }

    const auto Manifest = ReadJson(Exported.Directory / TEXT("romfs/tsuchi/mods") / RequestData.Mod.Id / TEXT("mod.json"));
    const TSharedPtr<FJsonObject>* Stages = nullptr;
    const TSharedPtr<FJsonObject>* Entry = nullptr;
    if (TestTrue(TEXT("The manifest declares the challenge"), Manifest.IsValid() &&
            Manifest->TryGetObjectField(TEXT("new_stages"), Stages) && (*Stages)->TryGetObjectField(TEXT("grove"), Entry)))
    {
        TestEqual(TEXT("A challenge"), (*Entry)->GetStringField(TEXT("kind")), FString(TEXT("challenge")));
        TestEqual(TEXT("Eight members, as Tsuchi takes for a hub stage"), (*Entry)->Values.Num(), 8);
    }
    Rule->Destroy();
    return !HasAnyErrors();
}

// A creator adds the stage's level to the mod and not its form (the level is what they see and work in). The form in
// the mod's folder declares the level, so the selection takes the form with it: What ships lists the form, and the
// export is the same as from the form. Before, the Mods page showed the level as ready and the export stopped with
// "Choose a game map to load your level and its level script."
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ExportStageLevelBringsFormTest, "P4MapKit.Export.StageLevelBringsItsForm",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ExportStageLevelBringsFormTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    FP4ExportModRequest RequestData;
    FP4ModNames Names;
    if (!Request(*this, TEXT("test.stagelevel"), TEXT("Stage level"), RequestData, Names))
        return false;
    const FString WorldName = Names.PackageRoot / TEXT("Stages/Cove_P");
    const FString PlayerName = Names.PackageRoot / TEXT("Stages/Cove_Player");
    FStageWorld Level(WorldName);
    FStageWorld Player(PlayerName);
    if (!TestTrue(TEXT("The stage's levels are created"), Level.World && Player.World))
        return false;
    P4GameNavigationTest::FAgents GameAgents;
    if (!P4GameNavigationTest::Build(*this, Level.World))
        return false;
    ULevelStreamingAlwaysLoaded* Streaming = NewObject<ULevelStreamingAlwaysLoaded>(Level.World, NAME_None, RF_Transactional);
    Streaming->SetWorldAssetByPackageName(FName(*PlayerName));
    Level.World->AddStreamingLevel(Streaming);

    const FString FormName = Names.PackageRoot / TEXT("Stages/DS_Cove");
    UPackage* FormPackage = CreatePackage(*FormName);
    UP4DandoriStage* Form = NewObject<UP4DandoriStage>(FormPackage, TEXT("DS_Cove"), RF_Public | RF_Standalone);
    Form->Menu = EP4DandoriMenu::TitleBattle;
    Form->ShortName = TEXT("cove");
    Form->DisplayName = TEXT("Cove");
    Form->Level = Level.World;
    FAssetRegistryModule::AssetCreated(Form);
    ON_SCOPE_EXIT
    {
        FAssetRegistryModule::AssetDeleted(Form);
        Form->ClearFlags(RF_Public | RF_Standalone);
        FormPackage->SetDirtyFlag(false);
        FormPackage->MarkPendingKill();
    };
    FP4DandoriStagePlan Plan;
    FString Error;
    if (!TestTrue(TEXT("The stage plans: ") + Error, P4PlanDandoriStage(Form, RequestData.Mod, Plan, Error)))
        return false;

    // Only the level is selected.
    FP4ExportRoot Root;
    Root.Path = WorldName;
    RequestData.Roots.Add(Root);
    FP4ExportModResult Exported;
    const bool Ok = P4ExportMod(RequestData, Exported, Error);
    AddInfo(TEXT("Export of the level alone: ") + (Ok ? FString(TEXT("exported")) : TEXT("stopped: ") + Error));
    if (!TestTrue(TEXT("The stage exports from its level alone: ") + Error, Ok))
    {
        for (const FString& Refused : Exported.Refused)
            AddError(Refused);
        return false;
    }
    TArray<FString> Expected{WorldName, PlayerName, Plan.ScenePackage, Plan.FloorPackage, Plan.CountsPackage,
        Plan.PresetPackage};
    Expected.Sort();
    TArray<FString> Shipped = Exported.Packages;
    Shipped.Sort();
    TestTrue(TEXT("The levels and the generated assets ship, as from the form: ") + FString::Join(Shipped, TEXT(", ")),
        Shipped == Expected);
    const auto Manifest = ReadJson(Exported.Directory / TEXT("romfs/tsuchi/mods") / RequestData.Mod.Id / TEXT("mod.json"));
    const TSharedPtr<FJsonObject>* Stages = nullptr;
    TestTrue(TEXT("The manifest declares the stage"),
        Manifest.IsValid() && Manifest->TryGetObjectField(TEXT("new_stages"), Stages) && (*Stages)->HasField(TEXT("cove")));
    return !HasAnyErrors();
}
#endif
