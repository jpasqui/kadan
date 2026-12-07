#if P4_MAPKIT_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "P4AuthoringRows.h"
#include "P4EnvParamTools.h"
#include "P4ExportDriver.h"
#include "P4GameNames.h"
#include "P4ModDescriptor.h"
#include "P4NativeConstructionPreview.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ReflectionCaptureComponent.h"
#include "Engine/Level.h"
#include "Engine/MapBuildDataRegistry.h"
#include "Engine/SphereReflectionCapture.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4UnbakedReflectionCapturePreflightTest,
    "P4MapKit.Parity.UnbakedReflectionCapturePreflight",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4UnbakedReflectionCapturePreflightTest::RunTest(const FString&)
{
    FP4ModDescriptor Mod;
    Mod.Id = TEXT("env_preflight_test");
    Mod.Name = TEXT("Env Preflight Test");
    Mod.Version = TEXT("1.0.0");

    const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString WorldPkgPath = TEXT("/Game/Mods/env_preflight_test/Maps/P4CapturePreflight_") + Suffix;
    TStrongObjectPtr<UPackage> WorldPkg(CreatePackage(*WorldPkgPath));
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, FName(*(TEXT("P4CapturePreflight_") + Suffix)),
        WorldPkg.Get(), false);
    if (!TestNotNull(TEXT("Creator test world exists"), World))
        return false;
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
    };

    // Without reflection captures, preflight passes as CreatorLevel.
    TestTrue(TEXT("World with no reflection capture has no capture issue"),
        P4UnbakedReflectionCaptureIssue(World).IsEmpty());
    TestEqual(TEXT("World without reflection captures routes as CreatorLevel"),
        P4ExportAssetAvailability(World, Mod).Route, EP4ExportAssetRoute::CreatorLevel);

    // Spawning an unbaked SphereReflectionCapture blocks export preflight.
    FActorSpawnParameters Spawn;
    Spawn.OverrideLevel = World->PersistentLevel;
    ASphereReflectionCapture* CaptureActor = World->SpawnActor<ASphereReflectionCapture>(
        FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("SphereReflectionCapture spawned"), CaptureActor))
        return false;
    UReflectionCaptureComponent* CaptureComp = CaptureActor->GetCaptureComponent();
    if (!TestNotNull(TEXT("SphereReflectionCapture has capture component"), CaptureComp))
        return false;

    const FString Issue = P4UnbakedReflectionCaptureIssue(World);
    TestTrue(TEXT("Unbaked SphereReflectionCapture produces actionable issue"),
        Issue.Contains(TEXT("unbaked reflection capture")));
    const FP4ExportAvailability Blocked = P4ExportAssetAvailability(World, Mod);
    TestFalse(TEXT("Export availability refuses level with unbaked SphereReflectionCapture"), Blocked.IsAvailable());
    TestEqual(TEXT("Export refusal matches unbaked capture diagnostic"), Blocked.Reason, Issue);

    // Populating valid baked FReflectionCaptureMapBuildData clears the refusal.
    if (!CaptureComp->MapBuildDataId.IsValid())
        CaptureComp->MapBuildDataId = FGuid::NewGuid();
    TStrongObjectPtr<UMapBuildDataRegistry> Registry(
        NewObject<UMapBuildDataRegistry>(WorldPkg.Get(), TEXT("TestBuiltData")));
    FReflectionCaptureMapBuildData& BuildData =
        Registry->AllocateReflectionCaptureBuildData(CaptureComp->MapBuildDataId, true);
    BuildData.CubemapSize = 128;
    BuildData.FullHDRCapturedData.SetNumZeroed(64);
    World->PersistentLevel->MapBuildData = Registry.Get();

    TestTrue(TEXT("Baked SphereReflectionCapture clears capture issue"),
        P4UnbakedReflectionCaptureIssue(World).IsEmpty());
    TestEqual(TEXT("World with baked reflection capture routes as CreatorLevel"),
        P4ExportAssetAvailability(World, Mod).Route, EP4ExportAssetRoute::CreatorLevel);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4EnvParamEditableCopyAndNightPreviewTest,
    "P4MapKit.Parity.EnvParamEditableCopyAndNightPreview",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4EnvParamEditableCopyAndNightPreviewTest::RunTest(const FString&)
{
    UClass* ControllerClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".EnvController"));
    UClass* SceneClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".EnvParamScene"));
    UClass* LightingClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".EnvParamLighting"));
    UClass* FogClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".EnvParamFog"));
    UClass* MpcClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".EnvParamMPC"));
    UClass* EmissiveClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".EnvParamMPCEmissive"));
    if (!ControllerClass || ControllerClass->HasAnyClassFlags(CLASS_Abstract) || !SceneClass || !LightingClass ||
        !FogClass || !MpcClass || !EmissiveClass)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }

    // Ensure EnableOriginalAssetDetails unlocks EnvParam* properties and structs.
    UP4AuthoringTools::EnableOriginalAssetDetails();
    const FProperty* LightingProp = FindFProperty<FProperty>(SceneClass, TEXT("EnvParamLighting"));
    TestTrue(TEXT("EnvParamScene.EnvParamLighting is editable"),
        LightingProp && LightingProp->HasAnyPropertyFlags(CPF_Edit) &&
            !LightingProp->HasAnyPropertyFlags(CPF_BlueprintReadOnly | CPF_EditConst));
    const FStructProperty* SunIntensityStruct =
        FindFProperty<FStructProperty>(LightingClass, TEXT("DirectionalLightIntensity"));
    const FProperty* FloatValProp =
        SunIntensityStruct ? FindFProperty<FProperty>(SunIntensityStruct->Struct, TEXT("Value")) : nullptr;
    TestTrue(TEXT("FEnvParamFloat.Value is editable and not BlueprintReadOnly"),
        FloatValProp && FloatValProp->HasAnyPropertyFlags(CPF_Edit) &&
            !FloatValProp->HasAnyPropertyFlags(CPF_BlueprintReadOnly));

    const auto SetObj = [](UObject* On, const TCHAR* Field, UObject* Value)
    {
        if (FObjectPropertyBase* Prop = FindFProperty<FObjectPropertyBase>(On->GetClass(), Field))
        {
            Prop->SetObjectPropertyValue_InContainer(On, Value);
            return true;
        }
        return false;
    };
    const auto GetObj = [](UObject* On, const TCHAR* Field) -> UObject*
    {
        if (const FObjectPropertyBase* Prop = FindFProperty<FObjectPropertyBase>(On->GetClass(), Field))
            return Prop->GetObjectPropertyValue_InContainer(On);
        return nullptr;
    };
    const auto SetEnvFloat = [](UObject* On, const TCHAR* Field, float Val)
    {
        FProperty* Prop = FindFProperty<FProperty>(On->GetClass(), Field);
        void* Ptr = Prop ? Prop->ContainerPtrToValuePtr<void>(On) : nullptr;
        if (const FStructProperty* Struct = CastField<FStructProperty>(Prop))
        {
            Prop = FindFProperty<FProperty>(Struct->Struct, TEXT("Value"));
            Ptr = Prop ? Prop->ContainerPtrToValuePtr<void>(Ptr) : nullptr;
        }
        if (const FNumericProperty* Num = CastField<FNumericProperty>(Prop))
        {
            Num->SetFloatingPointPropertyValue(Ptr, Val);
            return true;
        }
        return false;
    };

    // Build a stock-like EnvParamScene tree in memory.
    const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    TStrongObjectPtr<UPackage> SrcPkg(CreatePackage(*(TEXT("/Game/Carrot4/TestEnv_") + Suffix)));
    UObject* SrcScene = NewObject<UObject>(SrcPkg.Get(), SceneClass, TEXT("EPS_StockDay"));
    UObject* SrcLight = NewObject<UObject>(SrcPkg.Get(), LightingClass, TEXT("EPL_StockDay"));
    UObject* SrcFog = NewObject<UObject>(SrcPkg.Get(), FogClass, TEXT("EPF_StockDay"));
    UObject* SrcMpc = NewObject<UObject>(SrcPkg.Get(), MpcClass, TEXT("EPM_StockDay"));
    UObject* SrcEmissive = NewObject<UObject>(SrcPkg.Get(), EmissiveClass, TEXT("EPE_StockDay"));
    TestTrue(TEXT("Stock tree wired"),
        SetEnvFloat(SrcLight, TEXT("DirectionalLightIntensity"), 8.0f) &&
            SetEnvFloat(SrcLight, TEXT("StaticDirectionalLightIntensity"), 1.0f) &&
            SetObj(SrcMpc, TEXT("EnvParamMPCEmissive"), SrcEmissive) &&
            SetObj(SrcScene, TEXT("EnvParamLighting"), SrcLight) &&
            SetObj(SrcScene, TEXT("EnvParamFog"), SrcFog) &&
            SetObj(SrcScene, TEXT("EnvParamMPC"), SrcMpc));

    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false,
        FName(*(TEXT("EnvEditableCopy_") + Suffix)), GetTransientPackage());
    if (!TestNotNull(TEXT("Preview world exists"), World))
        return false;
    ON_SCOPE_EXIT
    {
        P4ForgetNativePreviews(World);
        World->DestroyWorld(false);
    };

    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags = RF_Transient;
    AActor* Controller = World->SpawnActor<AActor>(ControllerClass, FTransform::Identity, Spawn);
    if (!TestNotNull(TEXT("EnvController spawned"), Controller))
        return false;
    SetObj(Controller, TEXT("EnvParamSceneDay"), SrcScene);
    P4ApplyNativeEnvironmentPreviews(World);

    // 1. Make Day editable copy (in-memory without saving to disk).
    const FString DayFolder = TEXT("/Game/Mods/env_copy_test/Environment/Day_") + Suffix;
    UObject* DayCopy = nullptr;
    TArray<UObject*> DayCreated;
    FString Error;
    if (!TestTrue(TEXT("P4MakeControllerEnvironmentEditable(Day) succeeds: ") + Error,
            P4MakeControllerEnvironmentEditable(Controller, false, DayFolder, DayCopy, DayCreated, Error, false)))
        return false;
    TestEqual(TEXT("Deep copy cloned all 5 EnvParam assets (Scene, Lighting, Fog, MPC, Emissive)"), DayCreated.Num(), 5);
    TestEqual(TEXT("EnvController.EnvParamSceneDay reassigned to editable copy"),
        GetObj(Controller, TEXT("EnvParamSceneDay")), DayCopy);
    UObject* DayCopyLight = GetObj(DayCopy, TEXT("EnvParamLighting"));
    UObject* DayCopyMpc = GetObj(DayCopy, TEXT("EnvParamMPC"));
    UObject* DayCopyEmissive = DayCopyMpc ? GetObj(DayCopyMpc, TEXT("EnvParamMPCEmissive")) : nullptr;
    TestTrue(TEXT("Child EnvParamLighting is a distinct copy"), DayCopyLight && DayCopyLight != SrcLight);
    TestTrue(TEXT("Grandchild EnvParamMPCEmissive is a distinct copy"), DayCopyEmissive && DayCopyEmissive != SrcEmissive);
    TestEqual(TEXT("Copied scene has zero remaining stock EnvParam sections"), P4CountStockEnvParamSections(DayCopy), 0);

    // Edit Day copy sun intensity -> verify live preview updates and stock asset is untouched.
    TestTrue(TEXT("Set custom Day sun intensity"), SetEnvFloat(DayCopyLight, TEXT("DirectionalLightIntensity"), 9.5f));
    P4RefreshNativeEnvironmentPreviews(World);
    UDirectionalLightComponent* Sun = Cast<UDirectionalLightComponent>(GetObj(Controller, TEXT("SunLight")));
    if (!TestNotNull(TEXT("EnvController has SunLight"), Sun))
        return false;
    TestEqual(TEXT("Live viewport preview reflects custom Day sun intensity"), Sun->Intensity, 9.5f);

    // 2. Make Night editable copy (cloning from Day since Night is null) and test live Night preview toggle.
    const FString NightFolder = TEXT("/Game/Mods/env_copy_test/Environment/Night_") + Suffix;
    UObject* NightCopy = nullptr;
    TArray<UObject*> NightCreated;
    if (!TestTrue(TEXT("P4MakeControllerEnvironmentEditable(Night) succeeds: ") + Error,
            P4MakeControllerEnvironmentEditable(Controller, true, NightFolder, NightCopy, NightCreated, Error, false)))
        return false;
    TestEqual(TEXT("EnvController.EnvParamSceneNight assigned to editable Night copy"),
        GetObj(Controller, TEXT("EnvParamSceneNight")), NightCopy);
    UObject* NightCopyLight = GetObj(NightCopy, TEXT("EnvParamLighting"));
    TestTrue(TEXT("Set custom Night sun intensity"),
        NightCopyLight && SetEnvFloat(NightCopyLight, TEXT("DirectionalLightIntensity"), 1.5f));

    FBoolProperty* DebugNight = FindFProperty<FBoolProperty>(ControllerClass, TEXT("bDebugNightTime"));
    if (TestNotNull(TEXT("EnvController has transient bDebugNightTime"), DebugNight))
    {
        DebugNight->SetPropertyValue_InContainer(Controller, true);
        P4RefreshNativeEnvironmentPreviews(World);
        TestEqual(TEXT("Preview Night toggle shows Night sun intensity"), Sun->Intensity, 1.5f);
        DebugNight->SetPropertyValue_InContainer(Controller, false);
        P4RefreshNativeEnvironmentPreviews(World);
        TestEqual(TEXT("Clearing Preview Night restores Day sun intensity"), Sun->Intensity, 9.5f);
    }

    // 3. Export availability routes custom EnvParam* DataAssets as CreatorData.
    FP4ModDescriptor Mod;
    Mod.Id = TEXT("env_copy_test");
    Mod.Name = TEXT("Env Copy Test");
    Mod.Version = TEXT("1.0.0");
    TestEqual(TEXT("Custom EnvParamScene routes as CreatorData"),
        P4ExportAssetAvailability(DayCopy, Mod).Route, EP4ExportAssetRoute::CreatorData);
    TestEqual(TEXT("Custom child EnvParamLighting routes as CreatorData"),
        P4ExportAssetAvailability(DayCopyLight, Mod).Route, EP4ExportAssetRoute::CreatorData);
    TestEqual(TEXT("Custom Night EnvParamScene routes as CreatorData"),
        P4ExportAssetAvailability(NightCopy, Mod).Route, EP4ExportAssetRoute::CreatorData);

    // 4. Preflight reference gathering finds both scenes on controller and child assets on scene.
    TArray<UObject*> CtrlRefs, SceneRefs;
    P4GatherEnvParamReferences(Controller, CtrlRefs);
    P4GatherEnvParamReferences(DayCopy, SceneRefs);
    TestTrue(TEXT("Controller reference gather finds Day and Night scenes"),
        CtrlRefs.Contains(DayCopy) && CtrlRefs.Contains(NightCopy));
    TestTrue(TEXT("Scene reference gather finds child EnvParamLighting and EnvParamMPC"),
        SceneRefs.Contains(DayCopyLight) && SceneRefs.Contains(DayCopyMpc));

    // 5. Content Browser factory creates a valid EnvParamScene.
    UP4EnvParamSceneFactory* Factory = NewObject<UP4EnvParamSceneFactory>();
    TStrongObjectPtr<UPackage> FactPkg(CreatePackage(*(TEXT("/Game/Mods/env_copy_test/Environment/Factory_") + Suffix)));
    UObject* Made = Factory->FactoryCreateNew(Factory->ResolveSupportedClass(), FactPkg.Get(),
        TEXT("EPS_Factory"), RF_Public | RF_Standalone, nullptr, GWarn);
    TestTrue(TEXT("UP4EnvParamSceneFactory creates a valid EnvParamScene"),
        P4IsEnvParamAsset(Made) && Made->GetClass() == SceneClass);
    return !HasAnyErrors();
}
#endif
