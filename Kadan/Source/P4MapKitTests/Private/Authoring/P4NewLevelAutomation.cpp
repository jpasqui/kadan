#if P4_MAPKIT_TESTS
#include "P4NewLevel.h"
#include "P4DandoriStage.h"
#include "Engine/DirectionalLight.h"
#include "P4ExportNavigation.h"
#include "P4GameLighting.h"
#include "P4GameNames.h"
#include "P4GameNavigationTestSupport.h"
#include "P4GroundTypes.h"
#include "P4ModDescriptor.h"
#include "P4NativeConstructionPreview.h"
#include "P4NewArea.h"
#include "P4NewCave.h"
#include "P4PlacementExport.h"
#include "P4MapKitCore/new_level.h"
#include "P4MapKitCore/placement_params.h"
#include "AssetRegistryModule.h"
#include "CollisionQueryParams.h"
#include "Components/LightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Blueprint.h"
#include "Engine/DataTable.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/PointLight.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "LightingBuildOptions.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/SWindow.h"

namespace
{
bool InProject(const FString& Path)
{
    return LoadObject<UObject>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet) != nullptr;
}

// A Blueprint at the path of a game class, or a data asset/object stand-in for another of the game's objects, made
// here when the project lacks it.
struct FStandIn
{
    UBlueprint* Made = nullptr;
    UObject* Object = nullptr;
    UPackage* Package = nullptr;
    FStandIn(const FString& ClassPath, UClass* Parent, bool DataObject = false)
    {
        const FString PackageName = FPackageName::ObjectPathToPackageName(ClassPath);
        if (InProject(ClassPath) || !Parent)
            return;
        Package = CreatePackage(*PackageName);
        if (DataObject)
        {
            Object = NewObject<UObject>(Package, Parent, FName(*FPackageName::GetShortName(PackageName)),
                RF_Public | RF_Standalone);
        }
        else
        {
            Made = FKismetEditorUtilities::CreateBlueprint(Parent, Package, FName(*FPackageName::GetShortName(PackageName)),
                BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
        }
    }
    ~FStandIn()
    {
        if (!Made && !Object)
            return;
        if (Made)
            Made->ClearFlags(RF_Public | RF_Standalone);
        if (Object)
            Object->ClearFlags(RF_Public | RF_Standalone);
        // Off the game's path: a later test would find this class there until it is collected, and saving an object of
        // a class whose package is being destroyed stops the editor.
        Package->Rename(*(TEXT("/Temp/P4StandIn_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)), nullptr,
            REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional | REN_ForceNoResetLoaders);
        Package->SetDirtyFlag(false);
        Package->MarkPendingKill();
    }
};

// Stand-ins for the recipe's classes, or for the game's objects its values name (NL::Assets), that the project lacks.
void StandInsFor(const P4MapKit::NewLevel::Recipe& Recipe, bool Classes, UClass* RuleParent, UClass* GActor,
    TSet<FString>& Done, TArray<TUniquePtr<FStandIn>>& Out)
{
    TArray<FString> Paths;
    if (Classes)
        for (const P4MapKit::NewLevel::Actor& Actor : Recipe.Actors)
            Paths.Add(UTF8_TO_TCHAR(Actor.Class.c_str()));
    else
        for (const std::string& Asset : P4MapKit::NewLevel::Assets(Recipe))
            Paths.Add(UTF8_TO_TCHAR(Asset.c_str()));
    UClass* VsPopClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".VsPopParameter"));
    for (const FString& Path : Paths)
    {
        if (Path.StartsWith(TEXT("/Script/")) || Done.Contains(Path))
            continue;
        Done.Add(Path);
        if (!Classes && Path.Contains(TEXT("/VS/Pop/")) && VsPopClass)
            Out.Add(MakeUnique<FStandIn>(Path, VsPopClass, true));
        else
            Out.Add(MakeUnique<FStandIn>(Path, Path.Contains(TEXT("GameRule")) ? RuleParent : GActor));
    }
}

// Unreal reports an error when it destroys a data table without a row type, which a new map makes it do. One that
// another test dropped gets one first, so these tests neither fail on that test's error nor need it: an expected
// error has to happen. The tables this code makes have theirs from the start (FP4GeneratedPackages::MakeTable).
void GiveLooseTablesARowType()
{
    for (TObjectIterator<UDataTable> It; It; ++It)
        if (!It->RowStruct && !It->HasAnyFlags(RF_ClassDefaultObject | RF_Standalone))
            It->RowStruct = FTableRowBase::StaticStruct();
}

// Deletes a test's own mod folder. Planning a form loads its levels, and Unreal keeps a loaded package's file open,
// which Windows then does not delete: the files are closed first. False when something is left, which would make the
// test's next run fail on levels that already exist.
bool RemoveTestMod(const FString& PackageRoot)
{
    GEditor->NewMap();
    for (TObjectIterator<UPackage> It; It; ++It)
        if (It->GetName().StartsWith(PackageRoot + TEXT("/")))
        {
            ResetLoaders(*It);
            It->SetDirtyFlag(false);
        }
    const FString Folder = FPaths::ConvertRelativePathToFull(
        FPackageName::LongPackageNameToFilename(PackageRoot + TEXT("/"), TEXT("")));
    IFileManager::Get().DeleteDirectory(*Folder, false, true);
    return !IFileManager::Get().DirectoryExists(*Folder);
}

// Whether the saved level's file names the class, as it does when an actor of the class is saved in it. A saved level
// cannot be opened again to count them: a stand-in class is only in memory, and opening a level drops its actors.
bool SavedWith(const FString& Package, const char* ClassPath)
{
    TArray<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(
            Bytes, *FPackageName::LongPackageNameToFilename(Package, FPackageName::GetMapPackageExtension())))
        return false;
    const FString Name = FPackageName::ObjectPathToObjectName(FString(UTF8_TO_TCHAR(ClassPath)));
    const FTCHARToUTF8 Wanted(*Name);
    for (int32 At = 0; At + Wanted.Length() <= Bytes.Num(); ++At)
        if (FMemory::Memcmp(Bytes.GetData() + At, Wanted.Get(), Wanted.Length()) == 0)
            return true;
    return false;
}

// How many actors of the class the open level's level named Leaf holds.
int32 CountIn(UWorld* World, const FString& Leaf, const char* ClassPath)
{
    UClass* Class = LoadObject<UClass>(nullptr, UTF8_TO_TCHAR(ClassPath), nullptr, LOAD_NoWarn | LOAD_Quiet);
    int32 Count = 0;
    for (ULevel* Level : World->GetLevels())
        if (Level && Class && FPackageName::GetShortName(Level->GetOutermost()->GetName()) == Leaf)
            for (AActor* Actor : Level->Actors)
                Count += IsValid(Actor) && Actor->IsA(Class);
    return Count;
}
} // namespace

// New level for a Dandori Challenge: the level and its three sublevels named for it, the game's rule with the clock
// of the game's own challenge in the level itself, the captain in the Player sublevel and the ship in the Objects
// one, navigation bounds, and a Dandori stage form pointing at the level. Set up then finds nothing to add, and adds
// the rule back once it is taken out.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4NewLevelTest, "P4MapKit.Kadan.NewLevel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4NewLevelTest::RunTest(const FString&)
{
    const FString Game = TEXT(P4_GAME_SCRIPT_PACKAGE ".");
    UClass* RuleParent = FindObject<UClass>(nullptr, *(Game + TEXT("CarrotGameRule")));
    UClass* GActor = FindObject<UClass>(nullptr, *(Game + TEXT("GActor")));
    if (!RuleParent || !GActor || !GEditor)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    GiveLooseTablesARowType();
    namespace NL = P4MapKit::NewLevel;
    const NL::Recipe Recipe = NL::RecipeFor(NL::Kind::Challenge);
    TArray<TUniquePtr<FStandIn>> StandIns;
    TSet<FString> Done;
    StandInsFor(Recipe, true, RuleParent, GActor, Done, StandIns);

    FP4ModDescriptor Mod;
    Mod.Id = TEXT("test.newlevel");
    Mod.Name = TEXT("New level test");
    Mod.Version = TEXT("1.0.0");
    FP4ModNames Names;
    FString Error;
    if (!TestTrue(TEXT("The mod has a content folder"), P4ModDerivedNames(Mod, Names, Error)))
        return false;
    if (!TestTrue(TEXT("Nothing is left of an earlier run"), RemoveTestMod(Names.PackageRoot)))
        return false;
    ON_SCOPE_EXIT
    {
        TestTrue(TEXT("The test leaves nothing behind"), RemoveTestMod(Names.PackageRoot));
    };

    FP4NewLevelOptions Options;
    Options.Open = false;
    Options.ImportClasses = false;
    Options.AskToSave = false;
    const FString Meadow = Names.PackageRoot + TEXT("/Maps/Madori/Cave/Meadow/");
    // A level is not made without the game's objects its values name: Unreal would leave those values empty, and the
    // game would run the level without its environment.
    TArray<FString> Lacking;
    for (const std::string& Asset : NL::Assets(Recipe))
        if (!InProject(UTF8_TO_TCHAR(Asset.c_str())))
            Lacking.Add(FPackageName::ObjectPathToPackageName(UTF8_TO_TCHAR(Asset.c_str())));
    if (Lacking.Num())
    {
        FP4NewLevelResult None;
        FString Lacks;
        TestFalse(TEXT("New level is refused while the project lacks what its values name"),
            P4MakeNewLevel(EP4LevelKind::Challenge, Mod, TEXT("meadow"), Options, None, Lacks));
        for (const FString& Package : Lacking)
            TestTrue(TEXT("The refusal names ") + Package + TEXT(": ") + Lacks, Lacks.Contains(Package));
        TestFalse(TEXT("A refused level is not made"), FPackageName::DoesPackageExist(Meadow + TEXT("Meadow_P")));
    }
    else
        AddInfo(TEXT("The project has every object the challenge's values name, so the refusal was not checked."));
    StandInsFor(Recipe, false, RuleParent, GActor, Done, StandIns);
    FP4NewLevelResult Made;
    if (!TestTrue(TEXT("New level makes a challenge: ") + Error, P4MakeNewLevel(EP4LevelKind::Challenge, Mod, TEXT("meadow"), Options, Made, Error)))
        return false;
    for (const FString& Problem : Made.Problems)
        AddInfo(TEXT("To look at: ") + Problem);
    TestFalse(TEXT("All of the new level is saved"), FString::Join(Made.Problems, TEXT(" ")).Contains(TEXT("not saved")));
    TestTrue(TEXT("The saved level has its ship"), SavedWith(Meadow + TEXT("Sublevels/Meadow_Objects"), NL::kShip));
    TestEqual(TEXT("The level is named for the ID, in a folder of its own where the game keeps its challenges"), Made.World,
        Meadow + TEXT("Meadow_P"));
    TestTrue(TEXT("Three sublevels named for the level, in Sublevels beside it"), Made.Sublevels == TArray<FString>{
        Meadow + TEXT("Sublevels/Meadow_Ground"), Meadow + TEXT("Sublevels/Meadow_Objects"), Meadow + TEXT("Sublevels/Meadow_Player")});
    TestEqual(TEXT("The form is beside the level"), Made.Form, Meadow + TEXT("DS_Meadow"));
    for (const FString& Package : Made.Sublevels)
        TestTrue(TEXT("Saved: ") + Package, FPackageName::DoesPackageExist(Package));
    TestTrue(TEXT("The level is saved"), FPackageName::DoesPackageExist(Made.World));

    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!TestTrue(TEXT("The new level is the editor's"), World && World->GetOutermost()->GetName() == Made.World))
        return false;
    // Sublevel streaming classes match stock maps: Ground and Player are AlwaysLoaded; Objects is Dynamic
    // (visible in the editor, not auto-loaded at runtime so its objects spawn once from the AP_* placement list).
    for (ULevelStreaming* Streaming : World->GetStreamingLevels())
    {
        if (!Streaming)
            continue;
        const FString Leaf = FPackageName::GetShortName(Streaming->GetWorldAssetPackageName());
        if (Leaf == TEXT("Meadow_Objects"))
        {
            const ULevelStreamingDynamic* Dynamic = Cast<ULevelStreamingDynamic>(Streaming);
            TestNotNull(TEXT("Objects sublevel uses LevelStreamingDynamic"), Dynamic);
            TestTrue(TEXT("Objects sublevel is visible in editor"), Streaming->GetShouldBeVisibleInEditor());
            if (Dynamic)
            {
                TestFalse(TEXT("Objects sublevel is not initially loaded at runtime"), bool(Dynamic->bInitiallyLoaded));
                TestFalse(TEXT("Objects sublevel is not auto-loaded at runtime"), Dynamic->ShouldBeLoaded());
            }
        }
        else if (Leaf == TEXT("Meadow_Ground") || Leaf == TEXT("Meadow_Player"))
        {
            TestTrue(Leaf + TEXT(" sublevel uses LevelStreamingAlwaysLoaded"),
                Streaming->IsA<ULevelStreamingAlwaysLoaded>());
        }
    }
    auto CountIn = [&](const FString& Leaf, const FString& ClassPath)
    {
        UClass* Class = LoadObject<UClass>(nullptr, *ClassPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
        int32 Count = 0;
        for (ULevel* Level : World->GetLevels())
            if (Level && (Leaf.IsEmpty() ? Level == World->PersistentLevel
                                         : FPackageName::GetShortName(Level->GetOutermost()->GetName()) == Leaf))
                for (AActor* Actor : Level->Actors)
                    Count += IsValid(Actor) && Class && Actor->IsA(Class);
        return Count;
    };
    const FString RulePath = UTF8_TO_TCHAR(NL::Rule("BP_CarrotGameRuleStoryCaveOtakaraCollect").c_str());
    TestEqual(TEXT("The game rule is in the level itself"), CountIn(FString(), RulePath), 1);
    TestEqual(TEXT("The captain is in the Player sublevel"), CountIn(TEXT("Meadow_Player"), UTF8_TO_TCHAR(NL::kCaptain)), 1);
    TestEqual(TEXT("The ship is in the Objects sublevel"), CountIn(TEXT("Meadow_Objects"), UTF8_TO_TCHAR(NL::kShip)), 1);
    TestEqual(TEXT("The ship's camp is in the Objects sublevel"), CountIn(TEXT("Meadow_Objects"), UTF8_TO_TCHAR(NL::kShipCamp)), 1);
    TestEqual(TEXT("The navigation bounds are in the level itself"), CountIn(FString(), TEXT("/Script/NavigationSystem.NavMeshBoundsVolume")), 1);
    // The navigation is the game's: a mesh of the game's class for each of its three sizes, and none of the engine's,
    // which the game discards. The menu builds it when it makes the level; a test's level is not opened, so it is
    // built here, as Set up level builds it.
    {
        P4GameNavigationTest::FAgents GameAgents;
        FString NavigationTold, NavigationWhy;
        TestFalse(TEXT("A level without the game's navigation is told to be set up"),
            P4LevelGameNavigation(World, false, NavigationTold, NavigationWhy));
        TestTrue(TEXT("It says how: ") + NavigationWhy, NavigationWhy.Contains(TEXT("Set up level")));
        TArray<FString> Built;
        FString BuildError;
        const bool Navigation = TestTrue(TEXT("The game's navigation is built in the new level: ") + BuildError,
                P4BuildGameNavigation(World, Built, BuildError)) &&
            TestTrue(TEXT("The level then has the game's navigation: ") + NavigationWhy,
                P4LevelGameNavigation(World, false, NavigationTold, NavigationWhy));
        TestEqual(TEXT("Three meshes are built: ") + FString::Join(Built, TEXT(", ")), Built.Num(), 3);
        if (Navigation)
        {
            AddInfo(NavigationTold);
            TestEqual(TEXT("No navigation mesh of the engine's own class is left"),
                CountIn(FString(), TEXT("/Script/NavigationSystem.RecastNavMesh")) -
                    CountIn(FString(), TEXT(P4_GAME_SCRIPT_PACKAGE ".RecastNavMeshPikmin")) -
                    CountIn(FString(), TEXT(P4_GAME_SCRIPT_PACKAGE ".RecastNavMeshOtakaraSmall")) -
                    CountIn(FString(), TEXT(P4_GAME_SCRIPT_PACKAGE ".RecastNavMeshOtakaraBig")), 0);
            TestEqual(TEXT("One navigation mesh for Pikmin"),
                CountIn(FString(), TEXT(P4_GAME_SCRIPT_PACKAGE ".RecastNavMeshPikmin")), 1);
            TestEqual(TEXT("One navigation mesh for small loads"),
                CountIn(FString(), TEXT(P4_GAME_SCRIPT_PACKAGE ".RecastNavMeshOtakaraSmall")), 1);
            TestEqual(TEXT("One navigation mesh for large loads"),
                CountIn(FString(), TEXT(P4_GAME_SCRIPT_PACKAGE ".RecastNavMeshOtakaraBig")), 1);
        }
    }
    AStaticMeshActor* Floor = nullptr;
    for (ULevel* Level : World->GetLevels())
        if (Level && FPackageName::GetShortName(Level->GetOutermost()->GetName()) == TEXT("Meadow_Ground"))
            for (AActor* Actor : Level->Actors)
                if (AStaticMeshActor* MeshActor = Cast<AStaticMeshActor>(Actor))
                    if (MeshActor->GetActorLabel() == TEXT("Starter Floor"))
                        Floor = MeshActor;
    if (!TestNotNull(TEXT("The starter floor is in the Ground sublevel"), Floor))
        return false;
    FVector Center, Extent;
    Floor->GetActorBounds(false, Center, Extent);
    TestTrue(TEXT("The floor spans the recipe area with its top at zero"),
        Center.Equals(FVector(0, 0, -50.f)) && Extent.Equals(FVector(Recipe.FloorSize / 2, Recipe.FloorSize / 2, 50.f)));
    UStaticMeshComponent* FloorCollision = nullptr;
    for (UStaticMeshComponent* Component : TInlineComponentArray<UStaticMeshComponent*>(Floor))
    {
        TArray<uint32> Tags;
        if (P4ReadGroundTags(Component, Tags) && Tags.Num())
            FloorCollision = Component;
    }
    if (!TestNotNull(TEXT("The starter floor has native terrain collision"), FloorCollision))
        return false;
    for (const FVector Point : {FVector::ZeroVector, FVector(300, 300, 0), FVector(-300, -300, 0)})
    {
        FHitResult Hit;
        TestTrue(TEXT("The captain can land at ") + Point.ToString(),
            FloorCollision->LineTraceComponent(Hit, Point + FVector(0, 0, 100), Point - FVector(0, 0, 100),
                FCollisionQueryParams()) && FMath::IsNearlyZero(Hit.ImpactPoint.Z, 0.1f));
    }
    // The rule's clock, as the game's own challenge sets it.
    AActor* Rule = nullptr;
    for (AActor* Actor : World->PersistentLevel->Actors)
        if (IsValid(Actor) && Actor->IsA(RuleParent))
            Rule = Actor;
    FStructProperty* Settings = Rule ? FindFProperty<FStructProperty>(Rule->GetClass(), TEXT("GameSettings")) : nullptr;
    FFloatProperty* Minutes = Settings ? FindFProperty<FFloatProperty>(Settings->Struct, TEXT("Minutes")) : nullptr;
    TestTrue(TEXT("The rule's clock is five minutes"),
        Minutes && Minutes->GetPropertyValue_InContainer(Settings->ContainerPtrToValuePtr<void>(Rule)) == 5.f);
    // The form.
    UP4DandoriStage* Form = LoadObject<UP4DandoriStage>(nullptr, *(Made.Form + TEXT(".") + FPackageName::GetShortName(Made.Form)));
    if (TestNotNull(TEXT("The Dandori stage form is made"), Form))
    {
        TestEqual(TEXT("The form is a challenge"), Form->Menu, EP4DandoriMenu::Challenge);
        TestEqual(TEXT("The form's ID"), Form->ShortName, FString(TEXT("meadow")));
        TestEqual(TEXT("The form names the level"), Form->Level.ToSoftObjectPath().GetLongPackageName(), Made.World);
        FP4DandoriStagePlan Plan;
        TestTrue(TEXT("The form plans: ") + Error, P4PlanDandoriStage(Form, Mod, Plan, Error));
    }
    // The level's World Settings build its lighting as the game builds its own levels: with ambient occlusion and its
    // material mask, which the game's terrain materials read. A build of the level then gives each lightmap the mask.
    AWorldSettings* WorldSettings = World->GetWorldSettings();
    if (!TestNotNull(TEXT("The new level has World Settings"), WorldSettings))
        return false;
    TestTrue(TEXT("Lightmass ambient occlusion is on"), bool(WorldSettings->LightmassSettings.bUseAmbientOcclusion));
    TestTrue(TEXT("So is its material mask"), bool(WorldSettings->LightmassSettings.bGenerateAmbientOcclusionMaterialMask));
    TestTrue(TEXT("New level tells of the Lightmass settings: ") + FString::Join(Made.Added, TEXT(", ")),
        Made.Added.ContainsByPredicate([](const FString& Line)
            { return Line.StartsWith(TEXT("World Settings: ")) && Line.Contains(TEXT("ambient occlusion")); }));
    {
        UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
        AStaticMeshActor* Block = Cube ? World->SpawnActor<AStaticMeshActor>(FVector(0, 0, 50), FRotator::ZeroRotator) : nullptr;
        APointLight* Lamp = World->SpawnActor<APointLight>(FVector(0, 0, 400), FRotator::ZeroRotator);
        if (TestNotNull(TEXT("A lit block is placed"), Block) && TestNotNull(TEXT("And a light"), Lamp))
        {
            Block->GetStaticMeshComponent()->SetStaticMesh(Cube);
            Block->GetStaticMeshComponent()->SetMobility(EComponentMobility::Static);
            Lamp->GetLightComponent()->SetMobility(EComponentMobility::Static);
            TArray<FString> Levels{Made.World};
            Levels.Append(Made.Sublevels);
            FLightingBuildOptions Build;
            Build.QualityLevel = Quality_Preview;
            const auto Count = [&](int32& Lightmaps, int32& WithoutMask)
            {
                FString BuildError;
                const bool Built = P4RunLightingBuild(Build, BuildError);
                TestTrue(TEXT("The level's lighting builds: ") + BuildError, Built);
                P4CountLightmapsWithoutAOMask(Levels, Lightmaps, WithoutMask);
                return Built;
            };
            int32 Lightmaps = 0, WithoutMask = 0;
            if (Count(Lightmaps, WithoutMask))
            {
                TestTrue(TEXT("The build made lightmaps"), Lightmaps > 0);
                TestEqual(TEXT("Each has the ambient occlusion material mask"), WithoutMask, 0);
            }
            // Without the mask in the settings no lightmap has one, which export tells.
            WorldSettings->LightmassSettings.bGenerateAmbientOcclusionMaterialMask = false;
            if (Count(Lightmaps, WithoutMask))
                TestTrue(FString::Printf(TEXT("Without the setting none has it (%d of %d)"), WithoutMask, Lightmaps),
                    Lightmaps > 0 && WithoutMask == Lightmaps);
            WorldSettings->LightmassSettings.bGenerateAmbientOcclusionMaterialMask = true;
        }
        if (Block)
            World->EditorDestroyActor(Block, false);
        if (Lamp)
            World->EditorDestroyActor(Lamp, false);
    }

    // A second level with the same ID is refused.
    FP4NewLevelResult Again;
    FString Why;
    TestFalse(TEXT("The same ID again is refused"), P4MakeNewLevel(EP4LevelKind::Challenge, Mod, TEXT("meadow"), Options, Again, Why));

    // Set up adds nothing to a whole level, and puts the rule back once it is gone.
    FP4NewLevelResult Checked;
    if (TestTrue(TEXT("Set up runs: ") + Error, P4SetUpLevel(World, EP4LevelKind::Challenge, false, Checked, Error)))
    {
        TArray<FString> Actors;
        for (const FString& Line : Checked.Added)
            if (!Line.StartsWith(TEXT("World Settings")))
                Actors.Add(Line);
        TestEqual(TEXT("Set up adds no actor to a new level: ") + FString::Join(Actors, TEXT(", ")), Actors.Num(), 0);
    }
    if (Rule)
        World->DestroyActor(Rule);
    FP4NewLevelResult Restored;
    if (TestTrue(TEXT("Set up runs again: ") + Error, P4SetUpLevel(World, EP4LevelKind::Challenge, false, Restored, Error)))
        TestTrue(TEXT("Set up puts the game rule back: ") + FString::Join(Restored.Added, TEXT(", ")),
            Restored.Added.Contains(TEXT("the game rule")));
    TestEqual(TEXT("The level holds one game rule again"), CountIn(FString(), RulePath), 1);

    // Set up gives a level whose Lightmass settings are Unreal's own the game's, as New level does, and in settings the
    // creator changed it turns on ambient occlusion and its mask and keeps the rest.
    WorldSettings->LightmassSettings = WorldSettings->GetClass()->GetDefaultObject<AWorldSettings>()->LightmassSettings;
    FP4NewLevelResult Lightmass;
    if (TestTrue(TEXT("Set up runs on Unreal's own Lightmass settings: ") + Error,
            P4SetUpLevel(World, EP4LevelKind::Challenge, false, Lightmass, Error)))
    {
        TestTrue(TEXT("Set up turns on ambient occlusion and its mask"),
            WorldSettings->LightmassSettings.bUseAmbientOcclusion && WorldSettings->LightmassSettings.bGenerateAmbientOcclusionMaterialMask);
        TestTrue(TEXT("And tells of it: ") + FString::Join(Lightmass.Added, TEXT(", ")),
            FString::Join(Lightmass.Added, TEXT(" ")).Contains(TEXT("Lightmass")));
    }
    WorldSettings->LightmassSettings.bGenerateAmbientOcclusionMaterialMask = false;
    WorldSettings->LightmassSettings.StaticLightingLevelScale = 0.5f;
    FP4NewLevelResult Mask;
    if (TestTrue(TEXT("Set up runs on the creator's own Lightmass settings: ") + Error,
            P4SetUpLevel(World, EP4LevelKind::Challenge, false, Mask, Error)))
    {
        TestTrue(TEXT("Set up turns the mask back on"), bool(WorldSettings->LightmassSettings.bGenerateAmbientOcclusionMaterialMask));
        TestEqual(TEXT("And keeps the creator's own scale"), WorldSettings->LightmassSettings.StaticLightingLevelScale, 0.5f);
    }

    // A level with a sun of its own that lacks the environment controller: Set up adds the controller, which lights
    // the level as the game does, and says that the level is now lit by both.
    UClass* EnvClass = LoadObject<UClass>(nullptr, UTF8_TO_TCHAR(NL::kEnv), nullptr, LOAD_NoWarn | LOAD_Quiet);
    AActor* Env = nullptr;
    for (AActor* Actor : World->PersistentLevel->Actors)
        if (IsValid(Actor) && EnvClass && Actor->IsA(EnvClass))
            Env = Actor;
    if (TestNotNull(TEXT("The new level has its environment controller"), Env))
    {
        World->DestroyActor(Env);
        ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>();
        FP4NewLevelResult Lit;
        if (TestTrue(TEXT("Set up runs with a sun in the level: ") + Error,
                P4SetUpLevel(World, EP4LevelKind::Challenge, false, Lit, Error)))
        {
            TestTrue(TEXT("Set up puts the environment controller back: ") + FString::Join(Lit.Added, TEXT(", ")),
                Lit.Added.Contains(TEXT("the environment controller")));
            TestTrue(TEXT("Set up says the level is now lit twice: ") + FString::Join(Lit.Problems, TEXT(" | ")),
                FString::Join(Lit.Problems, TEXT(" ")).Contains(TEXT("lit twice")));
        }
        FP4NewLevelResult Quiet;
        if (TestTrue(TEXT("Set up runs once more: ") + Error, P4SetUpLevel(World, EP4LevelKind::Challenge, false, Quiet, Error)))
            TestFalse(TEXT("With the controller already there, Set up says nothing of the lights: ") +
                          FString::Join(Quiet.Problems, TEXT(" | ")),
                FString::Join(Quiet.Problems, TEXT(" ")).Contains(TEXT("lit twice")));
        if (Sun)
            World->DestroyActor(Sun);
    }
    return !HasAnyErrors();
}

// New level for an area with a night, whose Lumiknoll and glow are in a sublevel for the night only, and for a cave:
// a level for each floor, a hole on each but the last and the way out there, and one form that lists them in order.
// Set up makes the night's sublevel for an area that lacks it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4NewLevelKindsTest, "P4MapKit.Kadan.NewLevelKinds",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4NewLevelKindsTest::RunTest(const FString&)
{
    const FString Game = TEXT(P4_GAME_SCRIPT_PACKAGE ".");
    UClass* RuleParent = FindObject<UClass>(nullptr, *(Game + TEXT("CarrotGameRule")));
    UClass* GActor = FindObject<UClass>(nullptr, *(Game + TEXT("GActor")));
    if (!RuleParent || !GActor || !GEditor)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    GiveLooseTablesARowType();
    namespace NL = P4MapKit::NewLevel;
    TArray<TUniquePtr<FStandIn>> StandIns;
    TSet<FString> Done;
    for (const NL::Kind Kind : {NL::Kind::NightArea, NL::Kind::CaveFloor, NL::Kind::CaveLastFloor})
        for (const bool Classes : {true, false})
            StandInsFor(NL::RecipeFor(Kind), Classes, RuleParent, GActor, Done, StandIns);

    FP4ModDescriptor Mod;
    Mod.Id = TEXT("test.newlevelkinds");
    Mod.Name = TEXT("New level kinds test");
    Mod.Version = TEXT("1.0.0");
    FP4ModNames Names;
    FString Error;
    if (!TestTrue(TEXT("The mod has a content folder"), P4ModDerivedNames(Mod, Names, Error)))
        return false;
    if (!TestTrue(TEXT("Nothing is left of an earlier run"), RemoveTestMod(Names.PackageRoot)))
        return false;
    ON_SCOPE_EXIT
    {
        TestTrue(TEXT("The test leaves nothing behind"), RemoveTestMod(Names.PackageRoot));
    };
    FP4NewLevelOptions Options;
    Options.Open = false;
    Options.ImportClasses = false;
    Options.AskToSave = false;
    const FString Grotto = Names.PackageRoot + TEXT("/Maps/Madori/Cave/Grotto/");
    const FString Areas = Names.PackageRoot + TEXT("/Maps/Main/Area/");

    // A cave of three floors.
    Options.Floors = 3;
    FP4NewLevelResult Cave;
    if (!TestTrue(TEXT("New level makes a cave: ") + Error,
            P4MakeNewLevel(EP4LevelKind::Cave, Mod, TEXT("grotto"), Options, Cave, Error)))
        return false;
    TestTrue(TEXT("It makes three floors in order, each in a folder of its own in the cave's: ") + FString::Join(Cave.Floors, TEXT(", ")),
        Cave.Floors == TArray<FString>{Grotto + TEXT("Grotto_F00/Grotto_F00_P"), Grotto + TEXT("Grotto_F01/Grotto_F01_P"),
                           Grotto + TEXT("Grotto_F02/Grotto_F02_P")});
    TestEqual(TEXT("The cave's form is in the cave's folder"), Cave.Form, Grotto + TEXT("NC_Grotto"));
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!TestTrue(TEXT("The first floor is open"),
            World && Cave.Floors.Num() == 3 && World->GetOutermost()->GetName() == Cave.World && Cave.World == Cave.Floors[0]))
        return false;
    TestEqual(TEXT("The open first floor has a hole"), CountIn(World, TEXT("Grotto_F00_Objects"), NL::kHole), 1);
    TestEqual(TEXT("It has no way out"), CountIn(World, TEXT("Grotto_F00_Objects"), NL::kExit), 0);
    TestEqual(TEXT("It has a ship"), CountIn(World, TEXT("Grotto_F00_Objects"), NL::kShip), 1);
    const FSoftObjectPath FormPath(Cave.Form + TEXT(".") + FPackageName::GetShortName(Cave.Form));
    if (UP4NewCave* Form = Cast<UP4NewCave>(FormPath.TryLoad()))
    {
        TestEqual(TEXT("The form lists the floors"), Form->Floors.Num(), 3);
        for (int32 Index = 0; Index < FMath::Min(3, Form->Floors.Num()); ++Index)
            TestEqual(TEXT("The form's floors are in order"),
                Form->Floors[Index].ToSoftObjectPath().GetLongPackageName(), Cave.Floors[Index]);
        FP4NewCavePlan Plan;
        TestTrue(TEXT("The form plans: ") + Error, P4PlanNewCave(Form, Mod, Plan, Error));
    }
    else
        AddError(TEXT("The New cave form was not made."));
    // What each floor was saved with.
    for (int32 Floor = 0; Floor < Cave.Floors.Num(); ++Floor)
    {
        const bool Last = Floor + 1 == Cave.Floors.Num();
        const FString Objects = Grotto + FString::Printf(TEXT("Grotto_F%02d/Sublevels/Grotto_F%02d_Objects"), Floor, Floor);
        TestEqual(TEXT("Saved with a hole, but for the last floor: ") + Objects, SavedWith(Objects, NL::kHole), !Last);
        TestEqual(TEXT("Only the last floor is saved with the way out: ") + Objects, SavedWith(Objects, NL::kExit), Last);
        TestTrue(TEXT("Saved with a ship: ") + Objects, SavedWith(Objects, NL::kShip));
    }
    // A cave of one floor, which is its last: left open, so its actors can be counted.
    Options.Floors = 1;
    FP4NewLevelResult Den;
    if (TestTrue(TEXT("New level makes a cave of one floor: ") + Error,
            P4MakeNewLevel(EP4LevelKind::Cave, Mod, TEXT("den"), Options, Den, Error)))
    {
        World = GEditor->GetEditorWorldContext().World();
        TestEqual(TEXT("Its one floor has the way out"), CountIn(World, TEXT("Den_F00_Objects"), NL::kExit), 1);
        TestEqual(TEXT("And no hole"), CountIn(World, TEXT("Den_F00_Objects"), NL::kHole), 0);
    }
    Options.Floors = 17;
    FP4NewLevelResult Refused;
    FString Why;
    TestFalse(TEXT("Seventeen floors are refused"),
        P4MakeNewLevel(EP4LevelKind::Cave, Mod, TEXT("abyss"), Options, Refused, Why));
    TestFalse(TEXT("A cave's last floor alone is refused"),
        P4MakeNewLevel(EP4LevelKind::CaveLastFloor, Mod, TEXT("abyss"), Options, Refused, Why));
    Options.Floors = 2;

    // An area with a night.
    FP4NewLevelResult Night;
    if (!TestTrue(TEXT("New level makes an area with a night: ") + Error,
            P4MakeNewLevel(EP4LevelKind::NightArea, Mod, TEXT("dusk"), Options, Night, Error)))
        return false;
    World = GEditor->GetEditorWorldContext().World();
    TestEqual(TEXT("The area is the first free one, in its own folder where the game keeps its areas"), Night.World,
        Areas + TEXT("Area005/Area005_P"));
    TestTrue(TEXT("It has a sublevel for the day"), Night.Sublevels.Contains(Areas + TEXT("Area005/Sublevels/Area005_Objects_Day")));
    TestTrue(TEXT("It has a sublevel for the night"), Night.Sublevels.Contains(Areas + TEXT("Area005/Sublevels/Area005_Objects_Night")));
    TestEqual(TEXT("The area's form is beside it"), Night.Form, Areas + TEXT("Area005/NA_Dusk"));
    TestEqual(TEXT("The Lumiknoll is there at night only"), CountIn(World, TEXT("Area005_Objects_Night"), NL::kLumiknoll), 1);
    TestEqual(TEXT("So is the glow"), CountIn(World, TEXT("Area005_Objects_Night"), NL::kGlow), 4);
    TestEqual(TEXT("The base is there by day and night"), CountIn(World, TEXT("Area005_Objects"), NL::kShip), 1);
    const FSoftObjectPath NightForm(Night.Form + TEXT(".") + FPackageName::GetShortName(Night.Form));
    if (UP4NewArea* Form = Cast<UP4NewArea>(NightForm.TryLoad()))
    {
        TestEqual(TEXT("The form has a night"), Form->Nights.Num(), 1);
        FP4NewAreaPlan Plan;
        TestTrue(TEXT("The form plans: ") + Error, P4PlanNewArea(Form, Mod, Plan, Error));
    }
    else
        AddError(TEXT("The New area form was not made."));

    TestTrue(TEXT("The night's sublevel is saved with its Lumiknoll"),
        SavedWith(Areas + TEXT("Area005/Sublevels/Area005_Objects_Night"), NL::kLumiknoll));

    // An area without one, set up for nights.
    FP4NewLevelResult Plain;
    if (TestTrue(TEXT("New level makes a second area: ") + Error,
            P4MakeNewLevel(EP4LevelKind::Area, Mod, TEXT("noon"), Options, Plain, Error)))
    {
        World = GEditor->GetEditorWorldContext().World();
        TestFalse(TEXT("It has no sublevel for the night"), FString::Join(Plain.Sublevels, TEXT(" ")).Contains(TEXT("_Night")));
        FP4NewLevelResult Added;
        if (TestTrue(TEXT("Set up runs: ") + Error, P4SetUpLevel(World, EP4LevelKind::NightArea, false, Added, Error)))
        {
            const FString Leaf = FPackageName::GetShortName(Plain.World).LeftChop(2) + TEXT("_Objects_Night");
            TestEqual(TEXT("Set up makes the sublevel for the Lumiknoll: ") + FString::Join(Added.Problems, TEXT(" | ")),
                CountIn(World, Leaf, NL::kLumiknoll), 1);
            TestEqual(TEXT("And puts all the glow there"), CountIn(World, Leaf, NL::kGlow), 4);
        }
    }

    // An area level in the shared Maps folder New level used before, which no form names yet: it stays there, and a
    // new area takes another number. The scan stands for the one the editor makes of the mod's files when it starts.
    const FString Old = Names.PackageRoot + TEXT("/Maps/Area008_P");
    const FString OldFile = FPackageName::LongPackageNameToFilename(Old, FPackageName::GetMapPackageExtension());
    UWorld* Hand = GEditor->NewMap();
    if (TestTrue(TEXT("An area level in the old folder is saved"), Hand && FEditorFileUtils::SaveMap(Hand, OldFile)))
    {
        FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().ScanFilesSynchronous({OldFile}, true);
        FP4NewLevelResult Third;
        if (TestTrue(TEXT("New level makes a third area: ") + Error,
                P4MakeNewLevel(EP4LevelKind::Area, Mod, TEXT("eve"), Options, Third, Error)))
            TestEqual(TEXT("It takes no number of a level already in the mod"), Third.World, Areas + TEXT("Area009/Area009_P"));
        TestTrue(TEXT("The level in the old folder stays where it is"), FPackageName::DoesPackageExist(Old));
    }
    return !HasAnyErrors();
}

// New level for a Dandori Battle numbers each team's camp, as the game's battles do: 0 under the first team's Onion,
// 1 under the second's. The camp class gives 0, and with two camps 0 the game started both teams at one camp. The
// second camp's row carries its number in its AI blob; the first's has no blob, so the game gives it the class's 0.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4NewLevelBattleTest, "P4MapKit.Kadan.NewLevelBattle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4NewLevelBattleTest::RunTest(const FString&)
{
    const FString Game = TEXT(P4_GAME_SCRIPT_PACKAGE ".");
    UClass* RuleParent = FindObject<UClass>(nullptr, *(Game + TEXT("CarrotGameRule")));
    UClass* GActor = FindObject<UClass>(nullptr, *(Game + TEXT("GActor")));
    UClass* CampPart = FindObject<UClass>(nullptr, *(Game + TEXT("AreaBaseCampComponent")));
    if (!RuleParent || !GActor || !CampPart || !GEditor)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    GiveLooseTablesARowType();
    namespace NL = P4MapKit::NewLevel;
    namespace P = P4MapKit::Placement;
    const NL::Recipe Recipe = NL::RecipeFor(NL::Kind::HubBattle);
    TArray<TUniquePtr<FStandIn>> StandIns;
    TSet<FString> Done;
    StandInsFor(Recipe, true, RuleParent, GActor, Done, StandIns);
    StandInsFor(Recipe, false, RuleParent, GActor, Done, StandIns);
    // A stand-in camp gets the game's camp part, under the name and with the number the game's camp class
    // (GOnyonCampBase) gives it: 0, which is not the part's own default.
    const FString CampPackage = FPackageName::ObjectPathToPackageName(UTF8_TO_TCHAR(NL::kOnionCamp));
    FIntProperty* CampId = FindFProperty<FIntProperty>(CampPart, TEXT("BaseCampId"));
    if (!TestNotNull(TEXT("The game's camp part has a camp number"), CampId))
        return false;
    for (const TUniquePtr<FStandIn>& StandIn : StandIns)
        if (StandIn->Made && StandIn->Package->GetName() == CampPackage)
        {
            USimpleConstructionScript* Script = StandIn->Made->SimpleConstructionScript;
            USCS_Node* Node = Script->CreateNode(CampPart, TEXT("AreaBaseCamp"));
            CampId->SetPropertyValue_InContainer(Node->ComponentTemplate, 0);
            Script->AddNode(Node);
            FKismetEditorUtilities::CompileBlueprint(StandIn->Made);
        }

    FP4ModDescriptor Mod;
    Mod.Id = TEXT("test.newlevelbattle");
    Mod.Name = TEXT("New level battle test");
    Mod.Version = TEXT("1.0.0");
    FP4ModNames Names;
    FString Error;
    if (!TestTrue(TEXT("The mod has a content folder"), P4ModDerivedNames(Mod, Names, Error)))
        return false;
    if (!TestTrue(TEXT("Nothing is left of an earlier run"), RemoveTestMod(Names.PackageRoot)))
        return false;
    ON_SCOPE_EXIT
    {
        TestTrue(TEXT("The test leaves nothing behind"), RemoveTestMod(Names.PackageRoot));
    };
    FP4NewLevelOptions Options;
    Options.Open = false;
    Options.ImportClasses = false;
    Options.AskToSave = false;
    FP4NewLevelResult Made;
    if (!TestTrue(TEXT("New level makes a battle: ") + Error,
            P4MakeNewLevel(EP4LevelKind::HubBattle, Mod, TEXT("arena"), Options, Made, Error)))
        return false;
    const FString Problems = FString::Join(Made.Problems, TEXT(" | "));
    TestFalse(TEXT("The camps' numbers are set: ") + Problems, Problems.Contains(TEXT("BaseCampId")));
    TestFalse(TEXT("Split screen is set: ") + Problems, Problems.Contains(TEXT("bSplitScreen")));
    TestFalse(TEXT("VS pop table is set: ") + Problems, Problems.Contains(TEXT("VsPopParameterAsset")));
    TestFalse(TEXT("MaxUndilatedFrameTime is set: ") + Problems, Problems.Contains(TEXT("MaxUndilatedFrameTime")));
    TestFalse(TEXT("CarrotSkySphere link has no problem: ") + Problems, Problems.Contains(TEXT("link CarrotSkySphere")));
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!TestTrue(TEXT("The new battle is the editor's"), World && World->GetOutermost()->GetName() == Made.World))
        return false;
    if (AWorldSettings* WS = World->GetWorldSettings())
    {
        if (FBoolProperty* SplitProp = FindFProperty<FBoolProperty>(WS->GetClass(), TEXT("bSplitScreen")))
            TestTrue(TEXT("A new Dandori Battle turns on MyWorldSettings.bSplitScreen"),
                SplitProp->GetPropertyValue_InContainer(WS));
        if (FObjectProperty* VppProp = FindFProperty<FObjectProperty>(WS->GetClass(), TEXT("VsPopParameterAsset")))
        {
            UObject* VppObj = VppProp->GetObjectPropertyValue_InContainer(WS);
            TestTrue(TEXT("A new Dandori Battle sets MyWorldSettings.VsPopParameterAsset to VPP_AI01"),
                VppObj && VppObj->GetPathName() == TEXT("/Game/Carrot4/Core/VS/Pop/VPP_AI01.VPP_AI01"));
        }
        if (FFloatProperty* FrameProp = FindFProperty<FFloatProperty>(WS->GetClass(), TEXT("MaxUndilatedFrameTime")))
            TestTrue(TEXT("A new Dandori Battle sets MyWorldSettings.MaxUndilatedFrameTime to 0.03"),
                FMath::IsNearlyEqual(FrameProp->GetPropertyValue_InContainer(WS), 0.03f, 0.001f));
    }
    if (World->PersistentLevel)
    {
        UClass* EnvCls = LoadObject<UClass>(nullptr, UTF8_TO_TCHAR(NL::kEnv), nullptr, LOAD_NoWarn | LOAD_Quiet);
        UClass* SkyCls = LoadObject<UClass>(nullptr, UTF8_TO_TCHAR(NL::kSky), nullptr, LOAD_NoWarn | LOAD_Quiet);
        AActor* EnvActor = nullptr;
        AActor* SkyActor = nullptr;
        for (AActor* Actor : World->PersistentLevel->Actors)
        {
            if (IsValid(Actor) && EnvCls && Actor->IsA(EnvCls)) EnvActor = Actor;
            if (IsValid(Actor) && SkyCls && Actor->IsA(SkyCls)) SkyActor = Actor;
        }
        if (EnvActor && SkyActor)
            if (FObjectProperty* SkyProp = FindFProperty<FObjectProperty>(EnvActor->GetClass(), TEXT("CarrotSkySphere")))
                TestEqual(TEXT("BP_EnvController.CarrotSkySphere links to the level's BP_CarrotSkySphere"),
                    SkyProp->GetObjectPropertyValue_InContainer(EnvActor), static_cast<UObject*>(SkyActor));
    }
    UClass* Camp = LoadObject<UClass>(nullptr, UTF8_TO_TCHAR(NL::kOnionCamp), nullptr, LOAD_NoWarn | LOAD_Quiet);
    TArray<AActor*> Camps;
    for (ULevel* Level : World->GetLevels())
        if (Level && FPackageName::GetShortName(Level->GetOutermost()->GetName()) == TEXT("Arena_Objects"))
            for (AActor* Actor : Level->Actors)
                if (IsValid(Actor) && Camp && Actor->IsA(Camp))
                    Camps.Add(Actor);
    if (!TestEqual(TEXT("The battle has two camps"), Camps.Num(), 2))
        return false;
    Camps.Sort([](const AActor& A, const AActor& B) { return A.GetActorLocation().X < B.GetActorLocation().X; });
    const auto Number = [&](const AActor* Actor)
    {
        for (const UActorComponent* Part : Actor->GetComponents())
            if (Part && Part->GetFName() == TEXT("AreaBaseCamp") && Part->IsA(CampPart))
                return FString::FromInt(CampId->GetPropertyValue_InContainer(Part));
        return FString(TEXT("no camp part"));
    };
    TestEqual(TEXT("The first team's camp, under its Onion at -700, is number 0"), Number(Camps[0]), FString(TEXT("0")));
    TestEqual(TEXT("The second team's camp, at 700, is number 1"), Number(Camps[1]), FString(TEXT("1")));

    FP4PlacementList List;
    ON_SCOPE_EXIT
    {
        P4ReleasePlacementList(List);
    };
    if (!TestTrue(TEXT("The camps' placement list is built: ") + Error,
            P4BuildPlacementList(Mod.Id, Names.PackageRoot + TEXT("/Out"), Made.World, Camps, List, Error)))
        return false;
    const auto RowOf = [&](const AActor* Actor)
    { return List.Rows.FindByPredicate([&](const FP4PlacementRow& Row) { return Row.Actor == Actor->GetName(); }); };
    const FP4PlacementRow* First = RowOf(Camps[0]);
    const FP4PlacementRow* Second = RowOf(Camps[1]);
    if (!TestTrue(TEXT("Each camp has a row"), First && Second))
        return false;
    TestFalse(TEXT("The first camp's row has no AI blob, so the game gives it the class's 0"),
        First->Blobs.Contains(TEXT("AI.Static")));
    if (!TestTrue(TEXT("The second camp's row has an AI blob"), Second->Blobs.Contains(TEXT("AI.Static"))))
        return false;
    const TArray<uint8>& Bytes = Second->Blobs[TEXT("AI.Static")];
    P::Context Chain;
    Chain.ComponentChain = {"AreaBaseCampComponent", "ObjectAIComponent", "CarrotAIComponent"};
    P::Blob Read;
    std::string Why;
    if (TestTrue(TEXT("The blob reads whole: ") + FString(UTF8_TO_TCHAR(Why.c_str())),
            P::Decode(P::Slot::AIStatic, Chain, std::vector<uint8>(Bytes.GetData(), Bytes.GetData() + Bytes.Num()),
                P::RowVersion, Read, Why) && Read.Exact()))
    {
        std::vector<std::string> Lines;
        P::Flatten(Read.Root, "", Lines);
        TestTrue(TEXT("The blob holds camp number 1"),
            std::find(Lines.begin(), Lines.end(), "AreaBaseCampComponent.BaseCampId=1") != Lines.end());
    }
    return !HasAnyErrors();
}

// Verifies SkyLight.SourceType saving in New level, FP4CookEnvSkyLightSource for old levels,
// P4SetUpLevel(UpdateExistingEnvironment=true) while native previews are active, and base-level UI helpers.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4NewLevelSkyLightAndBaseTest, "P4MapKit.Kadan.NewLevelSkyLightAndBase",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4NewLevelSkyLightAndBaseTest::RunTest(const FString&)
{
    const FString Game = TEXT(P4_GAME_SCRIPT_PACKAGE ".");
    UClass* EnvParent = FindObject<UClass>(nullptr, *(Game + TEXT("EnvController")));
    UClass* SceneClass = FindObject<UClass>(nullptr, *(Game + TEXT("EnvParamScene")));
    UClass* LightingClass = FindObject<UClass>(nullptr, *(Game + TEXT("EnvParamLighting")));
    UClass* RuleParent = FindObject<UClass>(nullptr, *(Game + TEXT("CarrotGameRule")));
    UClass* GActor = FindObject<UClass>(nullptr, *(Game + TEXT("GActor")));
    if (!EnvParent || !SceneClass || !LightingClass || !RuleParent || !GActor || !GEditor)
    {
        AddWarning(TEXT("P4MapKit test not run. The project lacks EnvController / EnvParam types (P4Stubs)."));
        return true;
    }
    GiveLooseTablesARowType();
    namespace NL = P4MapKit::NewLevel;

    // 1. P4ListBaseLevels always provides the Default entry first; both dialogs construct cleanly.
    TArray<FP4BaseLevelEntry> Listed;
    FString ListHint;
    P4ListBaseLevels(EP4LevelKind::Area, false, Listed, ListHint);
    TestTrue(TEXT("Base-level list starts with Default entry"), Listed.Num() >= 1 && Listed[0].Package.IsEmpty());
    TestTrue(TEXT("New level window constructs"), P4NewLevelWindow(EP4LevelKind::Area)->GetTitle().ToString().Contains(TEXT("New level")));
    TestTrue(TEXT("Set up level window constructs"), P4SetUpLevelWindow(EP4LevelKind::Area)->GetTitle().ToString().Contains(TEXT("Set up level")));

    // 2. Test FP4CookEnvSkyLightSource on a transient world whose BP_EnvController has the game's
    // CDO default (SLS_SpecifiedCubemap, null cubemap) and an EnvParamSceneDay requesting SLS_CapturedScene.
    {
        UWorld* TempWorld = UWorld::CreateWorld(EWorldType::Editor, false, TEXT("P4CookEnvSkyLightTest"));
        ON_SCOPE_EXIT
        {
            TempWorld->DestroyWorld(false);
        };
        AActor* Env = TempWorld->SpawnActor<AActor>(EnvParent);
        UObject* Scene = NewObject<UObject>(GetTransientPackage(), SceneClass);
        UObject* Lighting = NewObject<UObject>(Scene, LightingClass);
        if (TestNotNull(TEXT("EnvController spawned"), Env) && TestNotNull(TEXT("EnvParamScene created"), Scene) &&
            TestNotNull(TEXT("EnvParamLighting created"), Lighting))
        {
            if (FObjectPropertyBase* P = FindFProperty<FObjectPropertyBase>(SceneClass, TEXT("EnvParamLighting")))
                P->SetObjectPropertyValue_InContainer(Scene, Lighting);
            if (FProperty* P = FindFProperty<FProperty>(LightingClass, TEXT("SkyLightSourceType")))
            {
                void* At = P->ContainerPtrToValuePtr<void>(Lighting);
                if (FEnumProperty* Enum = CastField<FEnumProperty>(P))
                    Enum->GetUnderlyingProperty()->SetIntPropertyValue(At, int64(SLS_CapturedScene));
                else if (FNumericProperty* Num = CastField<FNumericProperty>(P))
                    Num->SetIntPropertyValue(At, int64(SLS_CapturedScene));
            }
            if (FObjectPropertyBase* P = FindFProperty<FObjectPropertyBase>(EnvParent, TEXT("EnvParamSceneDay")))
                P->SetObjectPropertyValue_InContainer(Env, Scene);
            FObjectPropertyBase* SkyProp = FindFProperty<FObjectPropertyBase>(EnvParent, TEXT("SkyLight"));
            USkyLightComponent* Sky = SkyProp ? Cast<USkyLightComponent>(SkyProp->GetObjectPropertyValue_InContainer(Env)) : nullptr;
            if (TestNotNull(TEXT("EnvController has SkyLight component"), Sky))
            {
                Sky->SourceType = SLS_SpecifiedCubemap;
                Sky->Cubemap = nullptr;
                const bool WasDirty = TempWorld->GetOutermost()->IsDirty();
                {
                    FP4CookEnvSkyLightSource Guard(TempWorld);
                    TestEqual(TEXT("Cook guard sets SkyLight.SourceType to SLS_CapturedScene"),
                        uint8(Sky->SourceType.GetValue()), uint8(SLS_CapturedScene));
                }
                TestEqual(TEXT("Cook guard restores SkyLight.SourceType on destruction"),
                    uint8(Sky->SourceType.GetValue()), uint8(SLS_SpecifiedCubemap));
                TestEqual(TEXT("Cook guard does not dirty the world"), TempWorld->GetOutermost()->IsDirty(), WasDirty);

                // 3. Native preview remembers SLS_SpecifiedCubemap while displaying SLS_CapturedScene,
                // so suspending previews reverts to the unsaved SLS_SpecifiedCubemap before update.
                P4ApplyNativeEnvironmentPreviews(TempWorld);
                TestEqual(TEXT("Preview shows SLS_CapturedScene"), uint8(Sky->SourceType.GetValue()), uint8(SLS_CapturedScene));
                {
                    FP4SuspendNativePreviews Suspended;
                    TestEqual(TEXT("Before update, suspended preview reverts to SLS_SpecifiedCubemap"),
                        uint8(Sky->SourceType.GetValue()), uint8(SLS_SpecifiedCubemap));
                }
                P4ForgetNativePreviews(TempWorld);
            }
        }
    }

    // 4. End-to-end New level + Set up level(UpdateExistingEnvironment=true) with an AEnvController-backed
    // BP_EnvController whose CDO has SLS_SpecifiedCubemap (matching the real game Blueprint).
    if (InProject(UTF8_TO_TCHAR(NL::kEnv)))
    {
        AddWarning(TEXT("Skipping end-to-end New level / Set up SkyLight test because BP_EnvController already exists in the project."));
    }
    else
    {
        const NL::Recipe AreaRecipe = NL::RecipeFor(NL::Kind::Area);
        TArray<TUniquePtr<FStandIn>> StandIns;
        TSet<FString> Done;
        Done.Add(UTF8_TO_TCHAR(NL::kEnv));
        auto EnvStandIn = MakeUnique<FStandIn>(UTF8_TO_TCHAR(NL::kEnv), EnvParent);
        if (EnvStandIn->Made && EnvStandIn->Made->GeneratedClass)
        {
            UObject* Cdo = EnvStandIn->Made->GeneratedClass->GetDefaultObject();
            FObjectPropertyBase* SkyProp = FindFProperty<FObjectPropertyBase>(EnvParent, TEXT("SkyLight"));
            if (USkyLightComponent* CdoSky = SkyProp ? Cast<USkyLightComponent>(SkyProp->GetObjectPropertyValue_InContainer(Cdo)) : nullptr)
            {
                CdoSky->SourceType = SLS_SpecifiedCubemap;
                CdoSky->Cubemap = nullptr;
            }
        }
        StandIns.Add(MoveTemp(EnvStandIn));
        StandInsFor(AreaRecipe, true, RuleParent, GActor, Done, StandIns);
        StandInsFor(AreaRecipe, false, RuleParent, GActor, Done, StandIns);

        FP4ModDescriptor Mod;
        Mod.Id = TEXT("test.newlevelsky");
        Mod.Name = TEXT("New level skylight test");
        Mod.Version = TEXT("1.0.0");
        FP4ModNames Names;
        FString Error;
        if (TestTrue(TEXT("Mod folder derived"), P4ModDerivedNames(Mod, Names, Error)) &&
            TestTrue(TEXT("Clean mod folder"), RemoveTestMod(Names.PackageRoot)))
        {
            ON_SCOPE_EXIT
            {
                TestTrue(TEXT("Cleanup skylight test mod"), RemoveTestMod(Names.PackageRoot));
            };
            FP4NewLevelOptions Options;
            Options.Open = false;
            Options.ImportClasses = false;
            Options.AskToSave = false;
            FP4NewLevelResult Made;
            if (TestTrue(TEXT("New level makes area: ") + Error,
                    P4MakeNewLevel(EP4LevelKind::Area, Mod, TEXT("skytest"), Options, Made, Error)))
            {
                UWorld* World = GEditor->GetEditorWorldContext().World();
                UClass* EnvCls = LoadObject<UClass>(nullptr, UTF8_TO_TCHAR(NL::kEnv), nullptr, LOAD_NoWarn | LOAD_Quiet);
                AActor* EnvActor = nullptr;
                for (AActor* Actor : World && World->PersistentLevel ? World->PersistentLevel->Actors : TArray<AActor*>())
                    if (IsValid(Actor) && EnvCls && Actor->IsA(EnvCls))
                        EnvActor = Actor;
                FObjectPropertyBase* SkyProp = FindFProperty<FObjectPropertyBase>(EnvParent, TEXT("SkyLight"));
                USkyLightComponent* Sky = (EnvActor && SkyProp)
                    ? Cast<USkyLightComponent>(SkyProp->GetObjectPropertyValue_InContainer(EnvActor))
                    : nullptr;
                if (TestNotNull(TEXT("Area has BP_EnvController SkyLight"), Sky))
                {
                    TestEqual(TEXT("New level sets SkyLight.SourceType to SLS_CapturedScene"),
                        uint8(Sky->SourceType.GetValue()), uint8(SLS_CapturedScene));
                    // Simulate an old level (SLS_SpecifiedCubemap) with active native preview, then run Set up with
                    // UpdateExistingEnvironment=true and verify the real (suspended-preview) value becomes SLS_CapturedScene.
                    Sky->SourceType = SLS_SpecifiedCubemap;
                    P4RememberNativePreviewValue(Sky, FindFProperty<FProperty>(USkyLightComponent::StaticClass(), TEXT("SourceType")));
                    Sky->SourceType = SLS_CapturedScene;
                    FP4SetUpLevelOptions SetUpOpts;
                    SetUpOpts.BuildNavigation = false;
                    SetUpOpts.UpdateExistingEnvironment = true;
                    FP4NewLevelResult Updated;
                    TestTrue(TEXT("Set up updates existing environment: ") + Error,
                        P4SetUpLevel(World, EP4LevelKind::Area, SetUpOpts, Updated, Error));
                    {
                        FP4SuspendNativePreviews Suspended;
                        TestEqual(TEXT("After Set up update, real saved SkyLight.SourceType is SLS_CapturedScene"),
                            uint8(Sky->SourceType.GetValue()), uint8(SLS_CapturedScene));
                    }
                    P4ForgetNativePreviews(World);
                }
            }
        }
    }
    return !HasAnyErrors();
}
#endif
