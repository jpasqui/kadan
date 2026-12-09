#if P4_MAPKIT_TESTS
#include "P4ExportDriverTestShared.h"
#include "P4ExportSelection.h"
#include "P4ExportContainer.h"
#include "P4KadanSourceCatalog.h"
#include "P4LevelContent.h"
#include "P4LevelExport.h"
#include "P4MaterialGraph.h"
#include "P4OriginalRecord.h"
#include "P4PlacementExport.h"
#include "P4RecoveredParticleSystem.h"
#include "P4GameNames.h"
#include "AssetRegistryModule.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "NavMesh/RecastNavMesh.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/MetaData.h"
#include "UObject/UnrealType.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/Compression.h"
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
    World->DestroyWorld(false);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4NativePlacementPatchTest, "P4MapKit.Export.NativePlacementPatch",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4NativePlacementPatchTest::RunTest(const FString&)
{
    UClass* InfoClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".ActorPlacementInfoAsset"));
    if (!InfoClass)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    FArrayProperty* RowsProp = CastField<FArrayProperty>(InfoClass->FindPropertyByName(TEXT("ActorGeneratorList")));
    FStructProperty* RowField = RowsProp ? CastField<FStructProperty>(RowsProp->Inner) : nullptr;
    if (!TestNotNull(TEXT("ActorGeneratorList exists"), RowField))
        return false;

    auto ReadRowId = [&](const void* RowPtr) -> uint64
    {
        FStructProperty* GenProp = CastField<FStructProperty>(RowField->Struct->FindPropertyByName(TEXT("GenerateInfo")));
        void* GenPtr = GenProp ? GenProp->ContainerPtrToValuePtr<void>(const_cast<void*>(RowPtr)) : nullptr;
        FNumericProperty* IdProp =
            GenProp ? CastField<FNumericProperty>(GenProp->Struct->FindPropertyByName(TEXT("DebugUniqueId"))) : nullptr;
        return IdProp && GenPtr ? IdProp->GetUnsignedIntPropertyValue(IdProp->ContainerPtrToValuePtr<void>(GenPtr)) : 0;
    };
    auto WriteRowId = [&](void* RowPtr, uint64 Id)
    {
        FStructProperty* GenProp = CastField<FStructProperty>(RowField->Struct->FindPropertyByName(TEXT("GenerateInfo")));
        void* GenPtr = GenProp->ContainerPtrToValuePtr<void>(RowPtr);
        FNumericProperty* IdProp = CastField<FNumericProperty>(GenProp->Struct->FindPropertyByName(TEXT("DebugUniqueId")));
        IdProp->SetIntPropertyValue(IdProp->ContainerPtrToValuePtr<void>(GenPtr), Id);
    };
    auto ReadRowLocation = [&](const void* RowPtr) -> FVector
    {
        FStructProperty* XfProp = CastField<FStructProperty>(RowField->Struct->FindPropertyByName(TEXT("InitTransform")));
        return XfProp ? static_cast<const FTransform*>(XfProp->ContainerPtrToValuePtr<void>(const_cast<void*>(RowPtr)))->GetLocation()
                      : FVector::ZeroVector;
    };

    UObject* StockAsset = NewObject<UObject>(GetTransientPackage(), InfoClass);
    UObject* AddedAsset = NewObject<UObject>(GetTransientPackage(), InfoClass);
    {
        FScriptArrayHelper StockArr(RowsProp, RowsProp->ContainerPtrToValuePtr<void>(StockAsset));
        StockArr.Resize(2);
        WriteRowId(StockArr.GetRawPtr(0), 1001);
        WriteRowId(StockArr.GetRawPtr(1), 1002);
        FScriptArrayHelper AddedArr(RowsProp, RowsProp->ContainerPtrToValuePtr<void>(AddedAsset));
        AddedArr.Resize(1);
        WriteRowId(AddedArr.GetRawPtr(0), 2001);
    }

    const FTransform MovedXf(FRotator(0.f, 45.f, 0.f).Quaternion(), FVector(123.f, 456.f, 78.f), FVector::OneVector);
    FP4NativePlacementPatch Patch;
    Patch.Remove.Add(1001);
    Patch.Move.Add(1002, MovedXf);
    Patch.AppendFromAssets.Add(AddedAsset);
    FString Error;
    {
        FP4ScopedPlacementPatch Scoped;
        if (!TestTrue(TEXT("Apply native placement patch: ") + Error, Scoped.Apply(StockAsset, Patch, Error)))
            return false;
        FScriptArrayHelper PatchedArr(RowsProp, RowsProp->ContainerPtrToValuePtr<void>(StockAsset));
        TestEqual(TEXT("Patched array has 2 rows (1 removed, 1 kept+moved, 1 appended)"), PatchedArr.Num(), 2);
        if (PatchedArr.Num() == 2)
        {
            TestEqual(TEXT("First remaining row is 1002"), ReadRowId(PatchedArr.GetRawPtr(0)), uint64(1002));
            TestTrue(TEXT("Moved row location matches"),
                ReadRowLocation(PatchedArr.GetRawPtr(0)).Equals(MovedXf.GetLocation(), 0.01f));
            TestEqual(TEXT("Appended row is 2001"), ReadRowId(PatchedArr.GetRawPtr(1)), uint64(2001));
        }
    }
    // After scope exit, the exact original rows are restored.
    {
        FScriptArrayHelper RestoredArr(RowsProp, RowsProp->ContainerPtrToValuePtr<void>(StockAsset));
        TestEqual(TEXT("Restored array has original 2 rows"), RestoredArr.Num(), 2);
        if (RestoredArr.Num() == 2)
        {
            TestEqual(TEXT("Original row 0 restored"), ReadRowId(RestoredArr.GetRawPtr(0)), uint64(1001));
            TestEqual(TEXT("Original row 1 restored"), ReadRowId(RestoredArr.GetRawPtr(1)), uint64(1002));
            TestTrue(TEXT("Original row 1 location restored"),
                ReadRowLocation(RestoredArr.GetRawPtr(1)).Equals(FVector::ZeroVector, 0.01f));
        }
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4WholeLevelNavStripTest, "P4MapKit.Export.WholeLevelNavStrip",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4WholeLevelNavStripTest::RunTest(const FString&)
{
    const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UPackage* Pkg = CreatePackage(*(TEXT("/Temp/P4WholeNavStrip_") + Id));
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, TEXT("P4WholeNavStrip"), Pkg, false);
    if (!TestNotNull(TEXT("World created"), World))
        return false;
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
    };
    FActorSpawnParameters Params;
    Params.OverrideLevel = World->PersistentLevel;
    ARecastNavMesh* ImportedNav = World->SpawnActor<ARecastNavMesh>(ARecastNavMesh::StaticClass(), FTransform::Identity, Params);
    ARecastNavMesh* EditorAddedNav = World->SpawnActor<ARecastNavMesh>(ARecastNavMesh::StaticClass(), FTransform::Identity, Params);
    if (!TestNotNull(TEXT("Imported nav spawned"), ImportedNav) ||
        !TestNotNull(TEXT("Editor-added nav spawned"), EditorAddedNav))
        return false;
    // Mark only ImportedNav as imported from the game via packed P4NativeLevelImported lines on World.
    const FString ImportedLine = World->GetName() + TEXT(".") + World->PersistentLevel->GetName() + TEXT(".") +
        ImportedNav->GetName() + TEXT(" | @class = /Script/NavigationSystem.RecastNavMesh");
    const FTCHARToUTF8 Plain(*ImportedLine);
    TArray<uint8> Packed;
    int32 Size = FCompression::CompressMemoryBound(NAME_Zlib, Plain.Length());
    Packed.SetNumUninitialized(Size);
    if (!TestTrue(TEXT("Compressed imported lines"),
            FCompression::CompressMemory(NAME_Zlib, Packed.GetData(), Size, Plain.Get(), Plain.Length())))
        return false;
    Packed.SetNum(Size);
    Pkg->GetMetaData()->SetValue(World, TEXT("P4NativeLevelImported"),
        *(FString::Printf(TEXT("%d:"), Plain.Length()) + FBase64::Encode(Packed)));
    TArray<TWeakObjectPtr<AActor>> EditorNav;
    P4EditorAddedNavigationActors(World, EditorNav);
    TestEqual(TEXT("Exactly one editor-added navigation actor detected"), EditorNav.Num(), 1);
    TestTrue(TEXT("Editor-added nav actor is selected, imported nav actor is kept"),
        EditorNav.Num() == 1 && EditorNav[0].Get() == EditorAddedNav);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4DirtyUnchangedRecoveredGameMasterTest,
    "P4MapKit.Export.DirtyUnchangedRecoveredGameMaster",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4DirtyUnchangedRecoveredGameMasterTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    FP4ExportModRequest Req;
    FP4ModNames Names;
    if (!P4ExportDriverTest::Request(*this, TEXT("selection.dirty.master"), TEXT("Selection Dirty Master"), Req, Names))
        return false;
    FP4ExportGameInventory Inventory;
    FString Error;
    if (!TestTrue(TEXT("Read game inventory: ") + Error,
            P4ReadExportGameInventory(Req.Tools, Req.GamePaksDirectory, Req.WorkDirectory, Inventory, Error)))
        return false;

    const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString MasterPkgName = TEXT("/Game/Carrot4/__KadanTestDirtyMaster_") + Id;
    const FString ChildPkgName = Names.PackageRoot / (TEXT("MI_DirtyMasterChild_") + Id);
    UPackage* MasterPkg = CreatePackage(*MasterPkgName);
    UMaterial* Master = NewObject<UMaterial>(MasterPkg, TEXT("M_DirtyMaster"), RF_Public | RF_Standalone);
    UPackage* ChildPkg = CreatePackage(*ChildPkgName);
    UMaterialInstanceConstant* Child =
        NewObject<UMaterialInstanceConstant>(ChildPkg, TEXT("MI_DirtyMasterChild"), RF_Public | RF_Standalone);
    if (!TestNotNull(TEXT("Master created"), Master) || !TestNotNull(TEXT("Child created"), Child))
        return false;
    Child->SetParentEditorOnly(Master);
    FAssetRegistryModule::AssetCreated(Master);
    FAssetRegistryModule::AssetCreated(Child);
    ON_SCOPE_EXIT
    {
        FAssetRegistryModule::AssetDeleted(Child);
        FAssetRegistryModule::AssetDeleted(Master);
        Child->ClearFlags(RF_Public | RF_Standalone);
        Master->ClearFlags(RF_Public | RF_Standalone);
        Child->Rename(nullptr, GetTransientPackage(),
            REN_DontCreateRedirectors | REN_NonTransactional | REN_ForceNoResetLoaders);
        Master->Rename(nullptr, GetTransientPackage(),
            REN_DontCreateRedirectors | REN_NonTransactional | REN_ForceNoResetLoaders);
        Child->MarkPendingKill();
        Master->MarkPendingKill();
    };

    FP4OriginalRecord Record;
    Record.Version = 2;
    Record.Package = MasterPkgName;
    Record.Class = TEXT("/Script/Engine.Material");
    Record.Kind = TEXT("material");
    Record.SourceDigest = TEXT("0123456789abcdef0123456789abcdef");
    Record.SourceDigestKind = TEXT("material-graph-v2-md5");
    Record.ComparisonSchema = TEXT("material-native-state-v1");
    Record.Fidelity = TEXT("recovered-pixel-contract");
    Record.ReferenceOnly = true;
    Record.ReadOnly = true;
    // Stamp intrinsic game-source UserData first (matching P4BuildMaterialFromGraph) before hashing native state.
    if (!TestTrue(TEXT("Recorded initial game source on master: ") + Error,
            P4MarkOriginalAsset(Master, Record, Error)))
        return false;
    Record.ComparisonDigest = P4MaterialComparisonState(Master, Error);
    if (!TestTrue(TEXT("Computed native material comparison digest: ") + Error, !Record.ComparisonDigest.IsEmpty()))
        return false;
    if (!TestTrue(TEXT("Marked original recovered game master record: ") + Error,
            P4MarkOriginalAsset(Master, Record, Error)))
        return false;

    const TArray<FP4ExportRoot> Roots = {
        {EP4ExportRootKind::Package, ChildPkgName}, {EP4ExportRootKind::Package, MasterPkgName}};
    const auto FindMasterRow = [&](const FP4ExportSelectionPreview& Preview) -> const FP4ExportSelectionRow*
    {
        return Preview.Rows.FindByPredicate(
            [&](const FP4ExportSelectionRow& Row) { return Row.Package == MasterPkgName; });
    };

    // 1. Dirty flag set (e.g. by Lightmass or shader caching) while native state is unchanged must NOT refuse.
    MasterPkg->SetDirtyFlag(true);
    FP4ExportSelectionPreview DirtyUnchanged;
    TestTrue(TEXT("Preview with dirty unchanged recovered master: ") + Error,
        P4PreviewExportSelection(Req.Mod, Roots, Inventory, {}, DirtyUnchanged, Error));
    const FP4ExportSelectionRow* DirtyRow = FindMasterRow(DirtyUnchanged);
    TestEqual(TEXT("No refusals for dirty unchanged recovered master"), DirtyUnchanged.Refused.Num(), 0);
    TestTrue(TEXT("Dirty unchanged recovered master resolves to UnchangedGame"),
        DirtyRow && DirtyRow->Disposition == EP4ExportDisposition::UnchangedGame);

    // 2. Populating UMaterial::ReferencedTextureGuids (as PostLoad() does in -d3d11 after shader compilation) must
    //    not change P4MaterialComparisonState or cause a false export refusal.
    if (FArrayProperty* GuidsProp = FindFProperty<FArrayProperty>(UMaterial::StaticClass(), TEXT("ReferencedTextureGuids")))
    {
        auto* Guids = GuidsProp->ContainerPtrToValuePtr<TArray<FGuid>>(Master);
        Guids->Add(FGuid::NewGuid());
        Guids->Add(FGuid::NewGuid());
    }
    MasterPkg->SetDirtyFlag(false);
    const FString AfterGuidsDigest = P4MaterialComparisonState(Master, Error);
    TestEqual(TEXT("ReferencedTextureGuids cache does not alter native material comparison digest"),
        AfterGuidsDigest, Record.ComparisonDigest);
    FP4ExportSelectionPreview AfterGuids;
    TestTrue(TEXT("Preview after ReferencedTextureGuids population: ") + Error,
        P4PreviewExportSelection(Req.Mod, Roots, Inventory, {}, AfterGuids, Error));
    const FP4ExportSelectionRow* GuidsRow = FindMasterRow(AfterGuids);
    TestEqual(TEXT("No refusals after ReferencedTextureGuids population"), AfterGuids.Refused.Num(), 0);
    TestTrue(TEXT("Master resolves to UnchangedGame after ReferencedTextureGuids population"),
        GuidsRow && GuidsRow->Disposition == EP4ExportDisposition::UnchangedGame);

    // 3. Actual native content edit MUST still refuse even if the dirty flag is cleared.
    Master->TwoSided = !Master->TwoSided;
    MasterPkg->SetDirtyFlag(false);
    FP4ExportSelectionPreview ActuallyEdited;
    TestTrue(TEXT("Preview with edited recovered master: ") + Error,
        P4PreviewExportSelection(Req.Mod, Roots, Inventory, {}, ActuallyEdited, Error));
    const FP4ExportSelectionRow* EditedRow = FindMasterRow(ActuallyEdited);
    TestEqual(TEXT("Edited recovered master is refused"), ActuallyEdited.Refused.Num(), 1);
    TestTrue(TEXT("Edited recovered master resolves to NeedsReplacementProof"),
        EditedRow && EditedRow->Disposition == EP4ExportDisposition::NeedsReplacementProof);

    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4DirtyUnchangedParticleAndCascadeOpenTest,
    "P4MapKit.Export.DirtyUnchangedParticleAndCascadeOpen",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4DirtyUnchangedParticleAndCascadeOpenTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    FP4ExportModRequest Req;
    FP4ModNames Names;
    if (!P4ExportDriverTest::Request(*this, TEXT("selection.dirty.particle"), TEXT("Selection Dirty Particle"), Req, Names))
        return false;
    FP4ExportGameInventory Inventory;
    FString Error;
    if (!TestTrue(TEXT("Read game inventory: ") + Error,
            P4ReadExportGameInventory(Req.Tools, Req.GamePaksDirectory, Req.WorkDirectory, Inventory, Error)))
        return false;

    const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString ParticlePkgName = TEXT("/Game/Carrot4/__KadanTestDirtyParticle_") + Id;
    UPackage* ParticlePkg = CreatePackage(*ParticlePkgName);
    UParticleSystem* System = P4NewRecoveredParticleSystem(ParticlePkg, TEXT("PS_TestCascade"), RF_Public | RF_Standalone);
    if (!TestNotNull(TEXT("Recovered particle system created"), System))
        return false;
    auto* Emitter = NewObject<UParticleSpriteEmitter>(System, TEXT("ParticleSpriteEmitter_0"));
    auto* Lod = NewObject<UParticleLODLevel>(Emitter, TEXT("ParticleLODLevel_0"));
    auto* Required = NewObject<UParticleModuleRequired>(System, TEXT("ParticleModuleRequired_0"));
    auto* Spawn = NewObject<UParticleModuleSpawn>(System, TEXT("ParticleModuleSpawn_0"));
    Lod->Level = 0;
    Lod->bEnabled = true;
    Lod->RequiredModule = Required;
    Lod->SpawnModule = Spawn;
    Required->RandomImageTime = 1.0f;
    Emitter->LODLevels.Add(Lod);
    System->Emitters.Add(Emitter);
    System->LODDistances.Add(0.0f);
    System->UpdateAllModuleLists();
    System->SetupLODValidity();
    System->BuildEmitters();
    System->SetupSoloing();
    FAssetRegistryModule::AssetCreated(System);
    ON_SCOPE_EXIT
    {
        if (GEditor)
            if (UAssetEditorSubsystem* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
                Editors->CloseAllEditorsForAsset(System);
        FAssetRegistryModule::AssetDeleted(System);
        System->ClearFlags(RF_Public | RF_Standalone);
        System->Rename(nullptr, GetTransientPackage(),
            REN_DontCreateRedirectors | REN_NonTransactional | REN_ForceNoResetLoaders);
        System->MarkPendingKill();
    };

    FP4OriginalRecord Record;
    Record.Version = 2;
    Record.Package = ParticlePkgName;
    Record.Class = P4RecoveredParticleSystemClass()->GetPathName();
    Record.Kind = TEXT("object");
    Record.SourceDigest = TEXT("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    Record.SourceDigestKind = TEXT("header-body-sha256-v1");
    Record.ComparisonSchema = TEXT("object-lines-v1");
    Record.Fidelity = TEXT("complete");
    Record.ReferenceOnly = false;
    Record.ReadOnly = false;
    TArray<FString> BeforeCascadeLines;
    Record.ComparisonDigest = P4OriginalObjectAssetStateAndLines(System, BeforeCascadeLines);
    if (!TestTrue(TEXT("Computed particle comparison digest"), !Record.ComparisonDigest.IsEmpty()) ||
        !TestTrue(TEXT("Marked original particle record: ") + Error, P4MarkOriginalAsset(System, Record, Error)))
        return false;

    const TArray<FP4ExportRoot> Roots = {{EP4ExportRootKind::Package, ParticlePkgName}};
    const auto FindRow = [&](const FP4ExportSelectionPreview& Preview) -> const FP4ExportSelectionRow*
    {
        return Preview.Rows.FindByPredicate(
            [&](const FP4ExportSelectionRow& Row) { return Row.Package == ParticlePkgName; });
    };

    // 1. Spurious dirty flag on an unchanged held particle system must NOT refuse export.
    ParticlePkg->SetDirtyFlag(true);
    FP4ExportSelectionPreview DirtyUnchanged;
    TestTrue(TEXT("Preview with dirty unchanged particle: ") + Error,
        P4PreviewExportSelection(Req.Mod, Roots, Inventory, {}, DirtyUnchanged, Error));
    const FP4ExportSelectionRow* DirtyRow = FindRow(DirtyUnchanged);
    TestEqual(TEXT("No refusals for dirty unchanged particle"), DirtyUnchanged.Refused.Num(), 0);
    TestTrue(TEXT("Dirty unchanged particle resolves to UnchangedGame"),
        DirtyRow && DirtyRow->Disposition == EP4ExportDisposition::UnchangedGame);
    ParticlePkg->SetDirtyFlag(false);

    // 2. Opening the particle system in Cascade creates UInterpCurveEdSetup and sets CurveEdSetup
    //    without any user edits; comparison must remain Equal and export must not refuse.
    if (TestNotNull(TEXT("GEditor available for Cascade open"), GEditor))
    {
        UAssetEditorSubsystem* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
        if (TestNotNull(TEXT("AssetEditorSubsystem available"), Editors))
        {
            TestTrue(TEXT("Cascade opens particle system"), Editors->OpenEditorForAsset(System));
            TestNotNull(TEXT("Cascade created CurveEdSetup subobject on open"), System->CurveEdSetup);
            Editors->CloseAllEditorsForAsset(System);
        }
    }
    const FP4OriginalDiagnostic AfterCascadeDiag = P4DiagnoseOriginalAsset(System);
    if (AfterCascadeDiag.Comparison != EP4OriginalComparison::Equal)
    {
        TArray<FString> AfterCascadeLines;
        P4OriginalObjectAssetStateAndLines(System, AfterCascadeLines);
        for (const FString& Line : BeforeCascadeLines)
            if (!AfterCascadeLines.Contains(Line))
                AddError(TEXT("Cascade removed line: ") + Line);
        for (const FString& Line : AfterCascadeLines)
            if (!BeforeCascadeLines.Contains(Line))
                AddError(TEXT("Cascade added line: ") + Line);
    }
    TestTrue(TEXT("Particle stays Equal after Cascade open/close"),
        AfterCascadeDiag.Comparison == EP4OriginalComparison::Equal);
    FP4ExportSelectionPreview AfterCascade;
    TestTrue(TEXT("Preview after Cascade open/close: ") + Error,
        P4PreviewExportSelection(Req.Mod, Roots, Inventory, {}, AfterCascade, Error));
    const FP4ExportSelectionRow* CascadeRow = FindRow(AfterCascade);
    TestEqual(TEXT("No refusals after Cascade open/close"), AfterCascade.Refused.Num(), 0);
    TestTrue(TEXT("Particle resolves to UnchangedGame after Cascade open/close"),
        CascadeRow && CascadeRow->Disposition == EP4ExportDisposition::UnchangedGame);

    // 3. Real edit to particle parameters MUST still compare Different and refuse export.
    Required->EmitterDuration += 1.0f;
    ParticlePkg->SetDirtyFlag(false);
    const FP4OriginalDiagnostic EditedDiag = P4DiagnoseOriginalAsset(System);
    TestTrue(TEXT("Edited particle compares Different"),
        EditedDiag.Comparison == EP4OriginalComparison::Different);
    FP4ExportSelectionPreview Edited;
    TestTrue(TEXT("Preview with edited particle: ") + Error,
        P4PreviewExportSelection(Req.Mod, Roots, Inventory, {}, Edited, Error));
    const FP4ExportSelectionRow* EditedRow = FindRow(Edited);
    TestEqual(TEXT("Edited particle is refused"), Edited.Refused.Num(), 1);
    TestTrue(TEXT("Edited particle resolves to NeedsReplacementProof"),
        EditedRow && EditedRow->Disposition == EP4ExportDisposition::NeedsReplacementProof);

    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ResetGameAssetTest, "P4MapKit.Export.ResetGameAsset",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ResetGameAssetTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    FP4ExportModRequest Req;
    FP4ModNames Names;
    if (!P4ExportDriverTest::Request(*this, TEXT("selection.reset.game"), TEXT("Selection Reset Game"), Req, Names))
        return false;
    FP4ExportGameInventory Inventory;
    FString Error;
    if (!TestTrue(TEXT("Read game inventory: ") + Error,
            P4ReadExportGameInventory(Req.Tools, Req.GamePaksDirectory, Req.WorkDirectory, Inventory, Error)))
        return false;

    FP4KadanImportSettings Settings;
    Settings.GamePaks = Req.GamePaksDirectory;
    Settings.Retoc = Req.Tools.Retoc;
    Settings.Repak = Req.Tools.Repak;
    Settings.GameFolder = P4KadanCatalogGameFolder();
    Settings.AllowGameBackedLevels = true;

    // 1. Mod packages are refused cleanly.
    FString ModError;
    TestFalse(TEXT("Mod package cannot be reset to game"),
        P4KadanResetGameAsset(Settings, Names.PackageRoot / TEXT("M_NotAGameAsset"), ModError));
    TestTrue(TEXT("Refusal explains why mod package cannot reset"), !ModError.IsEmpty());

    // 2. Import a real stock Pikmin 4 particle system, edit + dirty it, verify export refuses,
    //    then reset it in-place with P4KadanResetGameAsset and verify it returns to stock Equal.
    const FString TargetPkg = TEXT("/Game/Carrot4/Effects/Player/Npc/PS_eft_Npc_LeafLight00");
    if (!TestTrue(TEXT("Initial import/reset of LeafLight00 succeeds: ") + Error,
            P4KadanResetGameAsset(Settings, TargetPkg, Error)))
        return false;

    const FString TargetObjPath = TargetPkg + TEXT(".PS_eft_Npc_LeafLight00");
    UParticleSystem* System = LoadObject<UParticleSystem>(nullptr, *TargetObjPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!TestNotNull(TEXT("LeafLight00 loaded after import"), System))
        return false;
    UParticleModuleRequired* Required = (System->Emitters.Num() && System->Emitters[0] &&
                                            System->Emitters[0]->LODLevels.Num() && System->Emitters[0]->LODLevels[0])
        ? System->Emitters[0]->LODLevels[0]->RequiredModule
        : nullptr;
    if (!TestNotNull(TEXT("LeafLight00 has RequiredModule"), Required))
        return false;
    const float OriginalDuration = Required->EmitterDuration;

    // Mutate and dirty the particle system so export refuses it.
    Required->EmitterDuration = OriginalDuration + 5.0f;
    System->GetOutermost()->SetDirtyFlag(true);
    TestTrue(TEXT("Edited LeafLight00 compares Different"),
        P4DiagnoseOriginalAsset(System).Comparison == EP4OriginalComparison::Different);

    const TArray<FP4ExportRoot> Roots = {{EP4ExportRootKind::Package, TargetPkg}};
    FP4ExportSelectionPreview BeforeReset;
    TestTrue(TEXT("Preview edited LeafLight00: ") + Error,
        P4PreviewExportSelection(Req.Mod, Roots, Inventory, {}, BeforeReset, Error));
    TestEqual(TEXT("Edited LeafLight00 is refused before reset"), BeforeReset.Refused.Num(), 1);

    // Reset to stock game asset in-place.
    if (!TestTrue(TEXT("P4KadanResetGameAsset resets edited LeafLight00: ") + Error,
            P4KadanResetGameAsset(Settings, TargetPkg, Error)))
        return false;

    UParticleSystem* Reloaded = LoadObject<UParticleSystem>(nullptr, *TargetObjPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!TestNotNull(TEXT("LeafLight00 loaded after reset"), Reloaded))
        return false;
    UParticleModuleRequired* ReloadedRequired =
        (Reloaded->Emitters.Num() && Reloaded->Emitters[0] && Reloaded->Emitters[0]->LODLevels.Num() &&
            Reloaded->Emitters[0]->LODLevels[0])
        ? Reloaded->Emitters[0]->LODLevels[0]->RequiredModule
        : nullptr;
    TestTrue(TEXT("Reset LeafLight00 is clean (not dirty)"), !Reloaded->GetOutermost()->IsDirty());
    TestTrue(TEXT("Reset LeafLight00 restores original EmitterDuration"),
        ReloadedRequired && FMath::IsNearlyEqual(ReloadedRequired->EmitterDuration, OriginalDuration));
    TestTrue(TEXT("Reset LeafLight00 compares Equal"),
        P4DiagnoseOriginalAsset(Reloaded).Comparison == EP4OriginalComparison::Equal);

    FP4ExportSelectionPreview AfterReset;
    TestTrue(TEXT("Preview reset LeafLight00: ") + Error,
        P4PreviewExportSelection(Req.Mod, Roots, Inventory, {}, AfterReset, Error));
    TestEqual(TEXT("No refusals after reset"), AfterReset.Refused.Num(), 0);
    const FP4ExportSelectionRow* Row = AfterReset.Rows.FindByPredicate(
        [&](const FP4ExportSelectionRow& Candidate) { return Candidate.Package == TargetPkg; });
    TestTrue(TEXT("Reset LeafLight00 resolves to UnchangedGame"),
        Row && Row->Disposition == EP4ExportDisposition::UnchangedGame);

    // Also verify opening & closing the real Cascade editor on this real Pikmin 4 particle
    // system keeps it Equal and UnchangedGame.
    if (GEditor)
    {
        if (UAssetEditorSubsystem* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
        {
            TestTrue(TEXT("Cascade opens real LeafLight00"), Editors->OpenEditorForAsset(Reloaded));
            TestNotNull(TEXT("Cascade created CurveEdSetup on real LeafLight00"), Reloaded->CurveEdSetup);
            Editors->CloseAllEditorsForAsset(Reloaded);
        }
    }
    TestTrue(TEXT("Real LeafLight00 stays Equal after Cascade open/close"),
        P4DiagnoseOriginalAsset(Reloaded).Comparison == EP4OriginalComparison::Equal);
    FP4ExportSelectionPreview AfterRealCascade;
    TestTrue(TEXT("Preview real LeafLight00 after Cascade open/close: ") + Error,
        P4PreviewExportSelection(Req.Mod, Roots, Inventory, {}, AfterRealCascade, Error));
    TestEqual(TEXT("No refusals on real LeafLight00 after Cascade open/close"), AfterRealCascade.Refused.Num(), 0);

    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ExportSelectionCleanOriginalCacheTest,
    "P4MapKit.Export.Selection.CleanOriginalCache",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ExportSelectionCleanOriginalCacheTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    FP4ExportModRequest Req;
    FP4ModNames Names;
    if (!P4ExportDriverTest::Request(*this, TEXT("selection.clean.cache"), TEXT("Selection Clean Cache"), Req, Names))
        return false;
    FP4ExportGameInventory Inventory;
    FString Error;
    if (!TestTrue(TEXT("Read game inventory: ") + Error,
            P4ReadExportGameInventory(Req.Tools, Req.GamePaksDirectory, Req.WorkDirectory, Inventory, Error)))
        return false;

    const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
    const FString ParticlePkgName = TEXT("/Game/Carrot4/Effects/P4Test_CleanCache_") + Suffix;
    UPackage* ParticlePkg = CreatePackage(*ParticlePkgName);
    auto* System = NewObject<UParticleSystem>(
        ParticlePkg, P4RecoveredParticleSystemClass(), *FPackageName::GetShortName(ParticlePkgName),
        RF_Public | RF_Standalone);
    if (!TestNotNull(TEXT("Recovered particle system created"), System))
        return false;
    auto* Emitter = NewObject<UParticleSpriteEmitter>(System, TEXT("ParticleSpriteEmitter_0"));
    auto* Lod = NewObject<UParticleLODLevel>(Emitter, TEXT("ParticleLODLevel_0"));
    auto* Required = NewObject<UParticleModuleRequired>(System, TEXT("ParticleModuleRequired_0"));
    auto* Spawn = NewObject<UParticleModuleSpawn>(System, TEXT("ParticleModuleSpawn_0"));
    Lod->Level = 0;
    Lod->bEnabled = true;
    Lod->RequiredModule = Required;
    Lod->SpawnModule = Spawn;
    Required->RandomImageTime = 1.0f;
    Emitter->LODLevels.Add(Lod);
    System->Emitters.Add(Emitter);
    System->LODDistances.Add(0.0f);
    System->UpdateAllModuleLists();
    System->SetupLODValidity();
    System->BuildEmitters();
    System->SetupSoloing();
    FAssetRegistryModule::AssetCreated(System);
    ON_SCOPE_EXIT
    {
        FAssetRegistryModule::AssetDeleted(System);
        System->ClearFlags(RF_Public | RF_Standalone);
        System->Rename(nullptr, GetTransientPackage(),
            REN_DontCreateRedirectors | REN_NonTransactional | REN_ForceNoResetLoaders);
        System->MarkPendingKill();
    };

    FP4OriginalRecord Record;
    Record.Version = 2;
    Record.Package = ParticlePkgName;
    Record.Class = P4RecoveredParticleSystemClass()->GetPathName();
    Record.Kind = TEXT("object");
    Record.SourceDigest = TEXT("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    Record.SourceDigestKind = TEXT("header-body-sha256-v1");
    Record.ComparisonSchema = TEXT("object-lines-v1");
    Record.Fidelity = TEXT("complete");
    Record.ComparisonDigest = P4OriginalObjectAssetState(System);
    if (!TestTrue(TEXT("Computed comparison digest"), !Record.ComparisonDigest.IsEmpty()) ||
        !TestTrue(TEXT("Marked original record: ") + Error, P4MarkOriginalAsset(System, Record, Error)))
        return false;
    ParticlePkg->SetDirtyFlag(false);

    int32 CookSaves = 0;
    const FDelegateHandle SaveHandle = UPackage::PreSavePackageEvent.AddLambda(
        [&CookSaves, ParticlePkg](UPackage* Saving)
        {
            if (Saving == ParticlePkg)
                ++CookSaves;
        });
    ON_SCOPE_EXIT
    {
        UPackage::PreSavePackageEvent.Remove(SaveHandle);
    };

    const TArray<FP4ExportRoot> Roots = {{EP4ExportRootKind::Package, ParticlePkgName}};
    FP4CleanOriginalCache Cache;

    // 1. Cold pass cooks once and caches Equal result.
    FP4ExportSelectionPreview First;
    TestTrue(TEXT("Cold cached preview succeeds: ") + Error,
        P4PreviewExportSelection(Req.Mod, Roots, Inventory, {}, First, Error, &Cache));
    TestEqual(TEXT("Cold pass runs one diagnostic cook"), CookSaves, 1);
    TestEqual(TEXT("Clean original cache stores entry"), Cache.Num(), 1);
    TestEqual(TEXT("Cold pass has no refusals"), First.Refused.Num(), 0);

    // 2. Second pass on clean untouched package hits cache with 0 diagnostic cooks.
    CookSaves = 0;
    FP4ExportSelectionPreview Second;
    TestTrue(TEXT("Warm cached preview succeeds: ") + Error,
        P4PreviewExportSelection(Req.Mod, Roots, Inventory, {}, Second, Error, &Cache));
    TestEqual(TEXT("Warm pass skips diagnostic cook"), CookSaves, 0);
    TestEqual(TEXT("Warm pass has no refusals"), Second.Refused.Num(), 0);

    // 3. Marking dirty + editing bypasses cache and catches the edit.
    CookSaves = 0;
    Required->EmitterDuration += 1.0f;
    ParticlePkg->SetDirtyFlag(true);
    FP4ExportSelectionPreview DirtyEdited;
    TestTrue(TEXT("Dirty edited preview succeeds: ") + Error,
        P4PreviewExportSelection(Req.Mod, Roots, Inventory, {}, DirtyEdited, Error, &Cache));
    TestEqual(TEXT("Dirty package bypasses cache and runs diagnostic cook"), CookSaves, 1);
    TestEqual(TEXT("Dirty edited asset is refused"), DirtyEdited.Refused.Num(), 1);

    // 4. Even if clean flag is cleared, a changed package GUID bypasses cache.
    CookSaves = 0;
    ParticlePkg->SetDirtyFlag(false);
    ParticlePkg->SetGuid(FGuid::NewGuid());
    FP4ExportSelectionPreview GuidChanged;
    TestTrue(TEXT("GUID-changed edited preview succeeds: ") + Error,
        P4PreviewExportSelection(Req.Mod, Roots, Inventory, {}, GuidChanged, Error, &Cache));
    TestEqual(TEXT("Changed GUID bypasses cache"), CookSaves, 1);
    TestEqual(TEXT("GUID-changed edited asset is still refused"), GuidChanged.Refused.Num(), 1);

    // 5. Passing nullptr cache (actual export) always performs a live diagnostic cook.
    CookSaves = 0;
    Required->EmitterDuration -= 1.0f;
    FP4ExportSelectionPreview Uncached;
    TestTrue(TEXT("Uncached preview succeeds: ") + Error,
        P4PreviewExportSelection(Req.Mod, Roots, Inventory, {}, Uncached, Error, nullptr));
    TestEqual(TEXT("Uncached preview runs live diagnostic cook"), CookSaves, 1);
    TestEqual(TEXT("Restored asset has no refusals"), Uncached.Refused.Num(), 0);

    return !HasAnyErrors();
}
#endif
