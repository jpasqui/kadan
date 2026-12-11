#if P4_MAPKIT_TESTS
#include "P4CreatorSource.h"
#include "P4CurrentGameRegistry.h"
#include "P4ExportDriver.h"
#include "P4GameBuild.h"
#include "P4KadanEdenOutput.h"
#include "P4KadanImport.h"
#include "P4KadanPathDefaults.h"
#include "P4KadanSourceAcquire.h"
#include "P4KadanSourceCatalog.h"
#include "P4NativeCustomCompilerBridge.h"
#include "P4OriginalRecord.h"
#include "P4MapKitCore/material_family_registry.h"
#include "P4MapKitCore/material_source_recovery.h"
#include "P4MapKitCore/own_sage_payload.h"
#include "P4MapKitCore/package_reader.h"
#include "P4MapKitCore/sage_decompile.h"
#include "P4MapKitCore/sage_own_map.h"
#include "AssetRegistryModule.h"
#include "Components/DecalComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Interfaces/IPluginManager.h"
#include "LandscapeProxy.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
bool WriteEmptyBytes(const FString& Path, int32 Size = 16)
{
    TArray<uint8> Bytes;
    Bytes.SetNumZeroed(Size);
    return IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true) &&
        FFileHelper::SaveArrayToFile(Bytes, *Path);
}

bool LoadStdBytes(const FString& Path, std::vector<std::uint8_t>& Out)
{
    TArray<uint8> Raw;
    if (!FFileHelper::LoadFileToArray(Raw, *Path))
        return false;
    Out.assign(Raw.GetData(), Raw.GetData() + Raw.Num());
    return true;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4Switch2CreatorCompileAndEmulatorTest,
    "P4MapKit.Switch2.CreatorCompileAndEmulator",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4Switch2CreatorCompileAndEmulatorTest::RunTest(const FString&)
{
    const FString TempRoot = FPaths::ConvertRelativePathToFull(
        FPaths::ProjectSavedDir() / TEXT("P4MapKit/Switch2Test") /
        FGuid::NewGuid().ToString(EGuidFormats::Digits));
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*TempRoot, false, true); };

    // 1. Lichii emulator discovery for Switch 2 Edition (0400B7C00933A000 only; never falls back to Switch 1 ID).
    {
        const FString Roaming1 = TempRoot / TEXT("roaming-sw2");
        const FString Sw2Dir = Roaming1 / TEXT("lichii/load/0400B7C00933A000");
        const FString Sw1Fallback = Roaming1 / TEXT("lichii/load/0100B7C00933A000");
        const FString EdenDir = Roaming1 / TEXT("eden/load/0100B7C00933A000");
        TestTrue(TEXT("create lichii sw2 dir"), IFileManager::Get().MakeDirectory(*Sw2Dir, true));
        TestTrue(TEXT("create lichii sw1 dir"), IFileManager::Get().MakeDirectory(*Sw1Fallback, true));
        TestTrue(TEXT("create eden dir"), IFileManager::Get().MakeDirectory(*EdenDir, true));

        const TArray<FP4KadanEmulatorOutput> Sw2Found = P4KadanFindEmulatorOutputs(Roaming1, true);
        TestEqual(TEXT("Switch 2 mode finds Lichii"), Sw2Found.Num(), 1);
        if (Sw2Found.Num() == 1)
        {
            TestEqual(TEXT("Switch 2 emulator name"), Sw2Found[0].Name, FString(TEXT("Lichii")));
            TestTrue(TEXT("Switch 2 uses 0400B7C00933A000"),
                FPaths::IsSamePath(Sw2Found[0].Directory, Sw2Dir));
        }

        const FString RoamingSw1Only = TempRoot / TEXT("roaming-sw1-only");
        const FString Sw1OnlyDir = RoamingSw1Only / TEXT("lichii/load/0100B7C00933A000");
        TestTrue(TEXT("create lichii sw1-only dir"), IFileManager::Get().MakeDirectory(*Sw1OnlyDir, true));
        const TArray<FP4KadanEmulatorOutput> Sw2Missing = P4KadanFindEmulatorOutputs(RoamingSw1Only, true);
        TestEqual(TEXT("Switch 2 mode does not fall back to Switch 1 title ID"), Sw2Missing.Num(), 0);

        const TArray<FP4KadanEmulatorOutput> Sw1Found = P4KadanFindEmulatorOutputs(Roaming1, false);
        bool FoundEden = false;
        for (const FP4KadanEmulatorOutput& E : Sw1Found)
            if (E.Name == TEXT("Eden"))
                FoundEden = true;
        TestTrue(TEXT("Switch 1 mode still discovers Eden"), FoundEden);
    }

    // 2. Build gating: demo-switch2 and unknown Switch 2 builds are refused.
    {
        const FString DemoPaks = TempRoot / TEXT("demo-paks");
        for (const TCHAR* Ext : {TEXT("pak"), TEXT("ucas"), TEXT("utoc")})
            WriteEmptyBytes(DemoPaks / (FString(TEXT("Carrot4-Sage.")) + Ext));
        TestTrue(TEXT("demo-switch2 is detected as Switch 2 family"), P4IsSwitch2Build(DemoPaks));
        TestFalse(TEXT("demo-switch2 is explicitly refused"), P4GameBuildUnsupported(DemoPaks).IsEmpty());

        const FString UnknownSw2Paks = TempRoot / TEXT("unknown-sw2-paks");
        for (const TCHAR* Ext : {TEXT("pak"), TEXT("ucas"), TEXT("utoc")})
            WriteEmptyBytes(UnknownSw2Paks / (FString(TEXT("pakchunk0-Sage.")) + Ext));
        WriteEmptyBytes(UnknownSw2Paks / TEXT("global.utoc"), 32);
        WriteEmptyBytes(UnknownSw2Paks / TEXT("global.ucas"), 32);
        TestTrue(TEXT("unknown Switch 2 build is detected as Switch 2 family"), P4IsSwitch2Build(UnknownSw2Paks));
        TestFalse(TEXT("unknown Switch 2 build is explicitly refused"),
            P4GameBuildUnsupported(UnknownSw2Paks).IsEmpty());
    }

    // 3. Switch 2 creator material compile (bSwitch2 = true, unified $Globals at BufferIndex 0) -> SF_GLSL_SAGE.
    if (!P4UseSwitchShaderRoute())
    {
        AddInfo(TEXT("P4UseSwitchShaderRoute is disabled; skipping Switch 2 creator compile check."));
        return true;
    }

    const FString MatLeaf = FString::Printf(TEXT("M_Switch2Creator_%s"),
        *FGuid::NewGuid().ToString(EGuidFormats::Digits));
    const FString MatPkgPath = TEXT("/Game/KadanSwitch2Test/") + MatLeaf;
    UPackage* MatPkg = CreatePackage(*MatPkgPath);
    TStrongObjectPtr<UMaterial> Material(NewObject<UMaterial>(MatPkg, *MatLeaf, RF_Public | RF_Standalone));
    ON_SCOPE_EXIT
    {
        if (Material.IsValid())
            Material->ClearFlags(RF_Public | RF_Standalone);
        if (MatPkg)
            MatPkg->ClearFlags(RF_Public | RF_Standalone);
    };
    Material->MaterialDomain = MD_Surface;
    Material->BlendMode = BLEND_Opaque;
    Material->SetShadingModel(MSM_DefaultLit);

    auto* BaseColor = NewObject<UMaterialExpressionVectorParameter>(Material.Get());
    BaseColor->ParameterName = TEXT("Tint");
    BaseColor->DefaultValue = FLinearColor(0.25f, 0.5f, 0.75f, 1.0f);
    Material->Expressions.Add(BaseColor);
    Material->BaseColor.Connect(0, BaseColor);

    auto* Roughness = NewObject<UMaterialExpressionScalarParameter>(Material.Get());
    Roughness->ParameterName = TEXT("Roughness");
    Roughness->DefaultValue = 0.4f;
    Material->Expressions.Add(Roughness);
    Material->Roughness.Connect(0, Roughness);

    Material->PreEditChange(nullptr);
    Material->PostEditChange();

    FP4CreatorMaterialCompileRequest Req;
    Req.CreatorMaterial = Material.Get();
    Req.RuntimeObjectPath = MatPkgPath + TEXT(".") + MatLeaf;
    Req.Instanced = true;
    Req.bSwitch2 = true;
    const FP4CreatorMaterialCompileResult Compiled = P4CompileCreatorMaterial(Req);
    if (!TestTrue(FString::Printf(TEXT("Switch 2 creator compile succeeded: %s"), *Compiled.Error),
            Compiled.Succeeded))
        return false;
    TestTrue(TEXT("Compiled Switch 2 map has programs"), Compiled.Programs.size() > 0);

    try
    {
        FP4CreatorMaterialCompileResult SageMap;
        FString SageErr;
        if (!TestTrue(TEXT("P4ConvertCreatorShaderMapToSage succeeded"),
                P4ConvertCreatorShaderMapToSage(Compiled, SageMap, SageErr)))
        {
            AddError(SageErr);
            return false;
        }
        TestEqual(TEXT("Sage map preserves program count"), SageMap.Programs.size(), Compiled.Programs.size());

        // Verify frozen platform is 40 (SF_GLSL_SAGE) and every program is a valid SM86 Sage payload.
        const auto Range = P4MapKit::CustomMaterial::OwnSage::FrozenRange(SageMap.Block);
        TestTrue(TEXT("Sage frozen range valid"), Range.second >= 96 && Range.first + Range.second <= SageMap.Block.size());
        if (Range.second >= 96)
            TestEqual(TEXT("Sage frozen platform is 40"),
                int32(SageMap.Block[Range.first + 88]),
                int32(P4MapKit::CustomMaterial::OwnSage::SageShaderPlatform));

        int32 PixelProgramsLifted = 0;
        for (std::size_t Idx = 0; Idx < SageMap.Programs.size(); ++Idx)
        {
            const auto& Sw1Prog = Compiled.Programs[Idx];
            const auto& Prog = SageMap.Programs[Idx];
            const auto Sw1Parsed = P4MapKit::CustomMaterial::OwnSage::ReadSwitchPayload(Sw1Prog);
            // Verify unified $Globals on Switch 2 compile: any loose global array uses BufferIndex 0 (type_name == 0).
            for (const auto& Arr : Sw1Parsed.packed_globals)
                TestEqual(TEXT("Switch 2 compile loose global array uses unified BufferIndex 0"),
                    int32(Arr.type_name), 0);

            TestTrue(TEXT("Converted program is Sage SM86 payload"), P4MapKit::SageDecompile::IsSagePayload(Prog));
            const auto Parsed = P4MapKit::CustomMaterial::OwnSage::ReadPayload(Prog);
            TestTrue(TEXT("Sage globals_buffer and globals_bytes agree"),
                (Parsed.bindings.globals_buffer < 0) == (Parsed.bindings.globals_bytes == 0));
            if (Parsed.bindings.stage == P4MapKit::CustomMaterial::OwnSage::Stage::Pixel)
            {
                P4MapKit::CustomMaterial::ShaderBindings LiftedBindings;
                std::vector<std::string> LiftedLines;
                P4MapKit::SageDecompile::LiftPixelPayload(Prog, LiftedBindings, LiftedLines);
                TestTrue(TEXT("Lifted Sage pixel shader has NVASM lines"), !LiftedLines.empty());
                ++PixelProgramsLifted;
            }
        }
        TestTrue(TEXT("Lifted at least one converted Switch 2 pixel shader"), PixelProgramsLifted > 0);
    }
    catch (const std::exception& E)
    {
        AddError(FString::Printf(TEXT("ConvertOwnMapToSage / LiftPixelPayload threw: %s"), UTF8_TO_TCHAR(E.what())));
        return false;
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4Switch2RealPaksCatalogAndRecoveryTest,
    "P4MapKit.Switch2.RealPaksCatalogAndRecovery",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4Switch2RealPaksCatalogAndRecoveryTest::RunTest(const FString&)
{
    const FString Switch2Paks = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_SWITCH2_PAKS"));
    if (Switch2Paks.IsEmpty() || !IFileManager::Get().DirectoryExists(*Switch2Paks))
    {
        AddInfo(TEXT("P4MapKit test not run. Set P4_SWITCH2_PAKS to a 2.0.0-switch2 Paks folder to run."));
        return true;
    }

    // 1. Identify real 2.0.0-switch2 Paks build.
    FP4GameBuildInfo Info;
    FString Err;
    if (!TestTrue(TEXT("P4ResolveGameBuild succeeds on 2.0.0-switch2"),
            P4ResolveGameBuild(Switch2Paks, Info, Err)))
    {
        AddError(Err);
        return false;
    }
    TestNotNull(TEXT("Resolved known Switch 2 build"), Info.Build);
    if (Info.Build)
        TestEqual(TEXT("Build id is 2.0.0-switch2"), FString(UTF8_TO_TCHAR(Info.Build->Id)),
            FString(TEXT("2.0.0-switch2")));
    TestEqual(TEXT("Container stem is pakchunk0-Sage"), Info.Container, FString(TEXT("pakchunk0-Sage")));
    TestEqual(TEXT("Engine version is UE4_27"), Info.Engine, FString(TEXT("UE4_27")));
    TestEqual(TEXT("Shader archive is SF_GLSL_SAGE"), Info.ShaderArchive,
        FString(TEXT("ShaderArchive-Carrot4_Chunk0-SF_GLSL_SAGE.ushaderbytecode")));
    TestTrue(TEXT("P4IsSwitch2Build returns true"), P4IsSwitch2Build(Switch2Paks));
    TestTrue(TEXT("P4GameBuildUnsupported accepts 2.0.0-switch2"), P4GameBuildUnsupported(Switch2Paks).IsEmpty());

    // Locate retoc/repak via P4_NATIVE_RETOC/P4_NATIVE_REPAK (set by dev_tests.py) with P4KadanDiscoverPaths fallback.
    FP4KadanPathDefaults CurrentPaths;
    CurrentPaths.Retoc = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_RETOC"));
    CurrentPaths.Repak = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_REPAK"));
    const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Kadan"));
    const FP4KadanPathDefaults Found = P4KadanDiscoverPaths(CurrentPaths,
        Plugin.IsValid() ? Plugin->GetBaseDir() : FString(),
        FPaths::ProjectDir(), FPaths::ProjectSavedDir(),
        FPlatformMisc::GetEnvironmentVariable(TEXT("PATH")));
    if (!TestFalse(TEXT("Found retoc tool"), Found.Retoc.IsEmpty()) ||
        !TestFalse(TEXT("Found repak tool"), Found.Repak.IsEmpty()))
        return false;

    FP4KadanImportSettings Settings;
    Settings.Retoc = Found.Retoc;
    Settings.Repak = Found.Repak;
    Settings.GamePaks = Switch2Paks;
    Settings.GameFolder = Switch2Paks;
    Settings.ShaderArchive.Empty();

    const FString TempRoot = FPaths::ConvertRelativePathToFull(
        FPaths::ProjectSavedDir() / TEXT("P4MapKit/Switch2RealPaksTest") /
        FGuid::NewGuid().ToString(EGuidFormats::Digits));
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*TempRoot, false, true); };
    Settings.ConvertedCache = TempRoot / TEXT("ConvertedCache");

    // 2. Read UE 4.27 AssetRegistry v8 via P4AcquireCurrentGameRegistry.
    FP4ExportContainerTools Tools;
    Tools.Retoc = Settings.Retoc;
    Tools.Repak = Settings.Repak;
    FP4CurrentGameRegistryPtr Registry;
    if (!TestTrue(TEXT("P4AcquireCurrentGameRegistry decodes UE 4.27 AssetRegistry v8"),
            P4AcquireCurrentGameRegistry(Tools, Switch2Paks, TempRoot / TEXT("RegistryWork"), Registry, Err)))
    {
        AddError(Err);
        return false;
    }
    TArray<FString> PackageNames;
    TestTrue(TEXT("Registry lists package names"), Registry->PackageNames(PackageNames, Err));
    TestTrue(FString::Printf(TEXT("Registry has >10000 packages (got %d)"), PackageNames.Num()),
        PackageNames.Num() > 10000);

    TArray<FString> Masters, Instances;
    TestTrue(TEXT("Registry lists material packages"), Registry->MaterialPackages(Masters, Instances, Err));
    TestTrue(FString::Printf(TEXT("Registry has >100 material masters (got %d)"), Masters.Num()),
        Masters.Num() > 100);
    TestTrue(FString::Printf(TEXT("Registry has >1000 material instances (got %d)"), Instances.Num()),
        Instances.Num() > 1000);

    P4MapKit::Material::FMaterialRegistryFamily GroundFamily;
    TestTrue(TEXT("Registry finds M_stg_Ground_Opaque_00_Master family"),
        Registry->Family(TEXT("/Game/Carrot4/MasterMaterial/stg/M_stg_Ground_Opaque_00_Master"), GroundFamily, Err));

    // 3. Read source catalog (retoc list --path across Switch 2 containers).
    FP4KadanSourceCatalog Catalog;
    if (!TestTrue(TEXT("P4KadanReadSourceCatalog reads 2.0.0-switch2 containers"),
            P4KadanReadSourceCatalog(Switch2Paks, Settings.Retoc, Catalog, Err)))
    {
        AddError(Err);
        return false;
    }
    TestTrue(FString::Printf(TEXT("Catalog has >10000 rows (got %d)"), Catalog.Rows.Num()),
        Catalog.Rows.Num() > 10000);

    // 4. Acquire M_stg_Ground_Opaque_00_Master + SF_GLSL_SAGE archive and recover its surface graph!
    FP4KadanSourceInputs Acquired;
    if (!TestTrue(TEXT("Acquire M_stg_Ground_Opaque_00_Master from 2.0.0-switch2"),
            P4KadanAcquireSourceClosure(Settings,
                {TEXT("/Game/Carrot4/MasterMaterial/stg/M_stg_Ground_Opaque_00_Master")}, Acquired, Err)))
    {
        AddError(Err);
        return false;
    }
    FString ArchivePath;
    if (!TestTrue(TEXT("Acquire SF_GLSL_SAGE shader archive from 2.0.0-switch2"),
            P4KadanAcquireShaderArchive(Settings, ArchivePath, Err)))
    {
        AddError(Err);
        return false;
    }

    const FString HeaderPath = Acquired.Root / TEXT("Carrot4/Content/Carrot4/MasterMaterial/stg/M_stg_Ground_Opaque_00_Master.uasset");
    const FString BodyPath = Acquired.Root / TEXT("Carrot4/Content/Carrot4/MasterMaterial/stg/M_stg_Ground_Opaque_00_Master.uexp");
    std::vector<std::uint8_t> HeaderBytes, ArchiveBytes;
    auto BodyBytes = std::make_shared<std::vector<std::uint8_t>>();
    if (!TestTrue(TEXT("Read acquired Switch 2 material uasset/uexp and SF_GLSL_SAGE archive"),
            LoadStdBytes(HeaderPath, HeaderBytes) && LoadStdBytes(BodyPath, *BodyBytes) &&
            LoadStdBytes(ArchivePath, ArchiveBytes)))
        return false;

    try
    {
        namespace S = P4MapKit::CustomMaterial::OwnSage;
        const auto Arch = S::ReadArchive(ArchiveBytes);
        std::map<S::Hash, std::size_t> MapIdx;
        for (std::size_t I = 0; I < Arch.map_hashes.size(); ++I)
            MapIdx[Arch.map_hashes[I]] = I;

        P4MapKit::Material::MaterialOriginalArchiveAccess Access;
        Access.MapIndices = [&](const std::array<std::uint8_t, 20>& H) -> std::vector<std::uint32_t> {
            const auto It = MapIdx.find(H);
            if (It == MapIdx.end())
                throw P4MapKit::Material::Refused("map hash missing from archive", "archive");
            return Arch.MapShaders(It->second);
        };
        Access.Payload = [&](std::uint32_t I) -> P4MapKit::CustomMaterial::Bytes { return Arch.Payload(I); };
        Access.Frequency = [&](std::uint32_t I) -> std::uint8_t { return Arch.shaders.at(I).frequency; };

        P4MapKit::Material::MaterialSourceAsset Asset;
        Asset.Package = P4MapKit::ReadPackage(HeaderBytes, *BodyBytes);
        Asset.Body = BodyBytes;
        P4MapKit::Material::MaterialSourceAssetResolver NoSubResolve =
            [](const std::string&, P4MapKit::Material::MaterialSourceAsset&) -> bool { return false; };

        const auto Owner = P4MapKit::Material::ReadOriginalMaterialOwnerSource(Asset, NoSubResolve);
        int32 Attempted = 0, Recovered = 0;
        for (const auto& Ref : Owner.References)
        {
            if (Ref.Frequency != 3)
                continue;
            ++Attempted;
            const auto Rec = P4MapKit::Material::RecoverOriginalMaterialSelectedProgram(Owner, Ref, Access);
            TestTrue(TEXT("Recovered material has pins"), !Rec.Material.RecoveredPins.empty());
            ++Recovered;
        }
        TestTrue(FString::Printf(TEXT("Recovered all pixel shaders of M_stg_Ground_Opaque_00_Master (%d/%d)"),
                Recovered, Attempted),
            Attempted > 0 && Recovered == Attempted);
    }
    catch (const std::exception& E)
    {
        AddError(FString::Printf(TEXT("Switch 2 material recovery threw: %s"), UTF8_TO_TCHAR(E.what())));
        return false;
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4Switch2AreaImportTest,
    "P4MapKit.Switch2.AreaImport",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4Switch2AreaImportTest::RunTest(const FString&)
{
    const FString Switch2Paks = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_SWITCH2_PAKS"));
    const FString RunFlag = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_SWITCH2_AREA_IMPORT"));
    if (RunFlag != TEXT("1") || Switch2Paks.IsEmpty() || !IFileManager::Get().DirectoryExists(*Switch2Paks))
    {
        AddInfo(TEXT("P4MapKit test not run. Set P4_SWITCH2_AREA_IMPORT=1 and P4_SWITCH2_PAKS to run."));
        return true;
    }

    FString AreaMap = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_SWITCH2_AREA_MAP"));
    if (AreaMap.IsEmpty())
        AreaMap = TEXT("/Game/Carrot4/Maps/Main/Area/Area011/Area011_P");

    FP4KadanPathDefaults CurrentPaths;
    CurrentPaths.Retoc = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_RETOC"));
    CurrentPaths.Repak = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_REPAK"));
    const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Kadan"));
    const FP4KadanPathDefaults Found = P4KadanDiscoverPaths(CurrentPaths,
        Plugin.IsValid() ? Plugin->GetBaseDir() : FString(),
        FPaths::ProjectDir(), FPaths::ProjectSavedDir(),
        FPlatformMisc::GetEnvironmentVariable(TEXT("PATH")));
    if (!TestFalse(TEXT("Found retoc tool"), Found.Retoc.IsEmpty()) ||
        !TestFalse(TEXT("Found repak tool"), Found.Repak.IsEmpty()))
        return false;

    FP4KadanImportSettings Settings;
    Settings.Retoc = Found.Retoc;
    Settings.Repak = Found.Repak;
    Settings.GamePaks = Switch2Paks;
    Settings.GameFolder = P4KadanCatalogGameFolder();
    Settings.AllowGameBackedLevels = (FPlatformMisc::GetEnvironmentVariable(TEXT("P4_SWITCH2_STRICT")) != TEXT("1"));

    const FP4KadanImportResult Result = P4KadanImportMap(Settings, AreaMap, true);

    FString Summary;
    Summary += FString::Printf(TEXT("Map: %s\nOk: %d  Cancelled: %d\nImported: %d  NotImported: %d  ReferenceOnly: %d  KeptAsTheGames: %d\nProblems: %d  Warnings: %d\n"),
        *AreaMap, Result.Ok ? 1 : 0, Result.Cancelled ? 1 : 0,
        Result.Imported.Num(), Result.NotImported.Num(), Result.ReferenceOnly.Num(), Result.KeptAsTheGames.Num(),
        Result.Problems.Num(), Result.Warnings.Num());

    TMap<FString, int32> KindCounts;
    for (const auto& Pair : Result.Imported)
        ++KindCounts.FindOrAdd(Pair.Value);
    Summary += TEXT("\n--- Imported by kind ---\n");
    for (const auto& Pair : KindCounts)
        Summary += FString::Printf(TEXT("  %s: %d\n"), *Pair.Key, Pair.Value);

    Summary += TEXT("\n--- NotImported ---\n");
    for (const FString& Item : Result.NotImported)
        Summary += TEXT("  ") + Item + TEXT("\n");
    Summary += TEXT("\n--- KeptAsTheGames ---\n");
    for (const FString& Item : Result.KeptAsTheGames)
        Summary += TEXT("  ") + Item + TEXT("\n");
    Summary += TEXT("\n--- Problems ---\n");
    for (const FString& Item : Result.Problems)
        Summary += TEXT("  ") + Item + TEXT("\n");
    Summary += TEXT("\n--- Warnings (first 100) ---\n");
    for (int32 I = 0; I < FMath::Min(Result.Warnings.Num(), 100); ++I)
        Summary += TEXT("  ") + Result.Warnings[I] + TEXT("\n");

    const FString SummaryFile = FPaths::ConvertRelativePathToFull(
        FPaths::ProjectSavedDir() / TEXT("Kadan/sw2-area-import-summary.txt"));
    FFileHelper::SaveStringToFile(Summary, *SummaryFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    AddInfo(FString::Printf(TEXT("Area import summary written to %s (Imported=%d NotImported=%d Problems=%d)"),
        *SummaryFile, Result.Imported.Num(), Result.NotImported.Num(), Result.Problems.Num()));

    TestTrue(TEXT("Area map imported cleanly"), Result.Ok && !Result.Cancelled);
    TestTrue(TEXT("Persistent area map exists"),
        Result.Imported.Contains(AreaMap) || FPackageName::DoesPackageExist(AreaMap));

    UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(AreaMap);
    if (!TestNotNull(TEXT("Imported Switch 2 area opens in editor"), World))
        return false;
    TestTrue(FString::Printf(TEXT("Imported area has streaming levels (%d)"), World->GetStreamingLevels().Num()),
        World->GetStreamingLevels().Num() > 0);

    int32 LoadedLevels = 0, TotalActors = 0, RecoveredMats = 0, ProxyMats = 0;
    TSet<UMaterialInterface*> SeenMats;
    for (ULevel* Level : World->GetLevels())
    {
        if (!Level)
            continue;
        ++LoadedLevels;
        for (AActor* Actor : Level->Actors)
        {
            if (!IsValid(Actor))
                continue;
            ++TotalActors;
            TInlineComponentArray<UPrimitiveComponent*> Prims(Actor);
            for (UPrimitiveComponent* Prim : Prims)
            {
                const int32 NumM = Prim->GetNumMaterials();
                for (int32 M = 0; M < NumM; ++M)
                    if (UMaterialInterface* Mat = Prim->GetMaterial(M))
                        SeenMats.Add(Mat);
            }
            if (ALandscapeProxy* Land = Cast<ALandscapeProxy>(Actor))
                if (Land->LandscapeMaterial)
                    SeenMats.Add(Land->LandscapeMaterial);
            TInlineComponentArray<UDecalComponent*> Decals(Actor);
            for (UDecalComponent* Decal : Decals)
                if (UMaterialInterface* Mat = Decal->GetDecalMaterial())
                    SeenMats.Add(Mat);
        }
    }
    FString MatAudit;
    for (UMaterialInterface* Mat : SeenMats)
    {
        const bool IsProxy = P4HasIntrinsicGameProxy(Mat) || P4IsVerifiedStandIn(Mat);
        if (IsProxy)
        {
            ++ProxyMats;
            MatAudit += TEXT("  PROXY: ") + Mat->GetPathName() + TEXT("\n");
        }
        else
        {
            ++RecoveredMats;
        }
    }
    AddInfo(FString::Printf(TEXT("Area loaded: levels=%d actors=%d uniqueMats=%d recovered=%d proxy=%d"),
        LoadedLevels, TotalActors, SeenMats.Num(), RecoveredMats, ProxyMats));
    if (!MatAudit.IsEmpty())
        FFileHelper::SaveStringToFile(MatAudit,
            *(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Kadan/sw2-area-proxy-mats.txt"))),
            FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4Switch2AreaExportAsCreatorTest,
    "P4MapKit.Switch2.AreaExportAsCreator",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4Switch2AreaExportAsCreatorTest::RunTest(const FString&)
{
    const FString Switch2Paks = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_SWITCH2_PAKS"));
    const FString RunFlag = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_SWITCH2_AREA_EXPORT"));
    const FString ExportOut = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_SWITCH2_EXPORT_OUT"));
    if (RunFlag != TEXT("1") || Switch2Paks.IsEmpty() || ExportOut.IsEmpty() ||
        !IFileManager::Get().DirectoryExists(*Switch2Paks))
    {
        AddInfo(TEXT("P4MapKit test not run. Set P4_SWITCH2_AREA_EXPORT=1, P4_SWITCH2_PAKS, and P4_SWITCH2_EXPORT_OUT."));
        return true;
    }

    FString AreaMap = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_SWITCH2_AREA_MAP"));
    if (AreaMap.IsEmpty())
        AreaMap = TEXT("/Game/Carrot4/Maps/Main/Area/Area011/Area011_P");

    FP4KadanPathDefaults CurrentPaths;
    CurrentPaths.Retoc = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_RETOC"));
    CurrentPaths.Repak = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_REPAK"));
    const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Kadan"));
    const FP4KadanPathDefaults Found = P4KadanDiscoverPaths(CurrentPaths,
        Plugin.IsValid() ? Plugin->GetBaseDir() : FString(),
        FPaths::ProjectDir(), FPaths::ProjectSavedDir(),
        FPlatformMisc::GetEnvironmentVariable(TEXT("PATH")));
    if (!TestFalse(TEXT("Found retoc tool"), Found.Retoc.IsEmpty()) ||
        !TestFalse(TEXT("Found repak tool"), Found.Repak.IsEmpty()))
        return false;

    UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(AreaMap);
    if (!TestNotNull(TEXT("Loaded Switch 2 area map for creator export"), World))
        return false;

    // 1. Collect all materials used across all loaded levels (and their full parent chains).
    TArray<UMaterialInterface*> OrderedMats;
    TSet<UMaterialInterface*> SeenMats;
    auto CollectChain = [&](UMaterialInterface* Mat)
    {
        TArray<UMaterialInterface*> Chain;
        for (UMaterialInterface* Cur = Mat; Cur; )
        {
            if (SeenMats.Contains(Cur))
                break;
            Chain.Add(Cur);
            if (UMaterialInstanceConstant* Mic = Cast<UMaterialInstanceConstant>(Cur))
                Cur = Mic->Parent;
            else
                Cur = nullptr;
        }
        // Add masters/parents before children so parents are duplicated first!
        for (int32 I = Chain.Num() - 1; I >= 0; --I)
        {
            if (!SeenMats.Contains(Chain[I]))
            {
                SeenMats.Add(Chain[I]);
                OrderedMats.Add(Chain[I]);
            }
        }
    };

    for (ULevel* Level : World->GetLevels())
    {
        if (!Level)
            continue;
        for (AActor* Actor : Level->Actors)
        {
            if (!IsValid(Actor))
                continue;
            TInlineComponentArray<UPrimitiveComponent*> Prims(Actor);
            for (UPrimitiveComponent* Prim : Prims)
            {
                const int32 NumM = Prim->GetNumMaterials();
                for (int32 M = 0; M < NumM; ++M)
                    if (UMaterialInterface* Mat = Prim->GetMaterial(M))
                        CollectChain(Mat);
            }
            if (ALandscapeProxy* Land = Cast<ALandscapeProxy>(Actor))
            {
                if (Land->LandscapeMaterial)
                    CollectChain(Land->LandscapeMaterial);
                if (Land->LandscapeHoleMaterial)
                    CollectChain(Land->LandscapeHoleMaterial);
            }
            TInlineComponentArray<UDecalComponent*> Decals(Actor);
            for (UDecalComponent* Decal : Decals)
                if (UMaterialInterface* Mat = Decal->GetDecalMaterial())
                    CollectChain(Mat);
        }
    }

    // 2. Duplicate every non-proxy material under /Game/Mods/kadan_sw2_area_roundtrip/Materials/... and strip game
    //    provenance so Kadan treats them as creator assets (not the game's own) and compiles every shader to SF_GLSL_SAGE.
    auto StripGameOrigin = [](UMaterialInterface* Mat) -> bool
    {
        if (!Mat)
            return false;
        bool Changed = false;
        if (Mat->GetAssetUserDataOfClass(UP4CreatorSourceData::StaticClass()))
        {
            Mat->RemoveUserDataOfClass(UP4CreatorSourceData::StaticClass());
            Changed = true;
        }
        if (UPackage* Pkg = Mat->GetOutermost())
        {
            if (UMetaData* Meta = Pkg->GetMetaData())
            {
                if (TMap<FName, FString>* Map = UMetaData::GetMapForObject(Mat))
                {
                    if (Map->Num() > 0)
                    {
                        TArray<FName> Keys;
                        Map->GetKeys(Keys);
                        for (const FName& K : Keys)
                            Meta->RemoveValue(Mat, K);
                        Changed = true;
                    }
                }
            }
        }
        return Changed;
    };

    const FString ModRoot = TEXT("/Game/Mods/kadan_sw2_area_roundtrip");
    TMap<UMaterialInterface*, UMaterialInterface*> Remap;
    TArray<UPackage*> ToSave;
    int32 SkippedProxy = 0, SkippedRefOnly = 0, CopiedMasters = 0, CopiedInstances = 0;
    for (UMaterialInterface* Orig : OrderedMats)
    {
        if (!Orig || Orig->GetOutermost()->GetName().StartsWith(TEXT("/Engine/")))
            continue;
        if (P4HasIntrinsicGameProxy(Orig) || P4IsVerifiedStandIn(Orig))
        {
            ++SkippedProxy;
            continue;
        }
        UMaterial* BaseMat = Orig->GetMaterial();
        if (!BaseMat || BaseMat->Expressions.Num() == 0)
        {
            ++SkippedRefOnly;
            continue;
        }
        if (Orig->GetOutermost()->GetName().StartsWith(ModRoot + TEXT("/")))
        {
            if (StripGameOrigin(Orig))
            {
                Orig->GetOutermost()->MarkPackageDirty();
                ToSave.AddUnique(Orig->GetOutermost());
            }
            Remap.Add(Orig, Orig);
            continue;
        }
        FString Rel = Orig->GetOutermost()->GetName();
        Rel.RemoveFromStart(TEXT("/Game/"));
        const FString DestPkgName = ModRoot / TEXT("Materials") / Rel;
        const FString Leaf = FPackageName::GetLongPackageAssetName(DestPkgName);
        if (UMaterialInterface* Existing = LoadObject<UMaterialInterface>(nullptr, *(DestPkgName + TEXT(".") + Leaf), nullptr, LOAD_NoWarn | LOAD_Quiet))
        {
            if (StripGameOrigin(Existing))
            {
                Existing->GetOutermost()->MarkPackageDirty();
                ToSave.AddUnique(Existing->GetOutermost());
            }
            Remap.Add(Orig, Existing);
            continue;
        }
        UPackage* DestPkg = CreatePackage(*DestPkgName);
        UMaterialInterface* Copy = DuplicateObject<UMaterialInterface>(Orig, DestPkg, *Leaf);
        if (!Copy)
            continue;
        Copy->SetFlags(RF_Public | RF_Standalone);
        StripGameOrigin(Copy);
        if (UMaterialInstanceConstant* MicCopy = Cast<UMaterialInstanceConstant>(Copy))
        {
            if (UMaterialInterface* OrigParent = MicCopy->Parent)
                if (UMaterialInterface** MappedParent = Remap.Find(OrigParent))
                    MicCopy->SetParentEditorOnly(*MappedParent);
            MicCopy->PostEditChange();
            ++CopiedInstances;
        }
        else if (UMaterial* MatCopy = Cast<UMaterial>(Copy))
        {
            MatCopy->PostEditChange();
            ++CopiedMasters;
        }
        FAssetRegistryModule::AssetCreated(Copy);
        DestPkg->MarkPackageDirty();
        ToSave.AddUnique(DestPkg);
        Remap.Add(Orig, Copy);
    }

    AddInfo(FString::Printf(TEXT("Creator material copies: masters=%d instances=%d totalRemap=%d skippedProxy=%d skippedRefOnly=%d"),
        CopiedMasters, CopiedInstances, Remap.Num(), SkippedProxy, SkippedRefOnly));
    if (ToSave.Num() > 0)
        TestTrue(TEXT("Saved creator material copies"), UEditorLoadingAndSavingUtils::SavePackages(ToSave, false));

    // 3. Reassign materials on all components/landscape/decals in loaded levels and save modified levels.
    int32 ReassignedSlots = 0, ModifiedLevels = 0;
    TArray<FString> LevelPackages;
    TArray<UPackage*> DirtyLevelPackages;
    for (ULevel* Level : World->GetLevels())
    {
        if (!Level)
            continue;
        bool bLevelDirty = false;
        for (AActor* Actor : Level->Actors)
        {
            if (!IsValid(Actor))
                continue;
            TInlineComponentArray<UPrimitiveComponent*> Prims(Actor);
            for (UPrimitiveComponent* Prim : Prims)
            {
                const int32 NumM = Prim->GetNumMaterials();
                for (int32 M = 0; M < NumM; ++M)
                {
                    if (UMaterialInterface* Orig = Prim->GetMaterial(M))
                    {
                        if (UMaterialInterface** Mapped = Remap.Find(Orig))
                        {
                            if (*Mapped != Orig)
                            {
                                Prim->SetMaterial(M, *Mapped);
                                ++ReassignedSlots;
                                bLevelDirty = true;
                            }
                        }
                    }
                }
            }
            if (ALandscapeProxy* Land = Cast<ALandscapeProxy>(Actor))
            {
                if (Land->LandscapeMaterial)
                    if (UMaterialInterface** Mapped = Remap.Find(Land->LandscapeMaterial))
                        if (*Mapped != Land->LandscapeMaterial)
                        {
                            Land->LandscapeMaterial = *Mapped;
                            ++ReassignedSlots;
                            bLevelDirty = true;
                        }
                if (Land->LandscapeHoleMaterial)
                    if (UMaterialInterface** Mapped = Remap.Find(Land->LandscapeHoleMaterial))
                        if (*Mapped != Land->LandscapeHoleMaterial)
                        {
                            Land->LandscapeHoleMaterial = *Mapped;
                            ++ReassignedSlots;
                            bLevelDirty = true;
                        }
            }
            TInlineComponentArray<UDecalComponent*> Decals(Actor);
            for (UDecalComponent* Decal : Decals)
                if (UMaterialInterface* Orig = Decal->GetDecalMaterial())
                    if (UMaterialInterface** Mapped = Remap.Find(Orig))
                        if (*Mapped != Orig)
                        {
                            Decal->SetDecalMaterial(*Mapped);
                            ++ReassignedSlots;
                            bLevelDirty = true;
                        }
        }
        const FString LvlPkg = Level->GetOutermost()->GetName();
        LevelPackages.AddUnique(LvlPkg);
        if (bLevelDirty)
        {
            Level->MarkPackageDirty();
            Level->GetOutermost()->MarkPackageDirty();
            DirtyLevelPackages.AddUnique(Level->GetOutermost());
            ++ModifiedLevels;
        }
    }
    AddInfo(FString::Printf(TEXT("Reassigned %d material slots across %d modified levels (total loaded=%d)"),
        ReassignedSlots, ModifiedLevels, LevelPackages.Num()));
    if (DirtyLevelPackages.Num() > 0)
        TestTrue(TEXT("Saved modified levels"), UEditorLoadingAndSavingUtils::SavePackages(DirtyLevelPackages, false));

    // 4. Full Switch 2 export (WholeLevels = true -> compiles every copied material to SF_GLSL_SAGE and cooks all levels to UE 4.27).
    FP4ExportModRequest Request;
    Request.Mod.Id = TEXT("kadan.sw2.area.roundtrip");
    Request.Mod.Name = TEXT("Switch 2 Area Roundtrip");
    Request.Mod.Version = TEXT("1.0.0");
    Request.Tools.Retoc = Found.Retoc;
    Request.Tools.Repak = Found.Repak;
    Request.Tools.TimeoutSeconds = 600;
    Request.ProjectDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    {
        FP4ModDescriptor ExistingDesc;
        FString DescErr;
        if (!P4ReadModDescriptor(Request.ProjectDirectory, Request.Mod.Id, ExistingDesc, DescErr))
            TestTrue(TEXT("Persist project mod descriptor"),
                P4WriteModDescriptor(Request.ProjectDirectory, Request.Mod, nullptr, DescErr));
    }
    Request.GamePaksDirectory = Switch2Paks;
    Request.ExtractedGameDirectory = P4KadanCatalogGameFolder();
    Request.OutputDirectory = ExportOut;
    Request.WorkDirectory = FPaths::ConvertRelativePathToFull(
        FPaths::ProjectSavedDir() / TEXT("P4MapKit/Switch2AreaExportWork"));
    Request.MapPackage = AreaMap;
    Request.WholeLevels = true;
    for (const FString& LvlPkg : LevelPackages)
        Request.Roots.Add({EP4ExportRootKind::Package, LvlPkg});

    FP4ExportModResult Exported;
    FString Error;
    const bool Ok = P4ExportMod(Request, Exported, Error);

    FString Report;
    Report += FString::Printf(TEXT("Export Ok: %d\nError: %s\nPublished: %d\nDirectory: %s\nPackages: %d  Replacements: %d  Files: %d  Refused: %d\n"),
        Ok ? 1 : 0, *Error, Exported.Published ? 1 : 0, *Exported.Directory,
        Exported.Packages.Num(), Exported.Replacements.Num(), Exported.Files.Num(), Exported.Refused.Num());
    Report += TEXT("\n--- Files ---\n");
    for (const FString& F : Exported.Files)
        Report += TEXT("  ") + F + TEXT("\n");
    Report += TEXT("\n--- Refused ---\n");
    for (const FString& R : Exported.Refused)
        Report += TEXT("  ") + R + TEXT("\n");
    Report += TEXT("\n--- Told ---\n");
    for (const FString& T : Exported.Told)
        Report += TEXT("  ") + T + TEXT("\n");
    const FString ReportFile = FPaths::ConvertRelativePathToFull(
        FPaths::ProjectSavedDir() / TEXT("Kadan/sw2-area-export-summary.txt"));
    FFileHelper::SaveStringToFile(Report, *ReportFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);

    if (!TestTrue(TEXT("Full Switch 2 area export succeeded: ") + Error, Ok))
        for (const FString& R : Exported.Refused)
            AddError(TEXT("Refused: ") + R);
    TestTrue(TEXT("Export published"), Exported.Published);
    TestTrue(TEXT("Export shipped cooked packages"), Exported.Packages.Num() > 0);
    return !HasAnyErrors();
}
#endif
