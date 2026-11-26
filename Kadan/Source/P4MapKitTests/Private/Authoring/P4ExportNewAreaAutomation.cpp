#if P4_MAPKIT_TESTS
#include "P4ExportDriverTestShared.h"
#include "P4NewArea.h"
#include "P4NewAreaAssets.h"

namespace
{
// A level of the area in memory, registered as a saved one would be, removed again when the test ends.
struct FAreaWorld
{
    UPackage* Package = nullptr;
    UWorld* World = nullptr;

    explicit FAreaWorld(const FString& PackageName)
    {
        Package = CreatePackage(*PackageName);
        World = UWorld::CreateWorld(EWorldType::Editor, false, *FPackageName::GetShortName(PackageName), Package);
        if (!World)
            return;
        World->SetFlags(RF_Public | RF_Standalone);
        FAssetRegistryModule::AssetCreated(World);
    }
    ~FAreaWorld()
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
    void Stream(const FString& Sublevel)
    {
        ULevelStreamingAlwaysLoaded* Streaming = NewObject<ULevelStreamingAlwaysLoaded>(World, NAME_None, RF_Transactional);
        Streaming->SetWorldAssetByPackageName(FName(*Sublevel));
        World->AddStreamingLevel(Streaming);
    }
};
} // namespace

// A new area built for free area 5, exported from its form alone: its level and sublevel ship whole beside the
// build's scene and counts, and mod.json declares the area under new_maps. No game map loads it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ExportNewAreaTest, "P4MapKit.Export.NewArea",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ExportNewAreaTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    FP4ExportModRequest RequestData;
    FP4ModNames Names;
    if (!Request(*this, TEXT("test.newarea"), TEXT("New area"), RequestData, Names))
        return false;
    const FString WorldName = Names.PackageRoot / TEXT("Maps/Area005_P");
    const FString GroundName = Names.PackageRoot / TEXT("Maps/Sublevels/Area005_Ground");
    FAreaWorld Level(WorldName);
    FAreaWorld Ground(GroundName);
    if (!TestTrue(TEXT("The area's levels are created"), Level.World && Ground.World))
        return false;
    Level.Stream(GroundName);

    const FString FormName = Names.PackageRoot / TEXT("Areas/NA_Course");
    UPackage* FormPackage = CreatePackage(*FormName);
    UP4NewArea* Form = NewObject<UP4NewArea>(FormPackage, TEXT("NA_Course"), RF_Public | RF_Standalone);
    Form->ShortName = TEXT("course");
    Form->DisplayName = TEXT("Terrain Course");
    Form->Levels.Add(Level.World);
    Form->Pikmin = {EP4AreaPikmin::Red, EP4AreaPikmin::Ice};
    Form->Treasures = 3;
    FAssetRegistryModule::AssetCreated(Form);
    ON_SCOPE_EXIT
    {
        FAssetRegistryModule::AssetDeleted(Form);
        Form->ClearFlags(RF_Public | RF_Standalone);
        FormPackage->SetDirtyFlag(false);
        FormPackage->MarkPendingKill();
    };

    FP4NewAreaPlan Plan;
    FString Error;
    if (!TestTrue(TEXT("The area plans: ") + Error, P4PlanNewArea(Form, RequestData.Mod, Plan, Error)) ||
        !TestEqual(TEXT("One build"), Plan.Builds.Num(), 1))
        return false;
    const FP4NewAreaBuild& Build = Plan.Builds[0];
    TestEqual(TEXT("The build is for area 5"), Build.Area, 5);
    TestTrue(TEXT("The build's scene is SD_Area005"), Build.Scene.EndsWith(TEXT("/SD_Area005.SD_Area005")));
    TestTrue(TEXT("The plan names the sublevel"), Build.Sublevels == TArray<FString>{GroundName});
    const FP4ExportAvailability Declared = P4ExportAssetAvailability(Form, RequestData.Mod);
    TestTrue(TEXT("Review declares the area: ") + Declared.Reason, Declared.Route == EP4ExportAssetRoute::CreatorContent);
    TestTrue(TEXT("The level is the area's"), P4IsNewAreaLevel(Level.World, Names.PackageRoot));
    TestTrue(TEXT("Its sublevel is the area's"), P4IsNewAreaLevel(Ground.World, Names.PackageRoot));
    const FP4ExportAvailability Shipped = P4ExportAssetAvailability(Level.World, RequestData.Mod);
    TestTrue(TEXT("Review ships the area's level whole: ") + Shipped.Reason,
        Shipped.Route == EP4ExportAssetRoute::CreatorLevel && Shipped.Reason.Contains(TEXT("area")));

    // What Review says of an incomplete form.
    auto Refused = [&](const TCHAR* What, TFunction<void()> Change, TFunction<void()> Undo)
    {
        Change();
        FP4NewAreaPlan Ignored;
        FString Why;
        TestFalse(What, P4PlanNewArea(Form, RequestData.Mod, Ignored, Why));
        TestFalse(FString(What) + TEXT(" says what to change"), Why.IsEmpty());
        Undo();
    };
    Refused(TEXT("An area without levels is refused"), [&] { Form->Levels.Reset(); }, [&] { Form->Levels.Add(Level.World); });
    Refused(TEXT("A sublevel not named for the area is refused"),
        [&] { Level.Stream(Names.PackageRoot / TEXT("Maps/Lighting")); },
        [&] { Level.World->RemoveStreamingLevel(Level.World->GetStreamingLevels().Last()); });
    Refused(TEXT("An area without a name is refused"), [&] { Form->DisplayName.Empty(); },
        [&] { Form->DisplayName = TEXT("Terrain Course"); });
    Refused(TEXT("An area offered in no menu is refused"), [&] { Form->bExplore = false; }, [&] { Form->bExplore = true; });

    FP4ExportRoot Root;
    Root.Path = FormName;
    RequestData.Roots.Add(Root);
    FP4ExportModResult Exported;
    if (!TestTrue(TEXT("The area exports from its form alone"), P4ExportMod(RequestData, Exported, Error)))
    {
        AddError(Error);
        for (const FString& Problem : Exported.Refused)
            AddError(Problem);
        return false;
    }
    TArray<FString> Expected{WorldName, GroundName, Build.ScenePackage, Build.CountsPackage};
    Expected.Sort();
    TArray<FString> Packages = Exported.Packages;
    Packages.Sort();
    TestTrue(TEXT("The levels and the build's scene and counts ship, and nothing else: ") + FString::Join(Packages, TEXT(", ")),
        Packages == Expected);
    const auto Manifest = ReadJson(Exported.Directory / TEXT("romfs/tsuchi/mods") / RequestData.Mod.Id / TEXT("mod.json"));
    if (!TestTrue(TEXT("The manifest is written"), Manifest.IsValid()))
        return false;
    TestFalse(TEXT("No game map loads the area"), Manifest->HasField(TEXT("maps")));
    const TSharedPtr<FJsonObject>* Maps = nullptr;
    const TSharedPtr<FJsonObject>* Entry = nullptr;
    if (!TestTrue(TEXT("The manifest declares new_maps"), Manifest->TryGetObjectField(TEXT("new_maps"), Maps)) ||
        !TestTrue(TEXT("The area is under its ID"), (*Maps)->TryGetObjectField(TEXT("course"), Entry)))
        return false;
    TestEqual(TEXT("The area's name"), (*Entry)->GetStringField(TEXT("name")), FString(TEXT("Terrain Course")));
    const TArray<TSharedPtr<FJsonValue>>* Builds = nullptr;
    if (TestTrue(TEXT("One build is declared"), (*Entry)->TryGetArrayField(TEXT("builds"), Builds) && Builds->Num() == 1))
    {
        const TSharedPtr<FJsonObject> First = (*Builds)[0]->AsObject();
        TestEqual(TEXT("The build names the level"), First->GetStringField(TEXT("world")), WorldName);
        TestEqual(TEXT("The build names the scene"), First->GetStringField(TEXT("scene")), Build.Scene);
    }
    const TArray<TSharedPtr<FJsonValue>>* Kinds = nullptr;
    TestTrue(TEXT("The area list shows red and ice Pikmin"), (*Entry)->TryGetArrayField(TEXT("pikmin"), Kinds) &&
        Kinds->Num() == 2 && (*Kinds)[1]->AsString() == TEXT("ice"));
    TestNull(TEXT("The generated scene is released after export"), FindPackage(nullptr, *Build.ScenePackage));
    return !HasAnyErrors();
}
#endif
