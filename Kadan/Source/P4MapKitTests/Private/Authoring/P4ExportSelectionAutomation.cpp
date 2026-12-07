#if P4_MAPKIT_TESTS
#include "P4ExportDriverTestShared.h"
#include "P4ExportSelection.h"
#include "P4ExportContainer.h"
#include "P4LevelExport.h"
#include "AssetRegistryModule.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "PackageTools.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ExportRootsTest, "P4MapKit.Export.SelectionRoots",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ExportRootsTest::RunTest(const FString&)
{
    FP4ModDescriptor Mod;
    Mod.Id = TEXT("selection.test");
    Mod.Name = TEXT("Selection Test");
    Mod.Version = TEXT("1.0.0");
    const FString Directory = FPaths::Combine(
        FPaths::ProjectSavedDir(), TEXT("P4MapKit/SelectionTest"), FGuid::NewGuid().ToString(EGuidFormats::Digits));
    struct FCleanup
    {
        FString Directory;
        ~FCleanup() { IFileManager::Get().DeleteDirectory(*Directory, false, true); }
    } Cleanup{Directory};
    FString Error;
    TArray<FP4ExportRoot> Roots;
    TestFalse(TEXT("Empty selection is refused"), P4ValidateExportRoots(Roots, Error));
    TArray<FP4ExportRoot> NewSelection;
    TestTrue(TEXT("New mod reads an empty selection"), P4ReadExportRoots(Directory, Mod, NewSelection, Error));
    TestEqual(TEXT("New mod has no roots"), NewSelection.Num(), 0);
    FP4ExportRoot Root;
    Root.Kind = EP4ExportRootKind::Folder;
    Root.Path = TEXT("/Game/CreatorFolder");
    Roots.Add(Root);
    TestTrue(TEXT("Canonical folder selection accepted"), P4ValidateExportRoots(Roots, Error));
    TestTrue(TEXT("Selection persists separately"), P4WriteExportRoots(Directory, Mod, Roots, Error));
    TArray<FP4ExportRoot> Read;
    TestTrue(TEXT("Selection reopens"), P4ReadExportRoots(Directory, Mod, Read, Error));
    TestEqual(TEXT("Selection path retained"), Read[0].Path, Root.Path);
    TestTrue(TEXT("Selection kind retained"), Read[0].Kind == EP4ExportRootKind::Folder);
    TestFalse(TEXT("Selection does not create identity metadata"),
        IFileManager::Get().DirectoryExists(*FPaths::Combine(Directory, TEXT("Config/KadanMods"))));
    Roots.Add(Root);
    TestFalse(TEXT("Duplicate selection refused"), P4WriteExportRoots(Directory, Mod, Roots, Error));
    Roots.Pop();
    Root.Path = TEXT("/Game/../Outside");
    Roots[0] = Root;
    TestFalse(TEXT("Traversal refused"), P4ValidateExportRoots(Roots, Error));
    TestTrue(TEXT("Invalid update retained saved selection"), P4ReadExportRoots(Directory, Mod, Read, Error));
    TestEqual(TEXT("Prior selection unchanged"), Read[0].Path, FString(TEXT("/Game/CreatorFolder")));
    TestTrue(TEXT("Removing last root persists empty selection"), P4WriteExportRoots(Directory, Mod, {}, Error));
    TestTrue(TEXT("Empty selection reopens"), P4ReadExportRoots(Directory, Mod, NewSelection, Error));
    TestEqual(TEXT("Deleted root does not return"), NewSelection.Num(), 0);
    FP4ExportGameInventory Unverified;
    FP4ExportSelectionPreview Preview;
    Preview.Refused.Add(TEXT("sentinel"));
    TestFalse(TEXT("Missing real game inventory refuses preview"),
        P4PreviewExportSelection(Mod, Read, Unverified, {}, Preview, Error));
    TestEqual(TEXT("Refused preview preserves result"), Preview.Refused[0], FString(TEXT("sentinel")));
    FP4ExportContainerCensus Census;
    Census.PackageIds.Add(123);
    TestFalse(TEXT("Missing real game inventory refuses container inspection"),
        P4InspectExportContainer({}, TEXT("not-a-container"), Directory, Unverified, Census, Error));
    TestEqual(TEXT("Refused inspection preserves result"), Census.PackageIds[0], uint64(123));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4OpenSublevelCullDistanceCookTest, "P4MapKit.Export.OpenSublevelCullDistanceCook",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4OpenSublevelCullDistanceCookTest::RunTest(const FString&)
{
    const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString TempDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("P4MapKit/CullDistanceCookTest"), Id);
    UPackage* HostPkg = CreatePackage(*(TEXT("/Game/__KadanTestCullCook_") + Id + TEXT("/Host")));
    UWorld* HostWorld = UWorld::CreateWorld(EWorldType::Editor, false, TEXT("Host"), HostPkg, false);
    UPackage* SubPkg = CreatePackage(*(TEXT("/Game/__KadanTestCullCook_") + Id + TEXT("/Sub")));
    UWorld* SubWorld = UWorld::CreateWorld(EWorldType::Editor, false, TEXT("Sub"), SubPkg, false);
    ON_SCOPE_EXIT
    {
        if (SubWorld && SubWorld->PersistentLevel)
        {
            if (SubWorld->PersistentLevel->bAreComponentsCurrentlyRegistered)
                SubWorld->PersistentLevel->ClearLevelComponents();
            SubWorld->PersistentLevel->OwningWorld = SubWorld;
            SubWorld->DestroyWorld(false);
        }
        if (HostWorld)
            HostWorld->DestroyWorld(false);
        IFileManager::Get().DeleteDirectory(*TempDir, false, true);
    };
    if (!TestNotNull(TEXT("Host world created"), HostWorld) || !TestNotNull(TEXT("Sublevel world created"), SubWorld))
        return false;

    FActorSpawnParameters Spawn;
    Spawn.OverrideLevel = SubWorld->PersistentLevel;
    AStaticMeshActor* VolumeAffected = SubWorld->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    AStaticMeshActor* ExplicitLD = SubWorld->SpawnActor<AStaticMeshActor>(FVector(100, 0, 0), FRotator::ZeroRotator, Spawn);
    AStaticMeshActor* OptedOut = SubWorld->SpawnActor<AStaticMeshActor>(FVector(200, 0, 0), FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("VolumeAffected spawned"), VolumeAffected) ||
        !TestNotNull(TEXT("ExplicitLD spawned"), ExplicitLD) || !TestNotNull(TEXT("OptedOut spawned"), OptedOut))
        return false;

    auto Setup = [](AStaticMeshActor* Actor, bool bAllowVolume, float LD, float Cached)
    {
        UStaticMeshComponent* Comp = Actor->GetStaticMeshComponent();
        Comp->SetMobility(EComponentMobility::Static);
        Comp->bAllowCullDistanceVolume = bAllowVolume;
        Comp->LDMaxDrawDistance = LD;
        Comp->CachedMaxDrawDistance = Cached;
        Comp->SetVisibility(true);
    };
    Setup(VolumeAffected, true, 0.f, 4200.f);
    Setup(ExplicitLD, true, 1500.f, 4200.f);
    Setup(OptedOut, false, 0.f, 10000.f);

    // Simulate the sublevel being open inside HostWorld (OwningWorld == HostWorld and registered in HostWorld->Scene).
    SubWorld->PersistentLevel->OwningWorld = HostWorld;
    SubWorld->PersistentLevel->UpdateLevelComponents(false);
    // Re-apply simulated LoadMap UpdateCullDistanceVolumes() values in memory after registration.
    VolumeAffected->GetStaticMeshComponent()->CachedMaxDrawDistance = 4200.f;
    ExplicitLD->GetStaticMeshComponent()->CachedMaxDrawDistance = 4200.f;
    OptedOut->GetStaticMeshComponent()->CachedMaxDrawDistance = 10000.f;

    IFileManager::Get().MakeDirectory(*TempDir, true);
    const FString OpenBase = TempDir / TEXT("open");
    const FString ClosedBase = TempDir / TEXT("closed");
    FString Error;
    if (!TestTrue(TEXT("Open sublevel cooks cleanly: ") + Error, P4CookWholeOriginalLevel(SubWorld, OpenBase, Error)))
        return false;
    TestTrue(TEXT("Open cook restores live VolumeAffected CachedMaxDrawDistance"),
        FMath::IsNearlyEqual(VolumeAffected->GetStaticMeshComponent()->CachedMaxDrawDistance, 4200.f));
    TestTrue(TEXT("Open cook restores live ExplicitLD CachedMaxDrawDistance"),
        FMath::IsNearlyEqual(ExplicitLD->GetStaticMeshComponent()->CachedMaxDrawDistance, 4200.f));
    TestTrue(TEXT("Open cook keeps OptedOut CachedMaxDrawDistance"),
        FMath::IsNearlyEqual(OptedOut->GetStaticMeshComponent()->CachedMaxDrawDistance, 10000.f));

    // Now detach from HostWorld so SubWorld cooks closed (standalone).
    SubWorld->PersistentLevel->ClearLevelComponents();
    SubWorld->PersistentLevel->OwningWorld = SubWorld;
    SubWorld->UpdateWorldComponents(false, true);
    if (!TestTrue(TEXT("Closed sublevel cooks cleanly: ") + Error, P4CookWholeOriginalLevel(SubWorld, ClosedBase, Error)))
        return false;

    TArray<uint8> OpenHead, ClosedHead, OpenBody, ClosedBody;
    TestTrue(TEXT("Read open/closed umap"),
        FFileHelper::LoadFileToArray(OpenHead, *(OpenBase + TEXT(".umap"))) &&
            FFileHelper::LoadFileToArray(ClosedHead, *(ClosedBase + TEXT(".umap"))));
    TestTrue(TEXT("Read open/closed uexp"),
        FFileHelper::LoadFileToArray(OpenBody, *(OpenBase + TEXT(".uexp"))) &&
            FFileHelper::LoadFileToArray(ClosedBody, *(ClosedBase + TEXT(".uexp"))));
    TestEqual(TEXT("Open and closed cooks emit identical uexp bytes"), OpenBody, ClosedBody);
    TestEqual(TEXT("Open and closed cooks emit identical umap header size"), OpenHead.Num(), ClosedHead.Num());

    auto ContainsFloat = [](const TArray<uint8>& Bytes, float Value)
    {
        uint8 Needle[4];
        FMemory::Memcpy(Needle, &Value, 4);
        for (int32 i = 0; i + 4 <= Bytes.Num(); ++i)
            if (FMemory::Memcmp(Bytes.GetData() + i, Needle, 4) == 0)
                return true;
        return false;
    };
    TestFalse(TEXT("Transient volume cull distance 4200 does not leak into cooked sublevel"),
        ContainsFloat(OpenBody, 4200.f));
    TestTrue(TEXT("Explicit LDMaxDrawDistance 1500 is preserved"), ContainsFloat(OpenBody, 1500.f));
    TestTrue(TEXT("Non-volume CachedMaxDrawDistance 10000 is preserved"), ContainsFloat(OpenBody, 10000.f));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ExportSelectionUnindexedTest, "P4MapKit.Export.SelectionUnindexedOnDisk",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ExportSelectionUnindexedTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    FP4ExportModRequest Req;
    FP4ModNames Names;
    if (!P4ExportDriverTest::Request(*this, TEXT("selection.scan.test"), TEXT("Selection Scan Test"), Req, Names))
        return false;
    FP4ExportGameInventory Inventory;
    FString Error;
    if (!TestTrue(TEXT("Read game inventory: ") + Error,
            P4ReadExportGameInventory(Req.Tools, Req.GamePaksDirectory, Req.WorkDirectory, Inventory, Error)))
        return false;

    const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString SrcFolder = TEXT("/Game/__KadanTestSelectionScanSrc_") + Id;
    const FString SrcPkgName = SrcFolder + TEXT("/SeedMap");
    const FString Folder = TEXT("/Game/__KadanTestSelectionScan_") + Id;
    const FString PkgName = Folder + TEXT("/UnindexedMap");
    const FString Folder2 = TEXT("/Game/__KadanTestSelectionScanFolder_") + Id;
    const FString PkgName2 = Folder2 + TEXT("/UnindexedMap2");
    FString SrcFile, DiskFile, DiskFile2;
    if (!TestTrue(TEXT("Convert package paths"),
            FPackageName::TryConvertLongPackageNameToFilename(SrcPkgName, SrcFile, FPackageName::GetMapPackageExtension()) &&
                FPackageName::TryConvertLongPackageNameToFilename(PkgName, DiskFile, FPackageName::GetMapPackageExtension()) &&
                FPackageName::TryConvertLongPackageNameToFilename(PkgName2, DiskFile2, FPackageName::GetMapPackageExtension())))
        return false;
    const FString SrcDiskFolder = FPaths::GetPath(SrcFile);
    const FString DiskFolder = FPaths::GetPath(DiskFile);
    const FString DiskFolder2 = FPaths::GetPath(DiskFile2);
    ON_SCOPE_EXIT
    {
        for (const FString& P : {SrcPkgName, PkgName, PkgName2})
            if (UPackage* Loaded = FindPackage(nullptr, *P))
                UPackageTools::UnloadPackages({Loaded});
        IFileManager::Get().DeleteDirectory(*SrcDiskFolder, false, true);
        IFileManager::Get().DeleteDirectory(*DiskFolder, false, true);
        IFileManager::Get().DeleteDirectory(*DiskFolder2, false, true);
    };

    UPackage* Pkg = CreatePackage(*SrcPkgName);
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, TEXT("SeedMap"), Pkg, false);
    if (!TestNotNull(TEXT("World created"), World))
        return false;
    IFileManager::Get().MakeDirectory(*SrcDiskFolder, true);
    IFileManager::Get().MakeDirectory(*DiskFolder, true);
    IFileManager::Get().MakeDirectory(*DiskFolder2, true);
    if (!TestTrue(TEXT("Saved seed world to disk"),
            GEditor->SavePackage(Pkg, World, RF_Standalone, *SrcFile, GError, nullptr, false, true, SAVE_NoError)))
        return false;
    TestTrue(TEXT("Unloaded seed package"), UPackageTools::UnloadPackages({Pkg}));
    if (!TestEqual(TEXT("Copied unindexed map 1 to disk"), IFileManager::Get().Copy(*DiskFile, *SrcFile), (uint32)COPY_OK) ||
        !TestEqual(TEXT("Copied unindexed map 2 to disk"), IFileManager::Get().Copy(*DiskFile2, *SrcFile), (uint32)COPY_OK))
        return false;

    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    TArray<FAssetData> Before1, Before2;
    Registry.GetAssetsByPackageName(FName(*PkgName), Before1);
    Registry.GetAssetsByPackageName(FName(*PkgName2), Before2);
    TestEqual(TEXT("AssetRegistry initially does not know map 1"), Before1.Num(), 0);
    TestEqual(TEXT("AssetRegistry initially does not know map 2"), Before2.Num(), 0);

    // 1. Package root must scan disk and find the package instead of failing with "holds no project assets."
    FP4ExportSelectionPreview PkgPreview;
    TestTrue(TEXT("Package root discovers unindexed on-disk map: ") + Error,
        P4PreviewExportSelection(Req.Mod, {{EP4ExportRootKind::Package, PkgName}}, Inventory, {}, PkgPreview, Error));
    TestTrue(TEXT("Package root preview includes the map"),
        PkgPreview.Rows.ContainsByPredicate([&](const FP4ExportSelectionRow& Row) { return Row.Package == PkgName; }));

    // 2. Folder root on a second fresh unindexed map must also discover it via ScanPathsSynchronous.
    FP4ExportSelectionPreview FolderPreview;
    TestTrue(TEXT("Folder root discovers unindexed on-disk map: ") + Error,
        P4PreviewExportSelection(Req.Mod, {{EP4ExportRootKind::Folder, Folder2}}, Inventory, {}, FolderPreview, Error));
    TestTrue(TEXT("Folder root preview includes map 2"),
        FolderPreview.Rows.ContainsByPredicate([&](const FP4ExportSelectionRow& Row) { return Row.Package == PkgName2; }));
    return !HasAnyErrors();
}
#endif
