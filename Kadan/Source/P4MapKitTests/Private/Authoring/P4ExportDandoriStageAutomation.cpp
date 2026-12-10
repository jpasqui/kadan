#if P4_MAPKIT_TESTS
#include "P4ExportDriverTestShared.h"
#include "P4DandoriStage.h"
#include "P4DandoriStageAssets.h"
#include "P4ExportWork.h"
#include "P4GameNames.h"
#include "P4GeneratedScene.h"
#include "P4PlacementExport.h"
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
        Plan.ListsPackage, Plan.PresetPackage};
    Expected.Sort();
    TArray<FString> Shipped = Exported.Packages;
    Shipped.Sort();
    TestTrue(TEXT("The levels and the generated assets ship, and nothing else: ") + FString::Join(Shipped, TEXT(", ")),
        Shipped == Expected);
    TestFalse(TEXT("The form is not shipped"), Shipped.Contains(FormName));

    const auto Manifest = ReadJson(Exported.Directory / TEXT("romfs/tsuchi/mods") / RequestData.Mod.Id / TEXT("mod.json"));
    if (!TestTrue(TEXT("The manifest is written"), Manifest.IsValid()))
        return false;
    TestFalse(TEXT("No legacy maps field exists"), Manifest->HasField(TEXT("maps")));
    const TSharedPtr<FJsonObject>* Adds = nullptr;
    const TSharedPtr<FJsonObject>* Entry = nullptr;
    if (!TestTrue(TEXT("The manifest declares add"), Manifest->TryGetObjectField(TEXT("add"), Adds)) ||
        !TestTrue(TEXT("The stage is under its ID"), (*Adds)->TryGetObjectField(TEXT("arena"), Entry)))
        return false;
    TestEqual(TEXT("Entry kind is stage"), (*Entry)->GetStringField(TEXT("kind")), FString(TEXT("stage")));
    TestEqual(TEXT("A title battle is a local battle"), (*Entry)->GetStringField(TEXT("stage_kind")), FString(TEXT("local_battle")));
    TestEqual(TEXT("The entry names the scene"), (*Entry)->GetStringField(TEXT("scene")), Plan.Scene);
    TestEqual(TEXT("The entry names the floor"), (*Entry)->GetStringField(TEXT("floor")), Plan.Floor);
    TestEqual(TEXT("The entry names the level"), (*Entry)->GetStringField(TEXT("world")), WorldName);
    TestEqual(TEXT("Seven members (kind plus six stage fields)"), (*Entry)->Values.Num(), 7);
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
    for (const FString& Package : {WorldName, Plan.MenuPackage, Plan.MedalsPackage, Plan.ListsPackage})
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
        const std::string Lists = TCHAR_TO_UTF8(*Plan.ListsPackage);
        TestTrue(TEXT("The cooked level names the stage's own list of placement lists"), Has(Cooked, Lists.c_str()));
    }

    const auto Manifest = ReadJson(Exported.Directory / TEXT("romfs/tsuchi/mods") / RequestData.Mod.Id / TEXT("mod.json"));
    const TSharedPtr<FJsonObject>* Adds = nullptr;
    const TSharedPtr<FJsonObject>* Entry = nullptr;
    if (TestTrue(TEXT("The manifest declares the challenge"), Manifest.IsValid() &&
            Manifest->TryGetObjectField(TEXT("add"), Adds) && (*Adds)->TryGetObjectField(TEXT("grove"), Entry)))
    {
        TestEqual(TEXT("Entry kind is stage"), (*Entry)->GetStringField(TEXT("kind")), FString(TEXT("stage")));
        TestEqual(TEXT("A challenge"), (*Entry)->GetStringField(TEXT("stage_kind")), FString(TEXT("challenge")));
        TestEqual(TEXT("Nine members (kind plus eight hub stage fields)"), (*Entry)->Values.Num(), 9);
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
        Plan.ListsPackage, Plan.PresetPackage};
    Expected.Sort();
    TArray<FString> Shipped = Exported.Packages;
    Shipped.Sort();
    TestTrue(TEXT("The levels and the generated assets ship, as from the form: ") + FString::Join(Shipped, TEXT(", ")),
        Shipped == Expected);
    const auto Manifest = ReadJson(Exported.Directory / TEXT("romfs/tsuchi/mods") / RequestData.Mod.Id / TEXT("mod.json"));
    const TSharedPtr<FJsonObject>* Adds = nullptr;
    TestTrue(TEXT("The manifest declares the stage"),
        Manifest.IsValid() && Manifest->TryGetObjectField(TEXT("add"), Adds) && (*Adds)->HasField(TEXT("cove")));
    return !HasAnyErrors();
}

// A stage's gameplay objects go into the level's own placement list, which the cooked level's World Settings name, as
// the game's stages hold theirs (DDB_AI001_P names APL_DDB_AI001_P). The cooked sublevel leaves the objects and their
// parts out, the captain stays in the Player sublevel, and the creator's levels keep everything. A second export gives
// each object the same placement number.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ExportDandoriStagePlacementsTest, "P4MapKit.Export.DandoriStagePlacements",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ExportDandoriStagePlacementsTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    UClass* GActor = P4GameClassNamed(TEXT("GActor"));
    UClass* PodAI = P4GameClassNamed(TEXT("PodAIComponent"));
    UClass* PieceAI = P4GameClassNamed(TEXT("PieceStationAIComponent"));
    if (!GActor || !PodAI || !PieceAI)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    FP4ExportModRequest RequestData;
    FP4ModNames Names;
    if (!Request(*this, TEXT("test.stageplaced"), TEXT("Stage placements"), RequestData, Names))
        return false;

    // The game's Bulborb, a treasure, a gold nugget pile, the ship and the captain, at their game paths.
    const FString BulborbPackage = TEXT("/Game/Carrot4/Placeables/Teki/GKochappy");
    const FString ShipPackage = TEXT("/Game/Carrot4/Placeables/Pod/GPod");
    const FGameClassHere BulborbClass(GActor, BulborbPackage, TEXT("GKochappy"));
    const FGameClassHere TreasureClass(GActor, TEXT("/Game/Carrot4/Placeables/Objects/Otakara/GOtaKaki"), TEXT("GOtaKaki"));
    const FGameClassHere GoldClass(
        GActor, TEXT("/Game/Carrot4/Placeables/WorkObjects/Kinkai/GKinkaiStation"), TEXT("GKinkaiStation"));
    const FGameClassHere ShipClass(GActor, ShipPackage, TEXT("GPod"));
    const FGameClassHere CaptainClass(GActor, TEXT("/Game/Carrot4/Placeables/Player/GAvatar"), TEXT("GAvatar"));
    if (!TestTrue(TEXT("The game's classes are there"),
            BulborbClass.Class && TreasureClass.Class && GoldClass.Class && ShipClass.Class && CaptainClass.Class))
        return false;

    const FString WorldName = Names.PackageRoot / TEXT("Stages/Glade_P");
    const FString ObjectsName = Names.PackageRoot / TEXT("Stages/Glade_Objects");
    const FString PlayerName = Names.PackageRoot / TEXT("Stages/Glade_Player");
    FStageWorld Level(WorldName);
    FStageWorld Objects(ObjectsName);
    FStageWorld Player(PlayerName);
    if (!TestTrue(TEXT("The stage's levels are created"), Level.World && Objects.World && Player.World))
        return false;
    for (const FString& Sublevel : {ObjectsName, PlayerName})
    {
        ULevelStreamingAlwaysLoaded* Streaming =
            NewObject<ULevelStreamingAlwaysLoaded>(Level.World, NAME_None, RF_Transactional);
        Streaming->SetWorldAssetByPackageName(FName(*Sublevel));
        Level.World->AddStreamingLevel(Streaming);
    }
    P4GameNavigationTest::FAgents GameAgents;
    if (!P4GameNavigationTest::Build(*this, Level.World))
        return false;

    FActorSpawnParameters Spawn;
    Spawn.Name = TEXT("P4StageKochappy");
    const FTransform BulborbPlace(FRotator(0.f, 90.f, 0.f), FVector(120.f, -40.f, 10.f));
    AActor* Bulborb = Objects.World->SpawnActor(BulborbClass.Class, &BulborbPlace, Spawn);
    Spawn.Name = TEXT("P4StageKaki");
    const FTransform TreasurePlace(FVector(300.f, 60.f, 10.f));
    AActor* Treasure = Objects.World->SpawnActor(TreasureClass.Class, &TreasurePlace, Spawn);
    Spawn.Name = TEXT("P4StageGold");
    const FTransform GoldPlace(FVector(400.f, -300.f, 10.f));
    AActor* Gold = Objects.World->SpawnActor(GoldClass.Class, &GoldPlace, Spawn);
    Spawn.Name = TEXT("P4StageShip");
    const FTransform ShipPlace(FVector(-600.f, 200.f, 10.f));
    AActor* Ship = Objects.World->SpawnActor(ShipClass.Class, &ShipPlace, Spawn);
    Spawn.Name = TEXT("P4StageCaptain");
    const FTransform CaptainPlace(FVector(-600.f, 200.f, 20.f));
    AActor* Captain = Player.World->SpawnActor(CaptainClass.Class, &CaptainPlace, Spawn);
    if (!TestTrue(TEXT("The objects are placed in the Objects sublevel and the captain in the Player sublevel"),
            Bulborb && Treasure && Gold && Ship && Captain && P4IsCaptain(Captain)))
        return false;
    // The pile holds 30 nuggets, which is what it counts for.
    UActorComponent* Pile = Gold->FindComponentByClass(PieceAI);
    if (!Pile)
    {
        Pile = NewObject<UActorComponent>(Gold, PieceAI, TEXT("P4StagePieceAI"));
        Gold->AddInstanceComponent(Pile);
        Pile->RegisterComponent();
    }
    FIntProperty* PieceNum = FindFProperty<FIntProperty>(PieceAI, TEXT("PieceNum"));
    if (!TestTrue(TEXT("The gold pile has a nugget count"), PieceNum != nullptr))
        return false;
    PieceNum->SetPropertyValue_InContainer(Pile, 30);
    if (!P4IsBaseObject(Ship))
    {
        UActorComponent* Pod = NewObject<UActorComponent>(Ship, PodAI, TEXT("P4StagePodAI"));
        Ship->AddInstanceComponent(Pod);
        Pod->RegisterComponent();
    }
    // A part the Bulborb's own component makes (a child actor), as a gate's pillars are.
    UChildActorComponent* PartOwner = NewObject<UChildActorComponent>(Bulborb, TEXT("P4StagePart"));
    PartOwner->SetupAttachment(Bulborb->GetRootComponent());
    Bulborb->AddInstanceComponent(PartOwner);
    PartOwner->SetChildActorClass(TreasureClass.Class);
    PartOwner->RegisterComponent();
    AActor* Part = PartOwner->GetChildActor();
    if (!TestTrue(TEXT("The Bulborb has a gameplay object as a part of its own"),
            Part && P4IsGameplayActor(Part) && Part->GetParentActor() == Bulborb && P4IsBaseObject(Ship)))
        return false;
    const FString PartName = Part->GetName();

    const FString FormName = Names.PackageRoot / TEXT("Stages/DS_Glade");
    UPackage* FormPackage = CreatePackage(*FormName);
    UP4DandoriStage* Form = NewObject<UP4DandoriStage>(FormPackage, TEXT("DS_Glade"), RF_Public | RF_Standalone);
    Form->Menu = EP4DandoriMenu::TitleBattle;
    Form->ShortName = TEXT("glade");
    Form->DisplayName = TEXT("Glade");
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
    const FP4ExportAvailability Shipped = P4ExportAssetAvailability(Objects.World, RequestData.Mod);
    TestTrue(TEXT("Review ships the sublevel and says its objects go into a placement list: ") + Shipped.Reason,
        Shipped.Route == EP4ExportAssetRoute::CreatorLevel && Shipped.Reason.Contains(TEXT("placement list")));

    FP4ExportRoot Root;
    Root.Path = FormName;
    RequestData.Roots.Add(Root);
    FP4ExportModResult Exported;
    if (!TestTrue(TEXT("The stage exports with its gameplay objects"), P4ExportMod(RequestData, Exported, Error)))
    {
        AddError(Error);
        for (const FString& Problem : Exported.Refused)
            AddError(Problem);
        return false;
    }

    // The rows: the Bulborb's, the treasure's, the gold pile's and the ship's, all in the level's own list. The part
    // and the captain have none.
    const FString List = FPackageName::GetLongPackagePath(Plan.ScenePackage) / TEXT("Placements/Glade_P_Objects");
    TestTrue(TEXT("The level's placement list ships: ") + FString::Join(Exported.Placements, TEXT(", ")),
        Exported.Placements == TArray<FString>{List});
    TMap<FString, uint64> Numbers;
    TArray<FString> Rows;
    for (const FP4PlacementRow& Row : Exported.PlacementRows)
    {
        Numbers.Add(Row.Actor, Row.Id);
        Rows.Add(Row.Actor);
    }
    TestTrue(TEXT("The rows are the Bulborb's, the treasure's, the gold pile's and the ship's: ") +
            FString::Join(Rows, TEXT(", ")),
        Rows.Num() == 4 && Numbers.Contains(TEXT("P4StageKochappy")) && Numbers.Contains(TEXT("P4StageKaki")) &&
            Numbers.Contains(TEXT("P4StageGold")) && Numbers.Contains(TEXT("P4StageShip")));
    TestFalse(TEXT("The part and the captain have no row"),
        Numbers.Contains(PartName) || Numbers.Contains(TEXT("P4StageCaptain")));
    TestTrue(TEXT("Every row is in the level's own list, with a placement number"),
        !Exported.PlacementRows.ContainsByPredicate([](const FP4PlacementRow& Row) { return !Row.bOwnList || !Row.Id; }));
    TestTrue(TEXT("The level's own list and its list of placement lists ship"),
        Exported.Packages.Contains(List) && Exported.Packages.Contains(Plan.ListsPackage));
    TestFalse(TEXT("No list of lists for Tsuchi ships"), Exported.Packages.ContainsByPredicate(
        [](const FString& Package) { return Package.EndsWith(TEXT("Glade_P_Placements")); }));
    TestTrue(TEXT("Export says the objects are in the level's own list, and not that the game saves them"),
        Exported.Told.ContainsByPredicate([](const FString& Line) {
            return Line.Contains(TEXT("4 gameplay objects are in the level's own placement list")) &&
                !Line.Contains(TEXT("saves"));
        }));
    TestTrue(TEXT("Export tells what the stage counts: the pile's nuggets, and no creatures: ") +
            FString::Join(Exported.Told, TEXT(" | ")),
        Exported.Told.Contains(TEXT("Glade_P counts for the stage: 1 treasures, 30 gold nuggets.")));
    TestFalse(TEXT("With a ship, export does not say the stage has no base"),
        Exported.Told.ContainsByPredicate([](const FString& Line) { return Line.Contains(TEXT("has no base")); }));

    const FString Cooked = RequestData.WorkDirectory / (RequestData.Mod.Id + TEXT(".export-work/cooked/Carrot4/Content"));
    const auto File = [&](const FString& Package, const TCHAR* Extension)
    { return Cooked / (Package.RightChop(6) + Extension); };
    // The cooked level names the list of placement lists, which names the list, which places the objects.
    TestTrue(TEXT("The cooked level names the stage's own list of placement lists"),
        FileNames(File(WorldName, TEXT(".umap")), Plan.ListsPackage));
    TestTrue(TEXT("The cooked list of placement lists names the level's own list"),
        FileNames(File(Plan.ListsPackage, TEXT(".uasset")), TEXT("Glade_P_Objects")));
    TestTrue(TEXT("The list places the ship"), FileNames(File(List, TEXT(".uasset")), ShipPackage));
    TestTrue(TEXT("The list places the Bulborb"), FileNames(File(List, TEXT(".uasset")), BulborbPackage));
    {
        const AWorldSettings* Settings = Level.World->PersistentLevel->GetWorldSettings(false);
        FArrayProperty* Lists = Settings
            ? FindFProperty<FArrayProperty>(Settings->GetClass(), TEXT("ActorPlacementInfoListAssets")) : nullptr;
        TestTrue(TEXT("The creator's level names no list after the export"),
            Lists && FScriptArrayHelper(Lists, Lists->ContainerPtrToValuePtr<void>(Settings)).Num() == 0);
    }
    // The cooked sublevel has none of the placed objects or the part; the cooked Player sublevel has the captain.
    const FString CookedObjects = File(ObjectsName, TEXT(".umap"));
    if (TestTrue(TEXT("The cooked sublevel is in the export's work folder: ") + CookedObjects,
            IFileManager::Get().FileExists(*CookedObjects)))
        for (const FString& Left : {FString(TEXT("P4StageKochappy")), FString(TEXT("P4StageKaki")),
                 FString(TEXT("P4StageGold")), FString(TEXT("P4StageShip")), PartName})
            TestFalse(TEXT("The cooked sublevel leaves out ") + Left, FileNames(CookedObjects, Left));
    TestTrue(TEXT("The cooked Player sublevel keeps the captain"),
        FileNames(File(PlayerName, TEXT(".umap")), TEXT("P4StageCaptain")));
    // The creator's levels keep everything, as it was.
    for (AActor* Kept : {Bulborb, Treasure, Gold, Ship, Part})
        TestTrue(TEXT("The sublevel still holds ") + Kept->GetName(),
            Objects.World->PersistentLevel->Actors.Contains(Kept) && !Kept->HasAnyFlags(RF_Transient));
    TestTrue(TEXT("The Player sublevel still holds the captain"), Player.World->PersistentLevel->Actors.Contains(Captain));

    const auto Manifest = ReadJson(Exported.Directory / TEXT("romfs/tsuchi/mods") / RequestData.Mod.Id / TEXT("mod.json"));
    const TSharedPtr<FJsonObject>* Adds = nullptr;
    TestTrue(TEXT("The manifest declares the stage, and no legacy maps entry exists"),
        Manifest.IsValid() && !Manifest->HasField(TEXT("maps")) &&
            Manifest->TryGetObjectField(TEXT("add"), Adds) && (*Adds)->HasField(TEXT("glade")));

    // The same objects get the same numbers on the next export.
    FP4ExportModRequest Again;
    FP4ModNames AgainNames;
    if (!Request(*this, TEXT("test.stageplaced"), TEXT("Stage placements"), Again, AgainNames))
        return false;
    Again.Roots.Add(Root);
    FP4ExportModResult Second;
    if (TestTrue(TEXT("The stage exports again: ") + Error, P4ExportMod(Again, Second, Error)))
    {
        TestEqual(TEXT("The second export has as many rows"), Second.PlacementRows.Num(), Numbers.Num());
        for (const FP4PlacementRow& Row : Second.PlacementRows)
            TestTrue(TEXT("The second export gives ") + Row.Actor + TEXT(" the same placement number"),
                Numbers.Contains(Row.Actor) && Numbers[Row.Actor] == Row.Id);
    }
    return !HasAnyErrors();
}
#endif
