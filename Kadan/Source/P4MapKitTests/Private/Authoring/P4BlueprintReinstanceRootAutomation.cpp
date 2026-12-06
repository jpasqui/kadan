#if P4_MAPKIT_TESTS
#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Level.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "P4GeneratedScene.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"

namespace
{
AActor* FindPlacedInstance(UWorld* World, const UClass* Class)
{
    if (!World || !World->PersistentLevel || !Class)
        return nullptr;
    for (AActor* Actor : World->PersistentLevel->Actors)
        if (IsValid(Actor) && Actor->GetClass() == Class)
            return Actor;
    return nullptr;
}

USceneComponent* FindSceneComponentNamed(AActor* Actor, const FName Name)
{
    if (!Actor)
        return nullptr;
    TArray<USceneComponent*> Components;
    Actor->GetComponents(Components);
    for (USceneComponent* Component : Components)
        if (IsValid(Component) && Component->GetFName() == Name)
            return Component;
    return nullptr;
}
} // namespace

// Compiling or reimporting a recovered game Blueprint while a map is open respawns placed instances
// with bDeferConstruction = true, firing OnLevelActorAdded before ExecuteConstruction runs the SCS.
// Kadan's root-installer hook must skip actors with deferred component registration so it neither
// blocks Static SCS roots (which used to fail mobility attachment and snap to 0,0,0) nor shadows
// DefaultSceneRootNode SCS trees (which used to drop their child components), while still giving
// truly rootless recovered actors a transform root on ordinary placement.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4BlueprintReinstanceRootTest, "P4MapKit.Kadan.BlueprintReinstanceRoot",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4BlueprintReinstanceRootTest::RunTest(const FString&)
{
    UClass* GameActor = P4GameClassNamed(TEXT("GActor"));
    if (!GameActor || !GameActor->FindPropertyByName(TEXT("GenerateInfo")))
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }

    const FString Run = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower().Left(8);
    const FString Root = TEXT("/Game/Mods/reinstance_root_") + Run;
    UPackage* MapPackage = CreatePackage(*(Root + TEXT("/Maps/ReinstanceRootTest")));
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, TEXT("ReinstanceRootTest"), MapPackage, false);
    if (!TestNotNull(TEXT("An editor world is created"), World))
        return false;

    TArray<TStrongObjectPtr<UBlueprint>> Blueprints;
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        MapPackage->SetDirtyFlag(false);
        MapPackage->MarkPendingKill();
        for (const TStrongObjectPtr<UBlueprint>& Blueprint : Blueprints)
        {
            if (Blueprint.IsValid())
            {
                Blueprint->ClearFlags(RF_Public | RF_Standalone);
                Blueprint->GetOutermost()->SetDirtyFlag(false);
                Blueprint->GetOutermost()->MarkPendingKill();
            }
        }
    };

    auto MakeBlueprint = [&](const TCHAR* Name) -> UBlueprint*
    {
        UPackage* Package = CreatePackage(*(Root + TEXT("/") + Name));
        UBlueprint* BP = FKismetEditorUtilities::CreateBlueprint(
            GameActor, Package, FName(Name), BPTYPE_Normal, UBlueprint::StaticClass(),
            UBlueprintGeneratedClass::StaticClass());
        if (BP)
            Blueprints.Emplace(BP);
        return BP;
    };

    // Case 1: Static named SCS root + Static child (mirrors GHandleBoard / GGeyser).
    {
        UBlueprint* StaticBP = MakeBlueprint(TEXT("BP_StaticRootTest"));
        if (!TestNotNull(TEXT("Static-root Blueprint created"), StaticBP))
            return false;
        USimpleConstructionScript* SCS = StaticBP->SimpleConstructionScript;
        USCS_Node* SphereNode = SCS->CreateNode(USphereComponent::StaticClass(), TEXT("Sphere"));
        if (auto* Template = Cast<USphereComponent>(SphereNode->ComponentTemplate))
            Template->SetMobility(EComponentMobility::Static);
        USCS_Node* MeshNode = SCS->CreateNode(UStaticMeshComponent::StaticClass(), TEXT("Visual"));
        if (auto* Template = Cast<UStaticMeshComponent>(MeshNode->ComponentTemplate))
        {
            Template->SetMobility(EComponentMobility::Static);
            Template->SetRelativeLocation_Direct(FVector(10.f, 20.f, 30.f));
        }
        SphereNode->AddChildNode(MeshNode);
        SCS->AddNode(SphereNode);
        if (USCS_Node* DefaultRoot = SCS->GetDefaultSceneRootNode())
            if (DefaultRoot != SphereNode)
                SCS->RemoveNode(DefaultRoot);
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(StaticBP);
        FKismetEditorUtilities::CompileBlueprint(StaticBP);
        if (!TestNotNull(TEXT("Static-root class generated"), StaticBP->GeneratedClass.Get()))
            return false;

        const FVector Place(1200.f, -450.f, 300.f);
        FActorSpawnParameters Spawn;
        Spawn.ObjectFlags = RF_Transient | RF_Transactional;
        AActor* Original = World->SpawnActor<AActor>(StaticBP->GeneratedClass, FTransform(Place), Spawn);
        if (!TestNotNull(TEXT("Static-root actor placed"), Original))
            return false;

        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(StaticBP);
        FKismetEditorUtilities::CompileBlueprint(StaticBP);

        AActor* Reinstanced = FindPlacedInstance(World, StaticBP->GeneratedClass);
        if (!TestNotNull(TEXT("Static-root actor reinstanced"), Reinstanced))
            return false;
        TestTrue(TEXT("Static-root compile actually replaced the placed actor"), Reinstanced != Original);
        USceneComponent* RootComp = Reinstanced->GetRootComponent();
        TestTrue(TEXT("Static-root actor kept Sphere as root instead of an injected DefaultSceneRoot"),
            RootComp && RootComp->GetFName() == TEXT("Sphere"));
        TestEqual(TEXT("Static-root actor kept its world location"), Reinstanced->GetActorLocation(), Place);
        USceneComponent* Sphere = FindSceneComponentNamed(Reinstanced, TEXT("Sphere"));
        USceneComponent* Visual = FindSceneComponentNamed(Reinstanced, TEXT("Visual"));
        if (TestNotNull(TEXT("Sphere component exists after compile"), Sphere))
            TestEqual(TEXT("Sphere did not snap to origin"), Sphere->GetComponentLocation(), Place);
        if (TestNotNull(TEXT("Visual child component exists after compile"), Visual))
        {
            TestTrue(TEXT("Visual remained attached to Sphere"), Visual->GetAttachParent() == Sphere);
            TestEqual(TEXT("Visual stayed at placed world offset"), Visual->GetComponentLocation(),
                Place + FVector(10.f, 20.f, 30.f));
        }
    }

    // Case 2: DefaultSceneRootNode with SCS children (mirrors GWallFlexible).
    {
        UBlueprint* TreeBP = MakeBlueprint(TEXT("BP_DefaultRootTreeTest"));
        if (!TestNotNull(TEXT("DefaultSceneRoot-tree Blueprint created"), TreeBP))
            return false;
        USimpleConstructionScript* SCS = TreeBP->SimpleConstructionScript;
        USCS_Node* DefaultRoot = SCS->GetDefaultSceneRootNode();
        if (!TestNotNull(TEXT("Blueprint has DefaultSceneRootNode"), DefaultRoot))
            return false;
        USCS_Node* ChildNode = SCS->CreateNode(USceneComponent::StaticClass(), TEXT("WallPart"));
        if (auto* Template = Cast<USceneComponent>(ChildNode->ComponentTemplate))
            Template->SetRelativeLocation_Direct(FVector(50.f, 0.f, 0.f));
        DefaultRoot->AddChildNode(ChildNode);
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(TreeBP);
        FKismetEditorUtilities::CompileBlueprint(TreeBP);
        if (!TestNotNull(TEXT("DefaultSceneRoot-tree class generated"), TreeBP->GeneratedClass.Get()))
            return false;

        const FVector Place(800.f, 600.f, 150.f);
        FActorSpawnParameters Spawn;
        Spawn.ObjectFlags = RF_Transient | RF_Transactional;
        AActor* Original = World->SpawnActor<AActor>(TreeBP->GeneratedClass, FTransform(Place), Spawn);
        if (!TestNotNull(TEXT("DefaultSceneRoot-tree actor placed"), Original))
            return false;

        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(TreeBP);
        FKismetEditorUtilities::CompileBlueprint(TreeBP);

        AActor* Reinstanced = FindPlacedInstance(World, TreeBP->GeneratedClass);
        if (!TestNotNull(TEXT("DefaultSceneRoot-tree actor reinstanced"), Reinstanced))
            return false;
        TestTrue(TEXT("DefaultSceneRoot-tree compile actually replaced the placed actor"), Reinstanced != Original);
        USceneComponent* WallPart = FindSceneComponentNamed(Reinstanced, TEXT("WallPart"));
        if (TestNotNull(TEXT("SCS child under DefaultSceneRootNode survived compile"), WallPart))
        {
            TestTrue(TEXT("SCS child stayed attached to root"), WallPart->GetAttachParent() == Reinstanced->GetRootComponent());
            TestEqual(TEXT("SCS child stayed at placed world offset"), WallPart->GetComponentLocation(),
                Place + FVector(50.f, 0.f, 0.f));
        }
    }

    // Case 3: Truly rootless native recovered class still gets Kadan's DefaultSceneRoot instance
    // component on ordinary placement (no Blueprint SCS involved, so only Kadan's hook can add it).
    {
        UClass* NativeRootless = nullptr;
        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Candidate = *It;
            if (!Candidate || Candidate->ClassGeneratedBy || !Candidate->IsChildOf(GameActor) ||
                Candidate->HasAnyClassFlags(
                    CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists | CLASS_NotPlaceable) ||
                !Candidate->FindPropertyByName(TEXT("GenerateInfo")))
                continue;
            const AActor* Default = Cast<AActor>(Candidate->GetDefaultObject());
            if (Default && Default->GetRootComponent() == nullptr)
            {
                NativeRootless = Candidate;
                break;
            }
        }
        if (!TestNotNull(TEXT("Found a placeable rootless native recovered actor class"), NativeRootless))
            return false;

        const FVector Place(400.f, 200.f, 100.f);
        FActorSpawnParameters Spawn;
        Spawn.ObjectFlags = RF_Transient | RF_Transactional;
        AActor* Placed = World->SpawnActor<AActor>(NativeRootless, FTransform(Place), Spawn);
        if (!TestNotNull(TEXT("Rootless native actor placed"), Placed))
            return false;
        USceneComponent* RootComp = Placed->GetRootComponent();
        if (TestNotNull(TEXT("Rootless native actor received a transform root on ordinary placement"), RootComp))
        {
            TestEqual(TEXT("Hook installed Kadan's DefaultSceneRoot"), RootComp->GetFName(),
                FName(TEXT("DefaultSceneRoot")));
            TestTrue(TEXT("DefaultSceneRoot was added as an instance component by EnsureActorRoot"),
                Placed->GetInstanceComponents().Contains(RootComp));
            TestTrue(TEXT("DefaultSceneRoot is registered"), RootComp->IsRegistered());
        }
    }

    return !HasAnyErrors();
}
#endif
