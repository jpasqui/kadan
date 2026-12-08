#if WITH_DEV_AUTOMATION_TESTS
// Verifies the behaviors kept from the old custody test on an imported Cave000 map:
// imported files are writable, a fresh import is not reported as an edit, the level opens and saves,
// and a supported actor move is kept.
#include "P4ExportDriverTestShared.h"
#include "P4OriginalRecord.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4KadanImportedCaveWritableTest, "P4MapKit.Kadan.ImportedCaveWritable",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4KadanImportedCaveWritableTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    const TCHAR* const Map = TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave000/Cave000_F00/Cave000_F00_P");
    if (!FPackageName::DoesPackageExist(Map))
    {
        AddWarning(TEXT("P4MapKit test not run. ImportedCaveWritable requires an imported Cave000_F00_P."));
        return true;
    }

    FString File;
    if (TestTrue(TEXT("Cave000 map filename resolves"),
            FPackageName::TryConvertLongPackageNameToFilename(Map, File, FPackageName::GetMapPackageExtension())))
    {
        TestFalse(TEXT("imported game map file is writable"), IFileManager::Get().IsReadOnly(*File));
    }

    UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(Map);
    if (!TestNotNull(TEXT("imported Cave000 map opens"), World))
        return false;

    const FP4OriginalDiagnostic Before = P4DiagnoseOriginalAsset(World);
    TestEqual(TEXT("freshly opened import is not reported as edited"), int32(Before.Comparison),
        int32(EP4OriginalComparison::Equal));

    // A supported actor move is kept across level edits and saves cleanly.
    AStaticMeshActor* MovedActor = nullptr;
    for (ULevel* Level : World->GetLevels())
        if (Level)
            for (AActor* Actor : Level->Actors)
                if (auto* MeshActor = Cast<AStaticMeshActor>(Actor))
                    if (MeshActor->GetRootComponent())
                    {
                        MovedActor = MeshActor;
                        break;
                    }
    if (!TestNotNull(TEXT("Cave000 contains a static mesh actor to move"), MovedActor))
        return false;

    const FVector OrigLocation = MovedActor->GetActorLocation();
    const FVector NewLocation = OrigLocation + FVector(25.f, 0.f, 0.f);
    MovedActor->Modify();
    MovedActor->SetActorLocation(NewLocation);
    TestTrue(TEXT("supported actor move is kept"), MovedActor->GetActorLocation().Equals(NewLocation, 0.01f));
    TestTrue(TEXT("imported level saves cleanly"), UEditorLoadingAndSavingUtils::SavePackages({World->GetOutermost()}, false));

    // Restore original location and re-save so the shared fixture stays clean.
    MovedActor->Modify();
    MovedActor->SetActorLocation(OrigLocation);
    TestTrue(TEXT("restored level saves cleanly"), UEditorLoadingAndSavingUtils::SavePackages({World->GetOutermost()}, false));
    return !HasAnyErrors();
}
#endif
