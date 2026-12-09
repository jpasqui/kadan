#if P4_MAPKIT_TESTS
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "P4ExportNavigation.h"
#include "P4GameNames.h"
#include "P4GameplayVisualizers.h"
#include "P4ModDescriptor.h"
#include "P4NewArea.h"
#include "P4NewLevel.h"
#include "ComponentVisualizer.h"
#include "Components/ActorComponent.h"
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UnrealEdGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4P3OlimarHeroNavigationTest,
    "P4MapKit.Parity.P3OlimarHeroNavigation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4P3OlimarHeroNavigationTest::RunTest(const FString&)
{
    if (!FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".CarrotNavigationSystem")))
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }

    const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(6).ToLower();
    FP4ModDescriptor Mod;
    Mod.Id = TEXT("p3_olimar_") + Suffix;
    Mod.Name = TEXT("P3 Olimar Test");
    Mod.Version = TEXT("1.0.0");

    FP4ModNames ModNames;
    FString ModNamesError;
    const FString PackageRoot = P4ModDerivedNames(Mod, ModNames, ModNamesError) ? ModNames.PackageRoot : FString();
    ON_SCOPE_EXIT
    {
        if (!PackageRoot.IsEmpty() && GEditor)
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
        }
    };

    FP4NewLevelOptions Options;
    Options.Open = true;
    Options.ImportClasses = false;
    Options.AskToSave = false;
    FP4NewLevelResult Made;
    FString Error;
    const bool MadeArea = P4MakeNewLevel(EP4LevelKind::Area, Mod, TEXT("hero_") + Suffix, Options, Made, Error);
    if (!MadeArea && Error.StartsWith(TEXT("Missing required game assets")))
    {
        AddWarning(TEXT("P4MapKit test not run. The project lacks the game's objects a new area names. ") + Error);
        return true;
    }
    if (!TestTrue(TEXT("New area created: ") + Error, MadeArea))
        return false;

    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!TestNotNull(TEXT("New area world opened"), World))
        return false;

    const FSoftObjectPath FormPath(Made.Form + TEXT(".") + FPackageName::GetShortName(Made.Form));
    UP4NewArea* Form = Cast<UP4NewArea>(FormPath.TryLoad());
    if (!TestNotNull(TEXT("UP4NewArea form loaded"), Form))
        return false;

    // 1. Standard non-Olimar area builds 3 meshes.
    TArray<FString> Built3;
    if (TestTrue(TEXT("Non-Olimar area builds navigation: ") + Error, P4BuildGameNavigation(World, Built3, Error)))
    {
        TestEqual(TEXT("Non-Olimar area builds 3 standard meshes: ") + FString::Join(Built3, TEXT(", ")),
            Built3.Num(), 3);
    }

    // 2. Enabling bOlimar plans with "olimar":true, refuses until Hero meshes are built, then builds all 6 meshes.
    Form->bOlimar = true;
    FP4NewAreaPlan Plan;
    if (TestTrue(TEXT("Olimar area plans: ") + Error, P4PlanNewArea(Form, Mod, Plan, Error)))
    {
        TestTrue(TEXT("Plan carries bOlimar=true"), Plan.bOlimar);
        TestTrue(TEXT("Manifest entry emits \"olimar\":true"), Plan.Entry.Contains(TEXT("\"olimar\":true")));
    }

    FString Told, Why;
    TestFalse(TEXT("Olimar area without Hero navmeshes is refused by P4LevelGameNavigation"),
        P4LevelGameNavigation(World, false, Told, Why));
    TestTrue(TEXT("Refusal mentions Olimar navigation: ") + Why, Why.Contains(TEXT("Olimar")));

    TArray<FString> Built6;
    if (TestTrue(TEXT("Olimar area builds all 6 navmeshes: ") + Error, P4BuildGameNavigation(World, Built6, Error)))
    {
        TestEqual(TEXT("Olimar area builds 6 meshes (3 standard + 3 Hero): ") + FString::Join(Built6, TEXT(", ")),
            Built6.Num(), 6);
        const FString Joined = FString::Join(Built6, TEXT(", "));
        TestTrue(TEXT("Built list includes Pikmin (Olimar): ") + Joined, Joined.Contains(TEXT("Pikmin (Olimar)")));
    }

    if (TestTrue(TEXT("P4LevelGameNavigation passes after building Olimar navmeshes: ") + Why,
            P4LevelGameNavigation(World, false, Told, Why)))
    {
        TestTrue(TEXT("Told summary reports Olimar meshes: ") + Told, Told.Contains(TEXT("Olimar")));
    }

    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4P3GameplayViewportGizmosTest,
    "P4MapKit.Parity.P3GameplayViewportGizmos",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4P3GameplayViewportGizmosTest::RunTest(const FString&)
{
    UClass* TekiAIClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".TekiAIComponent"));
    UClass* GroupDropClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".GroupDropManagerComponent"));
    if (!TekiAIClass || !GroupDropClass)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }

    const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8).ToLower();
    UPackage* Pkg = CreatePackage(*(TEXT("/Game/Mods/p3_gizmo_") + Suffix));
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, FName(*(TEXT("P3Gizmo_") + Suffix)), Pkg, false);
    if (!TestNotNull(TEXT("Test world created"), World))
        return false;
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
    };

    // 1. Visualizer registration (base class + derived subclass lookup).
    P4RegisterGameplayVisualizers();
    if (TestNotNull(TEXT("GUnrealEd available"), GUnrealEd))
    {
        TestTrue(TEXT("TekiAIComponent has registered visualizer"),
            GUnrealEd->FindComponentVisualizer(TekiAIClass).IsValid());
        if (UClass* SubClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".AmemboAIComponent")))
            TestTrue(TEXT("Derived TekiAIComponent subclass inherits visualizer"),
                GUnrealEd->FindComponentVisualizer(SubClass).IsValid());
        TestTrue(TEXT("GroupDropManagerComponent has registered visualizer"),
            GUnrealEd->FindComponentVisualizer(GroupDropClass).IsValid());
    }

    // 2. Teki Territory coordinate & radius readback (LocationDirZ + Matrix rotation).
    FActorSpawnParameters Spawn;
    Spawn.OverrideLevel = World->PersistentLevel;
    AActor* Enemy = World->SpawnActor<AActor>(FVector(1000.f, 2000.f, 100.f), FRotator(0.f, 90.f, 0.f), Spawn);
    if (TestNotNull(TEXT("Test enemy actor spawned"), Enemy))
    {
        USceneComponent* Root = NewObject<USceneComponent>(Enemy, TEXT("Root"));
        Enemy->SetRootComponent(Root);
        Root->SetWorldLocationAndRotation(FVector(1000.f, 2000.f, 100.f), FRotator(0.f, 90.f, 0.f));

        UActorComponent* TekiAI = NewObject<UActorComponent>(Enemy, TekiAIClass, TEXT("TekiAI"));
        Enemy->AddInstanceComponent(TekiAI);

        FVector Center;
        float Radius = 0.f, HalfHeight = 0.f;
        if (FStructProperty* ParamProp = FindFProperty<FStructProperty>(TekiAIClass, TEXT("TekiAIParameter")))
        {
            void* ParamPtr = ParamProp->ContainerPtrToValuePtr<void>(TekiAI);
            if (FStructProperty* TProp = FindFProperty<FStructProperty>(ParamProp->Struct, TEXT("Territory")))
            {
                void* TPtr = TProp->ContainerPtrToValuePtr<void>(ParamPtr);
                if (FFloatProperty* RProp = FindFProperty<FFloatProperty>(TProp->Struct, TEXT("Radius")))
                {
                    RProp->SetPropertyValue_InContainer(TPtr, 0.f);
                    TestFalse(TEXT("Zero-radius Territory is not drawn"), P4ReadTekiTerritory(TekiAI, Center, Radius, HalfHeight));
                }
                if (FStructProperty* CProp = FindFProperty<FStructProperty>(TProp->Struct, TEXT("Center")))
                    *CProp->ContainerPtrToValuePtr<FVector>(TPtr) = FVector(100.f, 0.f, 25.f);
                if (FFloatProperty* RProp = FindFProperty<FFloatProperty>(TProp->Struct, TEXT("Radius")))
                    RProp->SetPropertyValue_InContainer(TPtr, 350.f);
                if (FFloatProperty* HProp = FindFProperty<FFloatProperty>(TProp->Struct, TEXT("HalfHeight")))
                    HProp->SetPropertyValue_InContainer(TPtr, 80.f);

                // SearchType = 0 (LocationDirZ): world-aligned offset.
                TestTrue(TEXT("LocationDirZ Territory reads cleanly"), P4ReadTekiTerritory(TekiAI, Center, Radius, HalfHeight));
                TestTrue(TEXT("LocationDirZ center = ActorLoc + Offset"),
                    Center.Equals(FVector(1100.f, 2000.f, 125.f), 0.1f));
                TestEqual(TEXT("Territory radius"), Radius, 350.f);
                TestEqual(TEXT("Territory half-height"), HalfHeight, 80.f);

                // SearchType = 1 (Matrix): rotated by 90 deg yaw -> (100,0,25) becomes (0,100,25).
                if (FEnumProperty* SProp = FindFProperty<FEnumProperty>(TProp->Struct, TEXT("SearchType")))
                    SProp->GetUnderlyingProperty()->SetIntPropertyValue(SProp->ContainerPtrToValuePtr<void>(TPtr), 1LL);
                else if (FByteProperty* BProp = FindFProperty<FByteProperty>(TProp->Struct, TEXT("SearchType")))
                    BProp->SetPropertyValue_InContainer(TPtr, uint8(1));
                TestTrue(TEXT("Matrix Territory reads cleanly"), P4ReadTekiTerritory(TekiAI, Center, Radius, HalfHeight));
                TestTrue(TEXT("Matrix center rotates offset by actor yaw"),
                    Center.Equals(FVector(1000.f, 2100.f, 125.f), 0.5f));
            }
        }
    }

    // 3. GroupDropManager GroupingRadius readback.
    AActor* DropMgr = World->SpawnActor<AActor>(FVector(-400.f, 500.f, 50.f), FRotator::ZeroRotator, Spawn);
    if (TestNotNull(TEXT("Test GroupDropManager actor spawned"), DropMgr))
    {
        USceneComponent* Root = NewObject<USceneComponent>(DropMgr, TEXT("Root"));
        DropMgr->SetRootComponent(Root);
        Root->SetWorldLocation(FVector(-400.f, 500.f, 50.f));

        UActorComponent* DropAI = NewObject<UActorComponent>(DropMgr, GroupDropClass, TEXT("GroupDropAI"));
        DropMgr->AddInstanceComponent(DropAI);

        FVector Center;
        float Radius = 0.f;
        if (FStructProperty* ParamProp =
                FindFProperty<FStructProperty>(GroupDropClass, TEXT("GroupDropManagerAIParameter")))
        {
            void* ParamPtr = ParamProp->ContainerPtrToValuePtr<void>(DropAI);
            if (FFloatProperty* RProp = FindFProperty<FFloatProperty>(ParamProp->Struct, TEXT("GroupingRadius")))
            {
                RProp->SetPropertyValue_InContainer(ParamPtr, 0.f);
                TestFalse(TEXT("Zero GroupingRadius is not drawn"), P4ReadGroupDropRadius(DropAI, Center, Radius));
                RProp->SetPropertyValue_InContainer(ParamPtr, 225.f);
            }
            TestTrue(TEXT("Positive GroupingRadius reads cleanly"), P4ReadGroupDropRadius(DropAI, Center, Radius));
            TestTrue(TEXT("GroupingRadius center = ActorLoc"), Center.Equals(FVector(-400.f, 500.f, 50.f), 0.1f));
            TestEqual(TEXT("GroupingRadius value"), Radius, 225.f);
        }
    }

    return !HasAnyErrors();
}
#endif
