#if P4_MAPKIT_TESTS
#include "P4BuildObjectPreview.h"
#include "P4ExportDriverTestShared.h"
#include "P4NativeConstructionPreview.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4BuildValvePreviewTest, "P4MapKit.Editor.BuildValvePreviewCave011",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4BuildValvePreviewTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    const TCHAR* const Cave = TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave011/Cave011_F00/Cave011_F00_P");
    const FString Root = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_ROOT"));
    if (Root.IsEmpty() || FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_ORIGINAL_CONTAINERS")).IsEmpty())
    {
        AddWarning(TEXT("P4MapKit test not run. BuildValvePreviewCave011 requires P4_NATIVE_ROOT and ")
                   TEXT("P4_NATIVE_ORIGINAL_CONTAINERS."));
        return true;
    }
    TUniquePtr<FImported> Imported;
    if (!FPackageName::DoesPackageExist(Cave))
    {
        Imported = MakeUnique<FImported>(TEXT("BuildValvePreviewCave011"));
        FP4ExportModRequest Request;
        FP4ModNames Names;
        if (!TestTrue(TEXT("the test can keep its import cleanup list"), Imported->Ready) ||
            !P4ExportDriverTest::Request(*this, TEXT("native.valve.test"), TEXT("Native Valve Test"), Request, Names))
            return false;
        FP4KadanImportSettings Settings;
        Settings.GameFolder = Root / TEXT("host/Saved/P4MapKit/FullNativeCave000/game");
        Settings.GamePaks = Request.GamePaksDirectory;
        Settings.Retoc = Request.Tools.Retoc;
        Settings.Repak = Request.Tools.Repak;
        Settings.AllowGameBackedLevels = true;
        const FP4KadanImportResult Import = P4KadanImportMap(Settings, Cave, true);
        for (const FString& Problem : Import.Problems)
            AddInfo(Problem);
        if (!KeepImport(*this, TEXT("BuildValvePreviewCave011"), Import))
            return false;
    }
    UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(Cave);
    if (!TestNotNull(TEXT("the cave opens"), World))
        return false;
    World->FlushLevelStreaming(EFlushLevelStreamingType::Full);
    UClass* ValveClass = FindObject<UClass>(nullptr,
        TEXT("/Game/Carrot4/Placeables/WorkObjects/Valve/GValveOnce.GValveOnce_C"));
    if (!TestNotNull(TEXT("the stock valve class is loaded"), ValveClass))
        return false;
    AActor* Valve = nullptr;
    for (ULevel* Level : World->GetLevels())
        if (Level)
            for (AActor* Actor : Level->Actors)
                if (IsValid(Actor) && Actor->IsA(ValveClass))
                    Valve = Actor;
    if (!TestNotNull(TEXT("Cave011 contains a placed valve"), Valve))
        return false;
    if (!TestTrue(TEXT("the placed valve has its preview AI"), P4IsPreviewBuildObject(Valve)))
        return false;
    UStaticMeshComponent* Top = nullptr;
    TInlineComponentArray<UStaticMeshComponent*> Meshes(Valve);
    for (UStaticMeshComponent* Mesh : Meshes)
        if (Mesh && Mesh->ComponentHasTag(TEXT("TopMesh")))
            Top = Mesh;
    if (!TestTrue(TEXT("the valve has its original finished top"),
            Top && Top->GetStaticMesh() && Top->GetStaticMesh()->GetFName() == FName(TEXT("SM_stg_Valve_top"))))
        return false;
    TestTrue(TEXT("opening the cave shows the valve top"), Top->IsVisible() && Top->IsRegistered());
    {
        FP4SuspendNativePreviews Suspended;
        TestFalse(TEXT("saves and exports see the top's original visibility"), Top->GetVisibleFlag());
    }
    TestTrue(TEXT("the top shows again when the preview resumes"), Top->IsVisible());
    return !HasAnyErrors();
}
#endif
