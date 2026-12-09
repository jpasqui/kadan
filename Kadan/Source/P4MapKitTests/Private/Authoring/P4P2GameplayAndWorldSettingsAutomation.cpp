#if P4_MAPKIT_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "P4AuthoringRows.h"
#include "P4DandoriStage.h"
#include "P4GameNames.h"
#include "P4ModDescriptor.h"
#include "P4NewArea.h"
#include "P4NewCave.h"
#include "P4WorldSettingsDetails.h"
#include "Components/ActorComponent.h"
#include "Engine/World.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4P2JsonValueAndUnlockedPropsTest,
    "P4MapKit.Parity.P2JsonValueAndUnlockedProps",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4P2JsonValueAndUnlockedPropsTest::RunTest(const FString&)
{
    UClass* TekiAIClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".TekiAIComponent"));
    UClass* ExcavationClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".ExcavationActor"));
    UClass* AmbientClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".CakAmbientSoundActor"));
    if (!TekiAIClass || !ExcavationClass || !AmbientClass)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }

    // 1. Verify EnableOriginalAssetDetails unlocks ExcavationActor.EffectColor, CakAmbientSoundActor, and drop structs.
    UP4AuthoringTools::EnableOriginalAssetDetails();

    const FProperty* EffectColor = FindFProperty<FProperty>(ExcavationClass, TEXT("EffectColor"));
    TestTrue(TEXT("ExcavationActor.EffectColor is editable and not EditConst"),
        EffectColor && EffectColor->HasAnyPropertyFlags(CPF_Edit) &&
            !EffectColor->HasAnyPropertyFlags(CPF_EditConst | CPF_BlueprintReadOnly));

    for (const TCHAR* Name : {TEXT("AmbientSoundId"), TEXT("AmbientAttachmentRule"), TEXT("MessageMap")})
    {
        const FProperty* Prop = FindFProperty<FProperty>(AmbientClass, Name);
        TestTrue(FString::Printf(TEXT("CakAmbientSoundActor.%s is editable"), Name),
            Prop && Prop->HasAnyPropertyFlags(CPF_Edit) &&
                !Prop->HasAnyPropertyFlags(CPF_EditConst | CPF_BlueprintReadOnly));
    }

    if (UScriptStruct* DropMini = FindObject<UScriptStruct>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".DropSpawnMiniInfo")))
    {
        for (TFieldIterator<FProperty> It(DropMini); It; ++It)
        {
            const FString Name = It->GetName();
            if (Name == TEXT("UniqueId") || Name == TEXT("DebugUniqueIdList"))
                continue;
            if (It->HasAnyPropertyFlags(CPF_Transient))
                continue;
            TestTrue(TEXT("FDropSpawnMiniInfo.") + Name + TEXT(" is editable"),
                It->HasAnyPropertyFlags(CPF_Edit) && !It->HasAnyPropertyFlags(CPF_EditConst | CPF_BlueprintReadOnly));
        }
    }

    // 2. Verify FSetProperty support in PropertyJson / NativeAssetReadback for FTekiAIParameter.
    TStrongObjectPtr<UObject> TekiAI(NewObject<UObject>(GetTransientPackage(), TekiAIClass));
    if (TestNotNull(TEXT("TekiAIComponent instantiated"), TekiAI.Get()))
    {
        if (FStructProperty* ParamProp = CastField<FStructProperty>(
                TekiAIClass->FindPropertyByName(TEXT("TekiAIParameter"))))
        {
            void* ParamPtr = ParamProp->ContainerPtrToValuePtr<void>(TekiAI.Get());
            if (FStructProperty* HardLockProp = CastField<FStructProperty>(
                    ParamProp->Struct->FindPropertyByName(TEXT("HardLockParam"))))
            {
                void* HardLockPtr = HardLockProp->ContainerPtrToValuePtr<void>(ParamPtr);
                if (FSetProperty* NamesSet = CastField<FSetProperty>(
                        HardLockProp->Struct->FindPropertyByName(TEXT("NoCheckHardLockDemoAINames"))))
                {
                    FScriptSetHelper Helper(NamesSet, NamesSet->ContainerPtrToValuePtr<void>(HardLockPtr));
                    auto AddName = [&](FName Value)
                    {
                        const int32 Index = Helper.AddDefaultValue_Invalid_NeedsRehash();
                        CastFieldChecked<FNameProperty>(NamesSet->ElementProp)
                            ->SetPropertyValue(Helper.GetElementPtr(Index), Value);
                    };
                    AddName(FName(TEXT("Demo_Zeta")));
                    AddName(FName(TEXT("Demo_Alpha")));
                    Helper.Rehash();
                }
            }
            const FString Json = UP4AuthoringTools::PropertyJson(TekiAI.Get(), TEXT("TekiAIParameter"));
            TestFalse(TEXT("PropertyJson succeeds on FTekiAIParameter with populated TSet<FName>"), Json.IsEmpty());
            // Deterministic sorted order inside TSet serialization.
            TestTrue(TEXT("TSet<FName> serializes in sorted order"),
                Json.Contains(TEXT("\"NoCheckHardLockDemoAINames\":[\"Demo_Alpha\",\"Demo_Zeta\"]")));
        }
    }

    // 3. Verify PropertyJson succeeds on UNavLinkComponent::Links (TArray<FNavigationLink>).
    if (UClass* NavLinkClass = FindObject<UClass>(nullptr, TEXT("/Script/NavigationSystem.NavLinkComponent")))
    {
        TStrongObjectPtr<UObject> NavLink(NewObject<UObject>(GetTransientPackage(), NavLinkClass));
        if (TestNotNull(TEXT("NavLinkComponent instantiated"), NavLink.Get()))
        {
            const FString LinksJson = UP4AuthoringTools::PropertyJson(NavLink.Get(), TEXT("Links"));
            TestFalse(TEXT("PropertyJson succeeds on UNavLinkComponent.Links"), LinksJson.IsEmpty());
            TestTrue(TEXT("UNavLinkComponent.Links serializes as JSON array"),
                LinksJson.StartsWith(TEXT("[")) && LinksJson.EndsWith(TEXT("]")));
        }
    }

    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4P2WorldSettingsAndPlaceActorsTest,
    "P4MapKit.Parity.P2WorldSettingsAndPlaceActors",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4P2WorldSettingsAndPlaceActorsTest::RunTest(const FString&)
{
    const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8).ToLower();
    const FString Root = TEXT("/Game/Mods/p2_ws_") + Suffix;

    auto MakeWorld = [&](const FString& PkgPath) -> UWorld*
    {
        UPackage* Pkg = CreatePackage(*PkgPath);
        return UWorld::CreateWorld(EWorldType::Editor, false, *FPackageName::GetShortName(PkgPath), Pkg, false);
    };

    UWorld* StageWorld = MakeWorld(Root + TEXT("/Maps/Stage_") + Suffix);
    UWorld* AreaWorld = MakeWorld(Root + TEXT("/Maps/Area005_P"));
    UWorld* CaveWorld = MakeWorld(Root + TEXT("/Maps/Cave100_F00_P"));
    UWorld* StockWorld = MakeWorld(TEXT("/Game/Carrot4/Maps/Madori/P2StockCheck_") + Suffix);
    if (!TestNotNull(TEXT("StageWorld"), StageWorld) || !TestNotNull(TEXT("AreaWorld"), AreaWorld) ||
        !TestNotNull(TEXT("CaveWorld"), CaveWorld) || !TestNotNull(TEXT("StockWorld"), StockWorld))
        return false;

    ON_SCOPE_EXIT
    {
        StageWorld->DestroyWorld(false);
        AreaWorld->DestroyWorld(false);
        CaveWorld->DestroyWorld(false);
        StockWorld->DestroyWorld(false);
    };

    // Stock /Game/Carrot4/ worlds must never match a creator settings form.
    TestNull(TEXT("Stock world returns nullptr from P4FindLevelSettingsForm"), P4FindLevelSettingsForm(StockWorld));

    UPackage* FormsPkg = CreatePackage(*(Root + TEXT("/Forms_") + Suffix));
    TStrongObjectPtr<UP4DandoriStage> Stage(NewObject<UP4DandoriStage>(FormsPkg, TEXT("DS_Test")));
    Stage->Level = StageWorld;
    TestEqual(TEXT("P4FindLevelSettingsForm matches UP4DandoriStage"),
        P4FindLevelSettingsForm(StageWorld), static_cast<UObject*>(Stage.Get()));

    TStrongObjectPtr<UP4NewArea> Area(NewObject<UP4NewArea>(FormsPkg, TEXT("NA_Test")));
    Area->ShortName = TEXT("p2_area");
    Area->DisplayName = TEXT("P2 Area");
    Area->Level = AreaWorld;
    Area->Nights.AddDefaulted();
    Area->NightMessage = TEXT("Night patrol along the ridge.");
    TestEqual(TEXT("P4FindLevelSettingsForm matches UP4NewArea"),
        P4FindLevelSettingsForm(AreaWorld), static_cast<UObject*>(Area.Get()));

    // Verify NightMessage flows through P4PlanNewArea into the manifest JSON.
    FP4ModDescriptor Mod;
    Mod.Id = TEXT("p2_ws_") + Suffix;
    Mod.Name = TEXT("P2 WS Test");
    Mod.Version = TEXT("1.0.0");
    FP4NewAreaPlan AreaPlan;
    FString PlanError;
    if (TestTrue(TEXT("P4PlanNewArea accepts NightMessage: ") + PlanError, P4PlanNewArea(Area.Get(), Mod, AreaPlan, PlanError)))
    {
        TestTrue(TEXT("NewArea manifest entry emits night_message"),
            AreaPlan.Entry.Contains(TEXT("\"night_message\":\"Night patrol along the ridge.\"")));
    }

    TStrongObjectPtr<UP4NewCave> Cave(NewObject<UP4NewCave>(FormsPkg, TEXT("NC_Test")));
    Cave->Floors.Add(CaveWorld);
    TestEqual(TEXT("P4FindLevelSettingsForm matches UP4NewCave"),
        P4FindLevelSettingsForm(CaveWorld), static_cast<UObject*>(Cave.Get()));

    // Place Actors: verify P4LevelAudio category registers core level/audio game classes when P4Stubs is loaded.
    if (FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".CakAmbientSoundActor")))
    {
        UP4AuthoringTools::RefreshPlaceActors();
        const TArray<FString> LevelAudio = UP4AuthoringTools::PlaceActorPaths(FName(TEXT("P4LevelAudio")));
        TestTrue(TEXT("P4LevelAudio Place Actors category is populated"), LevelAudio.Num() > 0);
        auto HasPath = [&](const TCHAR* Needle)
        {
            for (const FString& Path : LevelAudio)
                if (Path.Contains(Needle))
                    return true;
            return false;
        };
        // Non-GActor level utility actors are placeable natively or via Blueprint.
        TestTrue(TEXT("P4LevelAudio includes EnvController"), HasPath(TEXT("EnvController")));
        TestTrue(TEXT("P4LevelAudio includes CarrotGameRule"), HasPath(TEXT("CarrotGameRule")));
        // Raw C++ GActor utility stubs must NOT appear (export refuses raw C++ GActors; only Blueprints ship).
        TestFalse(TEXT("P4LevelAudio excludes raw C++ CakAmbientSoundActor"),
            HasPath(TEXT("/Script/Carrot4.CakAmbientSoundActor")));
        TestFalse(TEXT("P4LevelAudio excludes raw C++ CakMusicPlayerActor"),
            HasPath(TEXT("/Script/Carrot4.CakMusicPlayerActor")));
        TestFalse(TEXT("P4LevelAudio excludes raw C++ WATERBOX"),
            HasPath(TEXT("/Script/Carrot4.WATERBOX")));
        // If BP_AmbientSound_Area001 is imported in the test project, verify its Blueprint IS listed.
        if (FindObject<UObject>(nullptr, TEXT("/Game/Carrot4/Audio/Blueprints/BP_AmbientSound_Area001.BP_AmbientSound_Area001")))
            TestTrue(TEXT("P4LevelAudio includes imported BP_AmbientSound Blueprint"), HasPath(TEXT("BP_AmbientSound")));
    }

    return !HasAnyErrors();
}
#endif
