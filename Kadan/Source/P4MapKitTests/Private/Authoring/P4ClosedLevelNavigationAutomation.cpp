#if P4_MAPKIT_TESTS
#include "P4GameNavigationTestSupport.h"
#include "Detour/DetourNavMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "NavMesh/RecastNavMesh.h"
#include "UObject/Package.h"

namespace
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
} // namespace

// A level of the mod's own that export ships but that is not open: its navigation was built before a box was put on its
// floor, and nothing has built it since. Export builds it again in a copy of the level, so the level ships the
// navigation of the scene as it is, the same as a build in the level itself makes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ClosedLevelNavigationTest, "P4MapKit.Export.ClosedLevelNavigationRebuilt",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ClosedLevelNavigationTest::RunTest(const FString&)
{
    P4GameNavigationTest::FAgents GameAgents;
    const FString Name = TEXT("Closed_P");
    UPackage* Package =
        CreatePackage(*(TEXT("/Temp/KadanClosedNavigation/") + FGuid::NewGuid().ToString(EGuidFormats::Digits) / Name));
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, *Name, Package);
    if (!TestNotNull(TEXT("the level is made"), World))
        return false;
    World->SetFlags(RF_Public | RF_Standalone);
    ON_SCOPE_EXIT
    {
        World->WorldType = EWorldType::Editor;
        World->DestroyWorld(false);
        Package->ClearFlags(RF_Public | RF_Standalone);
        Package->SetDirtyFlag(false);
        Package->MarkPendingKill();
    };
    if (!P4GameNavigationTest::Build(*this, World))
        return false;
    const TMap<FString, FIntPoint> Built = Counts(World);
    AddInfo(TEXT("built: ") + Describe(Built));
    TestEqual(TEXT("the level has a mesh for each of the game's three sizes"), Built.Num(), 3);

    // The level as export finds one that is not open: loaded, with no navigation system running.
    UNavigationSystemV1* System = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
    if (!TestNotNull(TEXT("the level runs the game's navigation system"), System))
        return false;
    System->CleanUp(FNavigationSystem::ECleanupMode::CleanupUnsafe);
    World->SetNavigationSystem(nullptr);
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    FActorSpawnParameters Spawn;
    Spawn.OverrideLevel = World->PersistentLevel;
    AStaticMeshActor* Box = World->SpawnActor<AStaticMeshActor>(FVector(0.f, 0.f, 100.f), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("a box is put on the floor"), Box && Cube))
        return false;
    Box->GetStaticMeshComponent()->SetStaticMesh(Cube);
    Box->SetActorScale3D(FVector(3.f, 3.f, 2.f));
    World->WorldType = EWorldType::Inactive;
    TestTrue(TEXT("nothing built the navigation again"), Counts(World).OrderIndependentCompareEqual(Built));

    FString Told, Why;
    TestTrue(TEXT("without a build the level ships what it holds: ") + Why,
        P4LevelGameNavigation(World, false, Told, Why));
    AddInfo(Told);
    Package->SetDirtyFlag(false);
    if (!TestTrue(TEXT("export builds the level's navigation again: ") + Why,
            P4LevelGameNavigation(World, true, Told, Why)))
        return false;
    AddInfo(Told);
    const TMap<FString, FIntPoint> Rebuilt = Counts(World);
    AddInfo(TEXT("built again in a copy: ") + Describe(Rebuilt));
    TestFalse(TEXT("the level does not have unsaved changes of it"), Package->IsDirty());
    TestFalse(TEXT("the navigation is the box's now"), Rebuilt.OrderIndependentCompareEqual(Built));
    TestTrue(TEXT("the level runs no navigation system after it"), World->GetNavigationSystem() == nullptr);

    // The same build in the level itself.
    World->WorldType = EWorldType::Editor;
    TArray<FString> Again;
    FString Error;
    if (!TestTrue(TEXT("the level's navigation is built in it: ") + Error, P4BuildGameNavigation(World, Again, Error)))
        return false;
    const TMap<FString, FIntPoint> InPlace = Counts(World);
    AddInfo(TEXT("built in the level: ") + Describe(InPlace));
    TestTrue(TEXT("the copy's build is the level's"), Rebuilt.OrderIndependentCompareEqual(InPlace));
    return !HasAnyErrors();
}
#endif
