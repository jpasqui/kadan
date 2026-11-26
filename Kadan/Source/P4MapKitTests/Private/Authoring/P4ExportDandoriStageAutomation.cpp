#if P4_MAPKIT_TESTS
#include "P4ExportDriverTestShared.h"
#include "P4DandoriStage.h"
#include "P4DandoriStageAssets.h"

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
    Form->From = TEXT("CaveLVS000");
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

    // A hub stage copies its menu entry from the game's DT_UICaveInfo, which the project must have imported.
    if (!FPackageName::DoesPackageExist(TEXT("/Game/Carrot4/Core/Cave/DT_UICaveInfo")))
    {
        Form->Menu = EP4DandoriMenu::Challenge;
        Form->From = TEXT("CaveSP003");
        Form->Area = TEXT("Area001_P");
        FP4ExportModRequest Hub;
        FP4ModNames HubNames;
        if (Request(*this, TEXT("test.dandoristage"), TEXT("Dandori stage"), Hub, HubNames))
        {
            Hub.Roots.Add(Root);
            FP4ExportModResult Refused;
            FString Why;
            TestFalse(TEXT("A challenge without the game's menu table is refused"), P4ExportMod(Hub, Refused, Why));
            TestTrue(TEXT("The refusal says to import DT_UICaveInfo: ") + Why, Why.Contains(TEXT("DT_UICaveInfo")));
        }
    }
    return !HasAnyErrors();
}
#endif
