#if P4_MAPKIT_TESTS
#include "P4ExportDriverTestShared.h"
#include "P4NewArea.h"
#include "P4NewAreaAssets.h"
#include "P4GeneratedScene.h"
#include "P4PlacementExport.h"
#include "Engine/BlueprintGeneratedClass.h"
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
    // The quest that opens the area: a copy of the game's UnlockArea002 with both maps held whole.
    TestTrue(TEXT("Review says export writes the area's quest: ") + Declared.Reason, Declared.Reason.Contains(TEXT("quest")));
    const TSharedPtr<FJsonObject>* Tables = nullptr;
    const TSharedPtr<FJsonObject>* Quests = nullptr;
    const TSharedPtr<FJsonObject>* Quest = nullptr;
    if (TestTrue(TEXT("The manifest adds the area's quest to DT_QuestEtc"),
            Manifest->TryGetObjectField(TEXT("tables"), Tables) &&
            (*Tables)->TryGetObjectField(P4NewAreaQuestTablePath(), Quests) &&
            (*Quests)->TryGetObjectField(RequestData.Mod.Id + TEXT(":unlock_course_area005"), Quest)))
    {
        TestEqual(TEXT("The quest copies UnlockArea002"), (*Quest)->GetStringField(TEXT("from")), FString(TEXT("UnlockArea002")));
        const TSharedPtr<FJsonObject>* Waits = nullptr;
        const TSharedPtr<FJsonObject>* Ends = nullptr;
        double Area = 0, After = -1;
        TestTrue(TEXT("It waits for the quest the form names"),
            (*Quest)->TryGetObjectField(TEXT("JudgeEventNames"), Waits) &&
            (*Waits)->GetObjectField(TEXT("entries"))->Values.Num() == 1 &&
            (*Waits)->GetObjectField(TEXT("entries"))->TryGetNumberField(TEXT("Main_02_Kira_Child_01"), After) && After == 0);
        TestTrue(TEXT("It opens free area 5"),
            (*Quest)->TryGetObjectField(TEXT("EndEventNames"), Ends) &&
            (*Ends)->GetObjectField(TEXT("entries"))->Values.Num() == 1 &&
            (*Ends)->GetObjectField(TEXT("entries"))->TryGetNumberField(TEXT("UnlockArea"), Area) && Area == 5);
    }
    // An area built for two free areas gets no quest, as both would open.
    {
        const FString SecondName = Names.PackageRoot / TEXT("Maps/Area007_P");
        FAreaWorld Second(SecondName);
        Form->Levels.Add(Second.World);
        FP4NewAreaPlan Two;
        TestTrue(TEXT("The two-build area plans: ") + Error, P4PlanNewArea(Form, RequestData.Mod, Two, Error));
        TestTrue(TEXT("It has no quest, and says why"), !Two.Quests.Num() && Two.NoQuest.Contains(TEXT("more than one")));
        Form->Levels.Pop();
    }
    TestNull(TEXT("The generated scene is released after export"), FindPackage(nullptr, *Build.ScenePackage));
    return !HasAnyErrors();
}

namespace
{
// Whether the file holds Text, as the name table of a saved package holds a name.
bool FileNames(const FString& File, const FString& Text)
{
    TArray<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(Bytes, *File))
        return false;
    const FTCHARToUTF8 Utf8(*Text);
    const int32 Size = Utf8.Length();
    for (int32 At = 0; At + Size <= Bytes.Num(); ++At)
        if (FMemory::Memcmp(Bytes.GetData() + At, Utf8.Get(), Size) == 0)
            return true;
    return false;
}

// A game class at its game path: the project's, or a Blueprint of GActor made here, as the player's game has it.
struct FGameClassHere
{
    UClass* Class = nullptr;
    UBlueprint* Made = nullptr;
    UPackage* MadePackage = nullptr;
    FGameClassHere(UClass* GActor, const FString& Package, const TCHAR* Name)
    {
        if (FPackageName::DoesPackageExist(Package) || FindPackage(nullptr, *Package))
            Class = LoadObject<UClass>(nullptr, *(Package + TEXT(".") + Name + TEXT("_C")));
        else
        {
            MadePackage = CreatePackage(*Package);
            Made = FKismetEditorUtilities::CreateBlueprint(GActor, MadePackage, Name, BPTYPE_Normal,
                UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
            Class = Made ? *Made->GeneratedClass : nullptr;
        }
    }
    ~FGameClassHere()
    {
        if (!Made)
            return;
        Made->ClearFlags(RF_Public | RF_Standalone);
        MadePackage->SetDirtyFlag(false);
        MadePackage->MarkPendingKill();
    }
};

// Whether a placed object's AI component is a creature's.
bool IsCreature(const AActor* Actor)
{
    TInlineComponentArray<UActorComponent*> Components(Actor);
    for (const UActorComponent* Component : Components)
        for (const UClass* Class = Component ? Component->GetClass() : nullptr; Class; Class = Class->GetSuperClass())
            if (Class->GetName() == TEXT("TekiAIComponent"))
                return true;
    return false;
}
} // namespace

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

    const FString FormName = Names.PackageRoot / TEXT("Areas/NA_Placed");
    UPackage* FormPackage = CreatePackage(*FormName);
    UP4NewArea* Form = NewObject<UP4NewArea>(FormPackage, TEXT("NA_Placed"), RF_Public | RF_Standalone);
    Form->ShortName = TEXT("placed");
    Form->DisplayName = TEXT("Placed Course");
    Form->Levels.Add(Level.World);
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
    TestTrue(TEXT("The list has the Bulborb's row and the treasure's"),
        Exported.PlacementRows.Num() == 2 && BulborbRow && TreasureRow);
    if (BulborbRow && TreasureRow)
    {
        TestEqual(TEXT("The treasure's row counts for treasures"), TreasureRow->Kind, FString(TEXT("Otakara")));
        TestEqual(TEXT("The Bulborb's row counts for nothing, as the game's creature rows"), BulborbRow->Kind, FString());
    }
    const FString Counted = FString::Printf(TEXT("Area005_P counts for exploration: %s."),
        Creature ? TEXT("1 creatures, 1 treasures") : TEXT("1 treasures"));
    TestTrue(TEXT("Export tells the build's counts: ") + FString::Join(Exported.Told, TEXT(" | ")),
        Exported.Told.Contains(Counted));
    for (const FString& Package : {WorldName, ObjectsName, Build.ScenePackage, Build.CountsPackage})
        TestTrue(TEXT("Ships ") + Package, Exported.Packages.Contains(Package));
    TestFalse(TEXT("The Bulborb's class is the player's game's and does not ship"), Exported.Packages.Contains(ClassPackage));

    const auto Manifest = ReadJson(Exported.Directory / TEXT("romfs/tsuchi/mods") / RequestData.Mod.Id / TEXT("mod.json"));
    if (!TestTrue(TEXT("The manifest is written"), Manifest.IsValid()))
        return false;
    const TArray<TSharedPtr<FJsonValue>>* Maps = nullptr;
    if (TestTrue(TEXT("One maps entry gives the level its list"),
            Manifest->TryGetArrayField(TEXT("maps"), Maps) && Maps->Num() == 1))
    {
        const TSharedPtr<FJsonObject> Entry = (*Maps)[0]->AsObject();
        TestEqual(TEXT("The entry is the build's level"), Entry->GetStringField(TEXT("map")), WorldName);
        const TArray<TSharedPtr<FJsonValue>>* Lists = nullptr;
        TestTrue(TEXT("The entry names the list"), Entry->TryGetArrayField(TEXT("placements"), Lists) &&
            Lists->Num() == 1 && (*Lists)[0]->AsString() == List);
        TestFalse(TEXT("The entry loads no levels into the level"), Entry->HasField(TEXT("levels")));
    }
    TestTrue(TEXT("The manifest still declares the area"), Manifest->HasField(TEXT("new_maps")));

    // The saved level keeps the object, and the object is as it was.
    TestTrue(TEXT("The sublevel still holds the Bulborb"), Objects.World->PersistentLevel->Actors.Contains(Placed));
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
#endif
