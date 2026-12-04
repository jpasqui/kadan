#if P4_MAPKIT_TESTS
#include "P4GameNavigationTestSupport.h"
#include "Detour/DetourNavMesh.h"
#include "EditorLevelUtils.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "NavMesh/RecastNavMesh.h"
#include "PackageTools.h"
#include "UObject/Package.h"

// Named, so a unity build that joins this file to others cannot mix these up with theirs.
namespace P4HiddenSublevelNavigationTest
{
// Each navigation mesh of the level by name: its tiles and polygons.
TMap<FString, FIntPoint> Counts(const UWorld* World)
{
    TMap<FString, FIntPoint> Out;
    for (AActor* Actor : World->PersistentLevel->Actors)
        if (const ARecastNavMesh* Mesh = Cast<ARecastNavMesh>(Actor))
        {
            FIntPoint& Count = Out.Add(Mesh->GetName(), FIntPoint::ZeroValue);
            const dtNavMesh* Detour = IsValid(Mesh) ? Mesh->GetRecastMesh() : nullptr;
            for (int32 Index = 0; Detour && Index < Detour->getMaxTiles(); ++Index)
                if (const dtMeshTile* Tile = Detour->getTile(Index))
                    if (Tile->header)
                    {
                        ++Count.X;
                        Count.Y += Tile->header->polyCount;
                    }
        }
    return Out;
}

FString Describe(const TMap<FString, FIntPoint>& Counts)
{
    TArray<FString> Parts;
    for (const auto& Pair : Counts)
        Parts.Add(FString::Printf(TEXT("%s %d tiles %d polygons"), *Pair.Key, Pair.Value.X, Pair.Value.Y));
    return FString::Join(Parts, TEXT(", "));
}
} // namespace P4HiddenSublevelNavigationTest

// The map open in the editor, with a sublevel hidden in the Levels window: the editor registers nothing in it, so a
// navigation build in the map leaves its ground and its objects out. Export builds the navigation with the sublevel
// shown, the same as when nothing is hidden, and hides it again after.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4HiddenSublevelNavigationTest, "P4MapKit.Export.HiddenSublevelNavigation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4HiddenSublevelNavigationTest::RunTest(const FString&)
{
    using namespace P4HiddenSublevelNavigationTest;
    if (!GEditor)
        return false;
    P4GameNavigationTest::FAgents GameAgents;
    const FString Run = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower().Left(8);
    const FString Root = TEXT("/Game/P4HiddenNavigationTest_") + Run;
    const FString MapPackage = Root + TEXT("/Hidden_P"), SubPackage = Root + TEXT("/Hidden_Box");
    const TArray<FString> Levels{MapPackage, SubPackage};
    TArray<FString> Files;
    const auto Unload = [&]()
    {
        TArray<UPackage*> Found;
        for (const FString& Name : Levels)
            if (UPackage* Package = FindPackage(nullptr, *Name))
            {
                Package->SetDirtyFlag(false);
                Found.Add(Package);
            }
        FText Why;
        if (Found.Num())
            UPackageTools::UnloadPackages(Found, Why);
    };
    ON_SCOPE_EXIT
    {
        const UWorld* Editing = GEditor->GetEditorWorldContext().World();
        if (Editing && Editing->GetOutermost()->GetName() == MapPackage)
            UEditorLoadingAndSavingUtils::NewBlankMap(false);
        Unload();
        for (const FString& File : Files)
            IFileManager::Get().Delete(*File, false, true, true);
        IFileManager::Get().DeleteDirectory(*FPackageName::LongPackageNameToFilename(Root), false, true);
    };

    // The map: a floor, navigation bounds and the game's navigation. The sublevel: a box on that floor.
    {
        TArray<UWorld*> Made;
        ON_SCOPE_EXIT
        {
            for (UWorld* World : Made)
                World->DestroyWorld(false);
        };
        for (const FString& Package : Levels)
        {
            UWorld* World = UWorld::CreateWorld(
                EWorldType::Editor, false, *FPackageName::GetShortName(Package), CreatePackage(*Package), false);
            if (!TestNotNull(TEXT("A level of the test's own is made: ") + Package, World))
                return false;
            World->SetFlags(RF_Public | RF_Standalone);
            Made.Add(World);
        }
        if (!P4GameNavigationTest::Build(*this, Made[0]))
            return false;
        UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
        FActorSpawnParameters Spawn;
        Spawn.OverrideLevel = Made[1]->PersistentLevel;
        AStaticMeshActor* Box = Cube
            ? Made[1]->SpawnActor<AStaticMeshActor>(FVector(0.f, 0.f, 100.f), FRotator::ZeroRotator, Spawn)
            : nullptr;
        if (!TestNotNull(TEXT("The box is put in the sublevel"), Box))
            return false;
        Box->GetStaticMeshComponent()->SetStaticMesh(Cube);
        Box->SetActorScale3D(FVector(3.f, 3.f, 2.f));
        ULevelStreamingAlwaysLoaded* Streaming =
            NewObject<ULevelStreamingAlwaysLoaded>(Made[0], NAME_None, RF_Transactional);
        Streaming->SetWorldAssetByPackageName(FName(*SubPackage));
        Streaming->SetShouldBeVisibleInEditor(true);
        Made[0]->AddStreamingLevel(Streaming);
        bool Saved = true;
        // The sublevel first, so it is on disk if anything streams it while the map saves.
        for (int32 Index = Made.Num() - 1; Index >= 0; --Index)
        {
            UPackage* Package = Made[Index]->GetOutermost();
            const FString File =
                FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetMapPackageExtension());
            IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
            Files.Add(File);
            Saved = UPackage::SavePackage(Package, Made[Index], RF_Standalone, *File, GError, nullptr, false, true,
                        SAVE_NoError) && Saved;
            Package->SetDirtyFlag(false);
        }
        if (!TestTrue(TEXT("The levels are saved"), Saved))
            return false;
    }
    Unload();

    UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(MapPackage);
    if (!TestTrue(TEXT("The map opens in the editor"), World && World->GetOutermost()->GetName() == MapPackage))
        return false;
    ULevelStreaming* Streaming = World->GetStreamingLevels().Num() ? World->GetStreamingLevels()[0] : nullptr;
    ULevel* Sublevel = Streaming ? Streaming->GetLoadedLevel() : nullptr;
    if (!TestTrue(TEXT("The sublevel is loaded and shown"), Sublevel && Sublevel->bIsVisible))
        return false;
    // Export builds in the open map only while the map runs the game's navigation system; otherwise it builds in a
    // copy, which shows every sublevel and would not test this.
    const UNavigationSystemV1* System = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
    if (!TestTrue(TEXT("The open map runs the game's navigation system"),
            System && System->GetClass()->GetName() == TEXT("CarrotNavigationSystem")))
        return false;

    FString Told, Why;
    if (!TestTrue(TEXT("Export builds the map's navigation with the sublevel shown: ") + Why,
            P4LevelGameNavigation(World, true, Told, Why)))
        return false;
    const TMap<FString, FIntPoint> Shown = Counts(World);
    AddInfo(TEXT("sublevel shown: ") + Describe(Shown));

    UEditorLevelUtils::SetLevelVisibility(Sublevel, false, false, ELevelVisibilityDirtyMode::DontModify);
    if (!TestFalse(TEXT("The sublevel is hidden in the editor"), Sublevel->bIsVisible))
        return false;
    TArray<FString> InPlace;
    FString Error;
    if (!TestTrue(TEXT("The navigation is built in the map as it stands: ") + Error,
            P4BuildGameNavigation(World, InPlace, Error)))
        return false;
    const TMap<FString, FIntPoint> WithoutBox = Counts(World);
    AddInfo(TEXT("built with the sublevel hidden: ") + Describe(WithoutBox));
    TestFalse(TEXT("A build of the map as it stands leaves the hidden box out"),
        WithoutBox.OrderIndependentCompareEqual(Shown));

    if (!TestTrue(TEXT("Export builds the map's navigation with the sublevel hidden: ") + Why,
            P4LevelGameNavigation(World, true, Told, Why)))
        return false;
    const TMap<FString, FIntPoint> Hidden = Counts(World);
    AddInfo(TEXT("export with the sublevel hidden: ") + Describe(Hidden));
    TestTrue(TEXT("Export ships the navigation of the map with the sublevel shown"),
        Hidden.OrderIndependentCompareEqual(Shown));
    TestFalse(TEXT("The sublevel is hidden again after"), Sublevel->bIsVisible);
    return !HasAnyErrors();
}
#endif
