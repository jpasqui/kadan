#if P4_MAPKIT_TESTS
#include "P4ExportDriverTestShared.h"
#include "P4NewArea.h"
#include "P4NewAreaAssets.h"
#include "P4GameNavigationTestSupport.h"
#include "P4GeneratedScene.h"
#include "P4PlacementExport.h"
#include "Components/ChildActorComponent.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/DataTable.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "GameFramework/WorldSettings.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/FileHelper.h"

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
    void StreamDynamic(const FString& Sublevel)
    {
        ULevelStreamingDynamic* Streaming = NewObject<ULevelStreamingDynamic>(World, NAME_None, RF_Transactional);
        Streaming->SetWorldAssetByPackageName(FName(*Sublevel));
        Streaming->SetShouldBeVisibleInEditor(true);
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
    Form->Level = Level.World;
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
    Refused(TEXT("An area without a level is refused"), [&] { Form->Level.Reset(); }, [&] { Form->Level = Level.World; });
    Refused(TEXT("A sublevel not named for the area is refused"),
        [&] { Level.Stream(Names.PackageRoot / TEXT("Maps/Lighting")); },
        [&] { Level.World->RemoveStreamingLevel(Level.World->GetStreamingLevels().Last()); });
    Refused(TEXT("An area without a name is refused"), [&] { Form->DisplayName.Empty(); },
        [&] { Form->DisplayName = TEXT("Terrain Course"); });
    Refused(TEXT("An area offered in no menu is refused"), [&] { Form->bExplore = false; }, [&] { Form->bExplore = true; });

    FP4ExportRoot Root;
    Root.Path = FormName;
    RequestData.Roots.Add(Root);
    // A level the game opens as a map brings its own navigation. Without the game's, Pikmin have none there.
    P4GameNavigationTest::FAgents GameAgents;
    {
        FP4ExportModResult None;
        FString Why;
        TestFalse(TEXT("An area whose level has no navigation of the game's is refused"),
            P4ExportMod(RequestData, None, Why));
        TestTrue(TEXT("The refusal says to set the level up: ") + Why, Why.Contains(TEXT("Set up level")));
    }
    if (!P4GameNavigationTest::Build(*this, Level.World))
        return false;
    FP4ExportModResult Exported;
    if (!TestTrue(TEXT("The area exports from its form alone"), P4ExportMod(RequestData, Exported, Error)))
    {
        AddError(Error);
        for (const FString& Problem : Exported.Refused)
            AddError(Problem);
        return false;
    }
    TArray<FString> Expected{WorldName, GroundName, Build.ScenePackage, Build.CountsPackage, Build.ListsPackage};
    Expected.Sort();
    TArray<FString> Packages = Exported.Packages;
    Packages.Sort();
    TestTrue(TEXT("The levels and the build's scene, counts and own list of placement lists ship, and nothing else: ") +
            FString::Join(Packages, TEXT(", ")),
        Packages == Expected);
    TestTrue(TEXT("Export says the level ships its navigation: ") + FString::Join(Exported.Told, TEXT(" | ")),
        Exported.Told.ContainsByPredicate([](const FString& Line)
            { return Line.Contains(TEXT("ships the navigation built in it")) && Line.Contains(TEXT("Pikmin")); }));
    TestFalse(TEXT("Export does not say a level of the mod's own keeps the game's navigation"),
        Exported.Told.ContainsByPredicate([](const FString& Line) { return Line.Contains(TEXT("keeps the game's navigation")); }));
    TestTrue(TEXT("Export says the area has no base, so where the player starts"),
        Exported.Told.ContainsByPredicate([](const FString& Line)
            { return Line.Contains(TEXT("Area005_P has no base")) && Line.Contains(TEXT("origin")); }));
    // The cooked level names that list. The game makes none of a map's placed objects while its World Settings name
    // no list, and Tsuchi then never gives the map the mod's. The creator's level keeps its own settings.
    TArray<uint8> CookedLevel;
    const FString CookedFile = RequestData.WorkDirectory / (RequestData.Mod.Id + TEXT(".export-work/cooked/Carrot4/Content")) /
        (WorldName.RightChop(6) + TEXT(".umap"));
    const FTCHARToUTF8 ListName(*Build.ListsPackage);
    bool NamesList = false;
    if (TestTrue(TEXT("The cooked level is in the export's work folder: ") + CookedFile,
            FFileHelper::LoadFileToArray(CookedLevel, *CookedFile)))
        for (int32 At = 0; At + ListName.Length() <= CookedLevel.Num() && !NamesList; ++At)
            NamesList = FMemory::Memcmp(CookedLevel.GetData() + At, ListName.Get(), ListName.Length()) == 0;
    TestTrue(TEXT("The cooked level names the build's own list of placement lists"), NamesList);
    {
        const AWorldSettings* Settings = Level.World->PersistentLevel->GetWorldSettings(false);
        FArrayProperty* Lists = Settings
            ? FindFProperty<FArrayProperty>(Settings->GetClass(), TEXT("ActorPlacementInfoListAssets")) : nullptr;
        TestTrue(TEXT("The creator's level names no list after the export"),
            Lists && FScriptArrayHelper(Lists, Lists->ContainerPtrToValuePtr<void>(Settings)).Num() == 0);
    }
    const auto Manifest = ReadJson(Exported.Directory / TEXT("romfs/tsuchi/mods") / RequestData.Mod.Id / TEXT("mod.json"));
    if (!TestTrue(TEXT("The manifest is written"), Manifest.IsValid()))
        return false;
    TestFalse(TEXT("No legacy maps section exists"), Manifest->HasField(TEXT("maps")));
    const TSharedPtr<FJsonObject>* Adds = nullptr;
    const TSharedPtr<FJsonObject>* Entry = nullptr;
    if (!TestTrue(TEXT("The manifest declares add"), Manifest->TryGetObjectField(TEXT("add"), Adds)) ||
        !TestTrue(TEXT("The area is under its ID"), (*Adds)->TryGetObjectField(TEXT("course"), Entry)))
        return false;
    TestEqual(TEXT("Entry kind is map"), (*Entry)->GetStringField(TEXT("kind")), FString(TEXT("map")));
    TestEqual(TEXT("The area's name"), (*Entry)->GetStringField(TEXT("name")), FString(TEXT("Terrain Course")));
    TestFalse(TEXT("The entry has no builds, which Tsuchi refuses"), (*Entry)->HasField(TEXT("builds")));
    TestEqual(TEXT("The entry names the level"), (*Entry)->GetStringField(TEXT("world")), WorldName);
    TestEqual(TEXT("The entry names the scene"), (*Entry)->GetStringField(TEXT("scene")), Build.Scene);
    const TArray<TSharedPtr<FJsonValue>>* Kinds = nullptr;
    TestTrue(TEXT("The area list shows red and ice Pikmin"), (*Entry)->TryGetArrayField(TEXT("pikmin"), Kinds) &&
        Kinds->Num() == 2 && (*Kinds)[1]->AsString() == TEXT("ice"));
    // The quest that opens the area: a copy of the game's UnlockArea002 with both maps held whole.
    TestTrue(TEXT("Review says export writes the area's quest: ") + Declared.Reason, Declared.Reason.Contains(TEXT("quest")));
    const TSharedPtr<FJsonObject>* Quest = nullptr;
    const TSharedPtr<FJsonObject>* QuestSet = nullptr;
    if (TestTrue(TEXT("The manifest adds the area's quest to DT_QuestEtc"),
            (*Adds)->TryGetObjectField(TEXT("row_") + RequestData.Mod.Id + TEXT(":unlock_course"), Quest) &&
            (*Quest)->GetStringField(TEXT("kind")) == TEXT("table_row") &&
            (*Quest)->GetObjectField(TEXT("to"))->GetStringField(TEXT("table")) == P4NewAreaQuestTablePath() &&
            (*Quest)->TryGetObjectField(TEXT("set"), QuestSet)))
    {
        TestEqual(TEXT("The quest copies UnlockArea002"), (*Quest)->GetStringField(TEXT("from")), FString(TEXT("UnlockArea002")));
        const TSharedPtr<FJsonObject>* Waits = nullptr;
        const TSharedPtr<FJsonObject>* Ends = nullptr;
        double After = -1;
        FString Area;
        TestTrue(TEXT("It waits for the quest the form names"),
            (*QuestSet)->TryGetObjectField(TEXT("JudgeEventNames"), Waits) &&
            (*Waits)->GetObjectField(TEXT("entries"))->Values.Num() == 1 &&
            (*Waits)->GetObjectField(TEXT("entries"))->TryGetNumberField(TEXT("Main_02_Kira_Child_01"), After) && After == 0);
        TestTrue(TEXT("It opens the area by its map's ID, for Tsuchi to put in the number it gave"),
            (*QuestSet)->TryGetObjectField(TEXT("EndEventNames"), Ends) &&
            (*Ends)->GetObjectField(TEXT("entries"))->Values.Num() == 1 &&
            (*Ends)->GetObjectField(TEXT("entries"))->TryGetStringField(TEXT("UnlockArea"), Area) &&
            Area == RequestData.Mod.Id + TEXT(":course"));
    }
    // A level named for a number the game has an area of is refused.
    {
        const FString TakenName = Names.PackageRoot / TEXT("Maps/Area006_P");
        FAreaWorld Taken(TakenName);
        Form->Level = Taken.World;
        FP4NewAreaPlan Refuse;
        FString Why;
        TestFalse(TEXT("A level for area 6 is refused"), P4PlanNewArea(Form, RequestData.Mod, Refuse, Why));
        TestTrue(TEXT("The refusal names the free numbers: ") + Why, Why.Contains(TEXT("13 to 31")));
        Form->Level = Level.World;
    }
    TestNull(TEXT("The generated scene is released after export"), FindPackage(nullptr, *Build.ScenePackage));
    return !HasAnyErrors();
}

// A gameplay object placed in a new area's Objects sublevel goes into the build level's own placement list, which a
// "maps" entry gives the level, so that the game saves what becomes of it. The cooked sublevel leaves it out; the
// saved one keeps it. A treasure's row counts for treasures, and the build's counts say what the list makes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ExportNewAreaPlacementsTest, "P4MapKit.Export.NewAreaPlacements",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ExportNewAreaPlacementsTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    UClass* GActor = P4GameClassNamed(TEXT("GActor"));
    if (!GActor)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    FP4ExportModRequest RequestData;
    FP4ModNames Names;
    if (!Request(*this, TEXT("test.newareaplaced"), TEXT("New area placements"), RequestData, Names))
        return false;

    // The game's Bulborb and a treasure of the game's (the persimmon).
    const FString ClassPackage = TEXT("/Game/Carrot4/Placeables/Teki/GKochappy");
    const FGameClassHere BulborbClass(GActor, ClassPackage, TEXT("GKochappy"));
    const FGameClassHere TreasureClass(GActor, TEXT("/Game/Carrot4/Placeables/Objects/Otakara/GOtaKaki"), TEXT("GOtaKaki"));
    UClass* Bulborb = BulborbClass.Class;
    if (!TestNotNull(TEXT("The Bulborb's class is there"), Bulborb) ||
        !TestNotNull(TEXT("The treasure's class is there"), TreasureClass.Class))
        return false;

    const FString WorldName = Names.PackageRoot / TEXT("Maps/Area005_P");
    const FString ObjectsName = Names.PackageRoot / TEXT("Maps/Sublevels/Area005_Objects");
    FAreaWorld Level(WorldName);
    FAreaWorld Objects(ObjectsName);
    if (!TestTrue(TEXT("The area's levels are created"), Level.World && Objects.World))
        return false;
    Level.Stream(ObjectsName);
    P4GameNavigationTest::FAgents GameAgents;
    if (!P4GameNavigationTest::Build(*this, Level.World))
        return false;
    FActorSpawnParameters Spawn;
    Spawn.Name = TEXT("P4AreaKochappy");
    const FTransform Place(FRotator(0.f, 90.f, 0.f), FVector(120.f, -40.f, 10.f));
    AActor* Placed = Objects.World->SpawnActor(Bulborb, &Place, Spawn);
    Spawn.Name = TEXT("P4AreaKaki");
    const FTransform TreasurePlace(FVector(300.f, 60.f, 10.f));
    AActor* Treasure = Objects.World->SpawnActor(TreasureClass.Class, &TreasurePlace, Spawn);
    if (!TestTrue(TEXT("Gameplay objects are placed in the Objects sublevel"),
            Placed && P4IsGameplayActor(Placed) && Treasure && P4IsGameplayActor(Treasure)))
        return false;
    const bool Creature = IsCreature(Placed);
    // The base's ship: an object with the game's PodAIComponent. The game places the player at the base as the world
    // starts, so the ship's row goes into a list the level names itself.
    const FString ShipPackage = TEXT("/Game/Carrot4/Placeables/Pod/GPod");
    const FGameClassHere ShipClass(GActor, ShipPackage, TEXT("GPod"));
    Spawn.Name = TEXT("P4AreaShip");
    const FTransform ShipPlace(FVector(-600.f, 200.f, 10.f));
    AActor* Ship = ShipClass.Class ? Objects.World->SpawnActor(ShipClass.Class, &ShipPlace, Spawn) : nullptr;
    UClass* PodAI = P4GameClassNamed(TEXT("PodAIComponent"));
    if (!TestTrue(TEXT("The ship is placed, and the project has the game's pod component"), Ship && PodAI))
        return false;
    if (!P4IsBaseObject(Ship))
    {
        UActorComponent* Pod = NewObject<UActorComponent>(Ship, PodAI, TEXT("P4AreaPodAI"));
        Ship->AddInstanceComponent(Pod);
        Pod->RegisterComponent();
    }
    TestTrue(TEXT("The ship is one of a base's objects, and the treasure is not"),
        P4IsBaseObject(Ship) && !P4IsBaseObject(Treasure) && !P4IsBaseObject(Placed));
    // A part the Bulborb's own component makes (a child actor), as a gate's pillars are: the game makes it again when
    // it places the Bulborb, so it is no row of its own.
    UChildActorComponent* PartOwner = NewObject<UChildActorComponent>(Placed, TEXT("P4AreaPart"));
    PartOwner->SetupAttachment(Placed->GetRootComponent());
    Placed->AddInstanceComponent(PartOwner);
    PartOwner->SetChildActorClass(TreasureClass.Class);
    PartOwner->RegisterComponent();
    AActor* Part = PartOwner->GetChildActor();
    if (!TestTrue(TEXT("The Bulborb has a gameplay object as a part of its own"),
            Part && P4IsGameplayActor(Part) && Part->GetParentActor() == Placed))
        return false;
    const FString PartName = Part->GetName();

    const FString FormName = Names.PackageRoot / TEXT("Areas/NA_Placed");
    UPackage* FormPackage = CreatePackage(*FormName);
    UP4NewArea* Form = NewObject<UP4NewArea>(FormPackage, TEXT("NA_Placed"), RF_Public | RF_Standalone);
    Form->ShortName = TEXT("placed");
    Form->DisplayName = TEXT("Placed Course");
    Form->Level = Level.World;
    Form->Pikmin = {EP4AreaPikmin::Red};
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
    const FP4ExportAvailability Shipped = P4ExportAssetAvailability(Objects.World, RequestData.Mod);
    TestTrue(TEXT("Review ships the sublevel with its gameplay object: ") + Shipped.Reason,
        Shipped.Route == EP4ExportAssetRoute::CreatorLevel && Shipped.Reason.Contains(TEXT("placement list")));

    FP4ExportRoot Root;
    Root.Path = FormName;
    RequestData.Roots.Add(Root);
    FP4ExportModResult Exported;
    if (!TestTrue(TEXT("The area exports with its gameplay object"), P4ExportMod(RequestData, Exported, Error)))
    {
        AddError(Error);
        for (const FString& Problem : Exported.Refused)
            AddError(Problem);
        return false;
    }
    const FString List = FPackageName::GetLongPackagePath(Build.ScenePackage) / TEXT("Placements/Area005_P_Objects");
    TestTrue(TEXT("The level's placement list ships: ") + FString::Join(Exported.Placements, TEXT(", ")),
        Exported.Placements == TArray<FString>{List});
    const FP4PlacementRow* BulborbRow = Exported.PlacementRows.FindByPredicate(
        [](const FP4PlacementRow& Row) { return Row.Actor == TEXT("P4AreaKochappy"); });
    const FP4PlacementRow* TreasureRow = Exported.PlacementRows.FindByPredicate(
        [](const FP4PlacementRow& Row) { return Row.Actor == TEXT("P4AreaKaki"); });
    const FP4PlacementRow* ShipRow = Exported.PlacementRows.FindByPredicate(
        [](const FP4PlacementRow& Row) { return Row.Actor == TEXT("P4AreaShip"); });
    TestTrue(TEXT("The rows are the Bulborb's, the treasure's and the ship's, and the Bulborb's part has none"),
        Exported.PlacementRows.Num() == 3 && BulborbRow && TreasureRow && ShipRow &&
            !Exported.PlacementRows.ContainsByPredicate([&](const FP4PlacementRow& Row) { return Row.Actor == PartName; }));
    // The list is the level's own: the cooked list of placement lists names it, so the game makes its objects as the
    // world starts, the base among them. Tsuchi gives nothing, so there is no list of lists of Tsuchi's shape.
    TestTrue(TEXT("Every row is in the level's own list"),
        ShipRow && ShipRow->bOwnList && BulborbRow && BulborbRow->bOwnList && TreasureRow && TreasureRow->bOwnList);
    TestTrue(TEXT("The level's own list ships"), Exported.Packages.Contains(List));
    TestFalse(TEXT("No list of lists for Tsuchi ships"), Exported.Packages.ContainsByPredicate(
        [](const FString& Package) { return Package.EndsWith(TEXT("Area005_P_Placements")); }));
    TestTrue(TEXT("Export says the objects are in the level's own list"), Exported.Told.ContainsByPredicate(
        [](const FString& Line) { return Line.Contains(TEXT("3 gameplay objects are in the level's own placement list")); }));
    {
        const FString Cooked = RequestData.WorkDirectory / (RequestData.Mod.Id + TEXT(".export-work/cooked/Carrot4/Content"));
        const auto File = [&](const FString& Package) { return Cooked / (Package.RightChop(6) + TEXT(".uasset")); };
        TestTrue(TEXT("The cooked list of placement lists names the level's own list"),
            FileNames(File(Build.ListsPackage), TEXT("Area005_P_Objects")));
        TestTrue(TEXT("The list places the ship"), FileNames(File(List), ShipPackage));
        TestTrue(TEXT("The list places the Bulborb"), FileNames(File(List), ClassPackage));
    }
    TestFalse(TEXT("With a base, export does not say the area has none"),
        Exported.Told.ContainsByPredicate([](const FString& Line) { return Line.Contains(TEXT("has no base")); }));
    if (BulborbRow && TreasureRow)
    {
        TestEqual(TEXT("The treasure's row counts for treasures"), TreasureRow->Kind, FString(TEXT("Otakara")));
        TestEqual(TEXT("The Bulborb's row counts for nothing, as the game's creature rows"), BulborbRow->Kind, FString());
    }
    const FString Counted = FString::Printf(TEXT("Area005_P counts for exploration: %s."),
        Creature ? TEXT("1 creatures, 1 treasures") : TEXT("1 treasures"));
    TestTrue(TEXT("Export tells the build's counts: ") + FString::Join(Exported.Told, TEXT(" | ")),
        Exported.Told.Contains(Counted));
    for (const FString& Package : {WorldName, ObjectsName, Build.ScenePackage, Build.CountsPackage, Build.ListsPackage})
        TestTrue(TEXT("Ships ") + Package, Exported.Packages.Contains(Package));
    TestFalse(TEXT("The Bulborb's class is the player's game's and does not ship"), Exported.Packages.Contains(ClassPackage));

    const auto Manifest = ReadJson(Exported.Directory / TEXT("romfs/tsuchi/mods") / RequestData.Mod.Id / TEXT("mod.json"));
    if (!TestTrue(TEXT("The manifest is written"), Manifest.IsValid()))
        return false;
    TestFalse(TEXT("No legacy maps section exists"), Manifest->HasField(TEXT("maps")));
    const TSharedPtr<FJsonObject>* PlacedAdds = nullptr;
    TestTrue(TEXT("The manifest still declares the area under add"),
        Manifest->TryGetObjectField(TEXT("add"), PlacedAdds) && (*PlacedAdds)->Values.Num() == 1);

    // The cooked sublevel has neither the placed objects nor the part.
    {
        const FString CookedObjects = RequestData.WorkDirectory /
            (RequestData.Mod.Id + TEXT(".export-work/cooked/Carrot4/Content")) / (ObjectsName.RightChop(6) + TEXT(".umap"));
        TestTrue(TEXT("The cooked sublevel is in the export's work folder: ") + CookedObjects,
            IFileManager::Get().FileExists(*CookedObjects));
        TestFalse(TEXT("The cooked sublevel leaves the Bulborb out"), FileNames(CookedObjects, TEXT("P4AreaKochappy")));
        TestFalse(TEXT("The cooked sublevel leaves the Bulborb's part out"), FileNames(CookedObjects, PartName));
        TestFalse(TEXT("The cooked sublevel leaves the ship out"), FileNames(CookedObjects, TEXT("P4AreaShip")));
    }
    // The saved level keeps the object, and the object is as it was.
    TestTrue(TEXT("The sublevel still holds the Bulborb"), Objects.World->PersistentLevel->Actors.Contains(Placed));
    TestTrue(TEXT("The sublevel still holds the Bulborb's part"), Objects.World->PersistentLevel->Actors.Contains(Part));
    TestFalse(TEXT("The part is not left transient"), Part->HasAnyFlags(RF_Transient));
    TestFalse(TEXT("The Bulborb is not left transient"), Placed->HasAnyFlags(RF_Transient));
    TestFalse(TEXT("Its components are not left transient"),
        Placed->GetRootComponent() && Placed->GetRootComponent()->HasAnyFlags(RF_Transient));

    // A save made inside the scope leaves the object out; one made outside it does not.
    const FString Scratch = FPaths::ProjectSavedDir() / TEXT("P4MapKit/NewAreaPlacements");
    const FString Without = Scratch / TEXT("Without.umap"), With = Scratch / TEXT("With.umap");
    IFileManager::Get().MakeDirectory(*Scratch, true);
    UPackage* ObjectsPackage = Objects.World->GetOutermost();
    bool SavedWithout = false;
    {
        FP4LeaveOutOfSave Leave({Placed});
        SavedWithout = UPackage::SavePackage(ObjectsPackage, Objects.World, RF_Standalone, *Without, GError, nullptr,
            false, true, SAVE_NoError | SAVE_KeepDirty);
    }
    const bool SavedWith = UPackage::SavePackage(ObjectsPackage, Objects.World, RF_Standalone, *With, GError, nullptr,
        false, true, SAVE_NoError | SAVE_KeepDirty);
    if (TestTrue(TEXT("The sublevel saves both ways"), SavedWithout && SavedWith))
    {
        TestTrue(TEXT("Saved outside the scope, the level holds the Bulborb"), FileNames(With, TEXT("P4AreaKochappy")));
        TestFalse(TEXT("Saved inside the scope, the level leaves it out"), FileNames(Without, TEXT("P4AreaKochappy")));
    }
    IFileManager::Get().DeleteDirectory(*Scratch, false, true);
    TestFalse(TEXT("The scope leaves the Bulborb as it was"), Placed->HasAnyFlags(RF_Transient));
    ObjectsPackage->SetDirtyFlag(false);
    return !HasAnyErrors();
}

// An area with nights: its objects go into a list for day and night, one for the day and one for the night, by their
// sublevels' names. The first is the level's own, which the game reads itself. The story's "maps" entry gives the
// day's and the night's entry the night's. The
// night's objects count for nothing and come back every night, no two rows share a number, and the nights' starting
// Pikmin are rows of the area's own table.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ExportNewAreaNightsTest, "P4MapKit.Export.NewAreaNights",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ExportNewAreaNightsTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    UClass* GActor = P4GameClassNamed(TEXT("GActor"));
    if (!GActor || !P4GameStructNamed(TEXT("PresetPikminDataTable")))
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    FP4ExportModRequest RequestData;
    FP4ModNames Names;
    if (!Request(*this, TEXT("test.newareanights"), TEXT("New area nights"), RequestData, Names))
        return false;
    const FGameClassHere TreasureClass(GActor, TEXT("/Game/Carrot4/Placeables/Objects/Otakara/GOtaKaki"), TEXT("GOtaKaki"));
    if (!TestNotNull(TEXT("The treasure's class is there"), TreasureClass.Class))
        return false;

    const FString WorldName = Names.PackageRoot / TEXT("Maps/Area005_P");
    const FString Sublevels = Names.PackageRoot / TEXT("Maps/Sublevels/Area005_Objects");
    FAreaWorld Level(WorldName), Both(Sublevels), Day(Sublevels + TEXT("_Day")), Night(Sublevels + TEXT("_Night"));
    if (!TestTrue(TEXT("The area's levels are created"), Level.World && Both.World && Day.World && Night.World))
        return false;
    P4GameNavigationTest::FAgents GameAgents;
    if (!P4GameNavigationTest::Build(*this, Level.World))
        return false;
    for (const TCHAR* Part : {TEXT(""), TEXT("_Day"), TEXT("_Night")})
        Level.Stream(Sublevels + Part);
    // The same name in each sublevel, as a copied sublevel has: the rows' numbers still differ.
    FActorSpawnParameters Spawn;
    Spawn.Name = TEXT("P4AreaKaki");
    const FTransform Place(FVector(300.f, 60.f, 10.f));
    AActor* ByBoth = Both.World->SpawnActor(TreasureClass.Class, &Place, Spawn);
    AActor* ByDay = Day.World->SpawnActor(TreasureClass.Class, &Place, Spawn);
    AActor* AtNight = Night.World->SpawnActor(TreasureClass.Class, &Place, Spawn);
    if (!TestTrue(TEXT("A gameplay object is placed in each sublevel"),
            ByBoth && ByDay && AtNight && P4IsGameplayActor(AtNight)))
        return false;

    const FString FormName = Names.PackageRoot / TEXT("Areas/NA_Nights");
    UPackage* FormPackage = CreatePackage(*FormName);
    UP4NewArea* Form = NewObject<UP4NewArea>(FormPackage, TEXT("NA_Nights"), RF_Public | RF_Standalone);
    Form->ShortName = TEXT("nights");
    Form->DisplayName = TEXT("Night Course");
    Form->Level = Level.World;
    Form->Nights.SetNum(2);
    Form->Nights[1].StartingPikmin.Glow = 25;
    Form->Nights[1].Difficulty = 4;
    Form->Nights[1].MaxPoints = 250;
    Form->CampName = TEXT("Riverside");
    FAssetRegistryModule::AssetCreated(Form);
    ON_SCOPE_EXIT
    {
        FAssetRegistryModule::AssetDeleted(Form);
        Form->ClearFlags(RF_Public | RF_Standalone);
        FormPackage->SetDirtyFlag(false);
        FormPackage->MarkPendingKill();
    };
    TestTrue(TEXT("A night starts with ten Glow Pikmin and no others"),
        Form->Nights[0].StartingPikmin.Glow == 10 && Form->Nights[0].StartingPikmin.Total() == 10);

    FP4NewAreaPlan Plan;
    FString Error;
    if (!TestTrue(TEXT("The area plans: ") + Error, P4PlanNewArea(Form, RequestData.Mod, Plan, Error)) ||
        !TestEqual(TEXT("One build"), Plan.Builds.Num(), 1))
        return false;
    const FP4NewAreaBuild& Build = Plan.Builds[0];
    TestTrue(TEXT("The nights' table is the area's own"), Build.NightsPackage.EndsWith(TEXT("/DT_Area005_Nights")));
    const FString NightsTable = Build.NightsPackage + TEXT(".DT_Area005_Nights");
    {
        FP4NewAreaPlan Ignored;
        FString Why;
        Form->Nights[0].StartingPikmin.Glow = 0;
        TestFalse(TEXT("A night without Pikmin is refused"), P4PlanNewArea(Form, RequestData.Mod, Ignored, Why));
        Form->Nights[0].StartingPikmin.Glow = 10;
        Form->Nights[0].MaxPoints = 0;
        TestFalse(TEXT("A night without points is refused"), P4PlanNewArea(Form, RequestData.Mod, Ignored, Why));
        Form->Nights[0].MaxPoints = 250;
        Form->Nights.SetNum(4);
        TestFalse(TEXT("A fourth night is refused"), P4PlanNewArea(Form, RequestData.Mod, Ignored, Why));
        Form->Nights.SetNum(2);
    }

    // The table's rows, as Tsuchi reads them: the first base, points, and all ten colors for both players.
    {
        FP4NewAreaAssets Assets;
        if (TestTrue(TEXT("The area's assets are made: ") + Error, Assets.Create(Plan, 8626647386ull, Error)))
        {
            UDataTable* Table = FindObject<UDataTable>(nullptr, *NightsTable);
            TArray<TSharedPtr<FJsonValue>> Rows;
            if (TestNotNull(TEXT("The nights' table is made"), Table) &&
                TestTrue(TEXT("It reads back with a row for each night"),
                    FJsonSerializer::Deserialize(
                        TJsonReaderFactory<>::Create(UP4AuthoringTools::NativeTableRowsJson(Table)), Rows) &&
                        Rows.Num() == 2))
            {
                const TSharedPtr<FJsonObject> Second = Rows[1]->AsObject();
                TestEqual(TEXT("The second row's name"), Second->GetStringField(TEXT("Name")), FString(TEXT("Night2")));
                TestEqual(TEXT("It starts at the first base"), int32(Second->GetNumberField(TEXT("NightStartCampId"))), 0);
                TestEqual(TEXT("It gives the form's points"), int32(Second->GetNumberField(TEXT("MaxNightPoint"))), 250);
                // Only the first player starts with Pikmin, as in the game's own nights.
                for (const TCHAR* Player : {TEXT("FollowPikminNum1p"), TEXT("FollowPikminNum2p")})
                {
                    const TArray<TSharedPtr<FJsonValue>>* Colors = nullptr;
                    int32 Total = 0;
                    if (TestTrue(FString(Player) + TEXT(" has all ten colors"),
                            Second->TryGetArrayField(Player, Colors) && Colors->Num() == 10))
                        for (const TSharedPtr<FJsonValue>& Color : *Colors)
                            for (const TSharedPtr<FJsonValue>& Count : Color->AsArray()[1]->AsObject()->GetArrayField(TEXT("Num")))
                                Total += int32(Count->AsNumber());
                    TestEqual(FString(Player) + TEXT(" starts with its Pikmin"), Total,
                        FString(Player).Contains(TEXT("1p")) ? 25 : 0);
                }
            }
        }
        Assets.Release();
    }

    // A night list's objects come back every night. A list for the day leaves them as before.
    for (const bool Nightly : {false, true})
    {
        FP4PlacementList List;
        if (TestTrue(TEXT("A list is made: ") + Error,
                P4BuildPlacementList(RequestData.Mod.Id, Names.PackageRoot / TEXT("Check"), WorldName, {AtNight}, List, Error,
                    !Nightly, Nightly ? TEXT("_Night") : TEXT(""), Nightly)))
            TestEqual(TEXT("Only a night's object comes back every time"),
                UP4AuthoringTools::NativeAssetValuesJson(List.Asset.Get()).Contains(TEXT("AlwaysRebirth")), Nightly);
        P4ReleasePlacementList(List);
    }

    FP4ExportRoot Root;
    Root.Path = FormName;
    RequestData.Roots.Add(Root);
    FP4ExportModResult Exported;
    if (!TestTrue(TEXT("The area exports with its nights"), P4ExportMod(RequestData, Exported, Error)))
    {
        AddError(Error);
        for (const FString& Problem : Exported.Refused)
            AddError(Problem);
        return false;
    }
    const FString List = FPackageName::GetLongPackagePath(Build.ScenePackage) / TEXT("Placements/Area005_P_Objects");
    TArray<FString> Made = Exported.Placements;
    Made.Sort();
    TestTrue(TEXT("The area has three lists: ") + FString::Join(Made, TEXT(", ")),
        Made == TArray<FString>{List, List + TEXT("_Day"), List + TEXT("_Night")});
    TSet<uint64> Numbers;
    for (const FP4PlacementRow& Row : Exported.PlacementRows)
        Numbers.Add(Row.Id);
    TestTrue(TEXT("Each object has a row with a number of its own"),
        Exported.PlacementRows.Num() == 3 && Numbers.Num() == 3);
    int32 OwnRows = 0;
    for (const FP4PlacementRow& Row : Exported.PlacementRows)
        OwnRows += Row.bOwnList ? 1 : 0;
    TestEqual(TEXT("The object for day and night is in the level's own list, and the other two are not"), OwnRows, 1);
    {
        const FString Lists = RequestData.WorkDirectory / (RequestData.Mod.Id + TEXT(".export-work/cooked/Carrot4/Content")) /
            (Build.ListsPackage.RightChop(6) + TEXT(".uasset"));
        TestTrue(TEXT("The cooked list of placement lists names the list for day and night"),
            FileNames(Lists, TEXT("Area005_P_Objects")));
        TestFalse(TEXT("It names neither the day's list nor the night's"),
            FileNames(Lists, TEXT("Area005_P_Objects_Day")) || FileNames(Lists, TEXT("Area005_P_Objects_Night")));
    }
    TestTrue(TEXT("The night's treasure does not count for exploration: ") + FString::Join(Exported.Told, TEXT(" | ")),
        Exported.Told.Contains(TEXT("Area005_P counts for exploration: 2 treasures.")));
    TestTrue(TEXT("The nights' table ships"), Exported.Packages.Contains(Build.NightsPackage));

    const auto Manifest = ReadJson(Exported.Directory / TEXT("romfs/tsuchi/mods") / RequestData.Mod.Id / TEXT("mod.json"));
    if (!TestTrue(TEXT("The manifest is written"), Manifest.IsValid()))
        return false;
    const TSharedPtr<FJsonObject>* NightAdds = nullptr;
    if (TestTrue(TEXT("The manifest has add entries for day placements, night placements, and the area"),
            Manifest->TryGetObjectField(TEXT("add"), NightAdds)))
    {
        bool FoundDay = false, FoundNight = false;
        for (const auto& Pair : (*NightAdds)->Values)
        {
            const TSharedPtr<FJsonObject>* E = nullptr; const TSharedPtr<FJsonObject>* To = nullptr;
            FString Kind, Map, Pkg, Mode;
            if (!Pair.Value.IsValid() || !Pair.Value->TryGetObject(E) || !(*E)->TryGetStringField(TEXT("kind"), Kind) ||
                Kind != TEXT("placements") || !(*E)->TryGetObjectField(TEXT("to"), To) ||
                !(*To)->TryGetStringField(TEXT("map"), Map) || Map != WorldName || !(*E)->TryGetStringField(TEXT("package"), Pkg))
                continue;
            const bool HasMode = (*To)->TryGetStringField(TEXT("mode"), Mode);
            if (!HasMode && Pkg == List + TEXT("_Day")) FoundDay = true;
            if (HasMode && Mode == TEXT("night") && Pkg == List + TEXT("_Night")) FoundNight = true;
        }
        TestTrue(TEXT("The story gets the day's list with no mode"), FoundDay);
        TestTrue(TEXT("The night gets its own list with mode night"), FoundNight);
    }
    const TSharedPtr<FJsonObject>* Entry = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Nights = nullptr;
    if (TestTrue(TEXT("The area declares both nights"),
            NightAdds != nullptr &&
                (*NightAdds)->TryGetObjectField(TEXT("nights"), Entry) &&
                (*Entry)->GetStringField(TEXT("kind")) == TEXT("map") &&
                (*Entry)->TryGetArrayField(TEXT("night"), Nights) && Nights->Num() == 2))
    {
        const TSharedPtr<FJsonObject> Second = (*Nights)[1]->AsObject();
        TestEqual(TEXT("A night names the area's table"), Second->GetStringField(TEXT("preset")), NightsTable);
        TestEqual(TEXT("A night names its row"), Second->GetStringField(TEXT("row")), FString(TEXT("Night2")));
        TestEqual(TEXT("A night has its difficulty"), int32(Second->GetNumberField(TEXT("difficulty"))), 4);
        TestEqual(TEXT("The base has its name"), (*Entry)->GetStringField(TEXT("camp_name")), FString(TEXT("Riverside")));
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ExportPlacementCountsTest, "P4MapKit.Export.PlacementCounts",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ExportPlacementCountsTest::RunTest(const FString&)
{
    UClass* CountsClass = P4GameClassNamed(TEXT("ActorPlacedNumAsset"));
    if (!CountsClass)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    UObject* Counts = NewObject<UObject>(GetTransientPackage(), CountsClass);
    FString Error;
    const TMap<FString, int32> Of{{TEXT("Otakara"), 2}, {TEXT("TekiDay"), 5}};
    if (!TestTrue(TEXT("The counts are written: ") + Error, P4WriteCounts(Counts, 8626647386ull, Of, Error)))
        return false;
    TSharedPtr<FJsonObject> Values;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(UP4AuthoringTools::NativeAssetValuesJson(Counts)), Values);
    const TSharedPtr<FJsonObject>* Info = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
    if (!TestTrue(TEXT("The counts read back"), Values.IsValid() &&
            Values->TryGetObjectField(TEXT("ActorPlacedNumInfo"), Info) &&
            (*Info)->TryGetArrayField(TEXT("ExploreRateActorNum"), Entries)))
        return false;
    TMap<FString, int32> Read;
    for (const TSharedPtr<FJsonValue>& Entry : *Entries)
    {
        const TArray<TSharedPtr<FJsonValue>>& Pair = Entry->AsArray();
        if (Pair.Num() == 2)
        {
            FString Name = Pair[0]->AsString();
            Name.Split(TEXT("::"), nullptr, &Name);
            Read.Add(Name, int32(Pair[1]->AsNumber()));
        }
    }
    TestEqual(TEXT("Every category of the game's is there"), Read.Num(), 8);
    TestEqual(TEXT("Treasures"), Read.FindRef(TEXT("Otakara")), 2);
    TestEqual(TEXT("Creatures"), Read.FindRef(TEXT("TekiDay")), 5);
    TestTrue(TEXT("The others are 0"), Read.Contains(TEXT("Kinkai")) && Read.FindRef(TEXT("Kinkai")) == 0 &&
        Read.FindRef(TEXT("Survivor")) == 0);
    TestFalse(TEXT("A category the game does not have is refused"),
        P4WriteCounts(Counts, 8626647386ull, {{TEXT("Bogus"), 1}}, Error));
    return !HasAnyErrors();
}

// Stock-matching New Area layout: when Objects is streamed as LevelStreamingDynamic (bShouldBeLoaded=false,
// bShouldBeVisible=false), its gameplay actors go into the AP_* placement list AND stay inside the cooked
// Objects.umap (matching stock maps), while a gameplay actor placed inside AlwaysLoaded Ground is still stripped
// from the cooked Ground.umap so nothing spawns twice.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ExportNewAreaDynamicObjectsRetainedTest,
    "P4MapKit.Export.NewAreaDynamicObjectsRetained",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ExportNewAreaDynamicObjectsRetainedTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    UClass* GActor = P4GameClassNamed(TEXT("GActor"));
    if (!GActor)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    FP4ExportModRequest RequestData;
    FP4ModNames Names;
    if (!Request(*this, TEXT("test.newareadyn"), TEXT("New area dynamic"), RequestData, Names))
        return false;

    const FGameClassHere BulborbClass(GActor, TEXT("/Game/Carrot4/Placeables/Teki/GKochappy"), TEXT("GKochappy"));
    const FGameClassHere TreasureClass(GActor, TEXT("/Game/Carrot4/Placeables/Objects/Otakara/GOtaKaki"), TEXT("GOtaKaki"));
    if (!TestNotNull(TEXT("Bulborb class"), BulborbClass.Class) ||
        !TestNotNull(TEXT("Treasure class"), TreasureClass.Class))
        return false;

    const FString WorldName = Names.PackageRoot / TEXT("Maps/Area005_P");
    const FString GroundName = Names.PackageRoot / TEXT("Maps/Sublevels/Area005_Ground");
    const FString ObjectsName = Names.PackageRoot / TEXT("Maps/Sublevels/Area005_Objects");
    FAreaWorld Level(WorldName);
    FAreaWorld Ground(GroundName);
    FAreaWorld Objects(ObjectsName);
    if (!TestTrue(TEXT("Area levels created"), Level.World && Ground.World && Objects.World))
        return false;
    Level.Stream(GroundName);
    Level.StreamDynamic(ObjectsName);
    P4GameNavigationTest::FAgents GameAgents;
    if (!P4GameNavigationTest::Build(*this, Level.World))
        return false;

    FActorSpawnParameters Spawn;
    Spawn.Name = TEXT("P4DynKochappy");
    const FTransform DynPlace(FVector(120.f, -40.f, 10.f));
    AActor* DynBulborb = Objects.World->SpawnActor(BulborbClass.Class, &DynPlace, Spawn);
    Spawn.Name = TEXT("P4GroundKaki");
    const FTransform GroundPlace(FVector(300.f, 60.f, 10.f));
    AActor* GroundTreasure = Ground.World->SpawnActor(TreasureClass.Class, &GroundPlace, Spawn);
    if (!TestTrue(TEXT("Gameplay actors placed"), DynBulborb && GroundTreasure))
        return false;

    const FString FormName = Names.PackageRoot / TEXT("Areas/NA_Dyn");
    UPackage* FormPackage = CreatePackage(*FormName);
    UP4NewArea* Form = NewObject<UP4NewArea>(FormPackage, TEXT("NA_Dyn"), RF_Public | RF_Standalone);
    Form->ShortName = TEXT("dyn");
    Form->DisplayName = TEXT("Dynamic Course");
    Form->Level = Level.World;
    Form->Pikmin = {EP4AreaPikmin::Red};
    FAssetRegistryModule::AssetCreated(Form);
    ON_SCOPE_EXIT
    {
        FAssetRegistryModule::AssetDeleted(Form);
        Form->ClearFlags(RF_Public | RF_Standalone);
        FormPackage->SetDirtyFlag(false);
        FormPackage->MarkPendingKill();
    };

    FP4ExportRoot Root;
    Root.Path = FormName;
    RequestData.Roots.Add(Root);
    FP4ExportModResult Exported;
    FString Error;
    if (!TestTrue(TEXT("Dynamic new area exports: ") + Error, P4ExportMod(RequestData, Exported, Error)))
    {
        AddError(Error);
        for (const FString& Problem : Exported.Refused)
            AddError(Problem);
        return false;
    }

    TestTrue(TEXT("Placement list contains Bulborb from Dynamic Objects"),
        Exported.PlacementRows.ContainsByPredicate([](const FP4PlacementRow& Row) { return Row.Actor == TEXT("P4DynKochappy"); }));
    TestTrue(TEXT("Placement list contains Treasure from AlwaysLoaded Ground"),
        Exported.PlacementRows.ContainsByPredicate([](const FP4PlacementRow& Row) { return Row.Actor == TEXT("P4GroundKaki"); }));

    const FString CookedBase = RequestData.WorkDirectory /
        (RequestData.Mod.Id + TEXT(".export-work/cooked/Carrot4/Content"));
    const FString CookedObjects = CookedBase / (ObjectsName.RightChop(6) + TEXT(".umap"));
    const FString CookedGround = CookedBase / (GroundName.RightChop(6) + TEXT(".umap"));
    TestTrue(TEXT("Cooked LevelStreamingDynamic Objects.umap retains its Bulborb (matching stock)"),
        FileNames(CookedObjects, TEXT("P4DynKochappy")));
    TestFalse(TEXT("Cooked AlwaysLoaded Ground.umap still strips its Treasure to prevent duplicate spawns"),
        FileNames(CookedGround, TEXT("P4GroundKaki")));
    return !HasAnyErrors();
}
#endif
