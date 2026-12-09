#if P4_MAPKIT_TESTS
#include "P4GroundTypes.h"
#include "P4CreatorSource.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Editor.h"
#include "AssetRegistryModule.h"
#include "Engine/CollisionProfile.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "PhysicsEngine/BodySetup.h"
#include "PropertyEditorModule.h"
#include "UObject/StrongObjectPtr.h"
#include "AI/Navigation/NavRelevantInterface.h"
#include "NavMesh/RecastNavMeshGenerator.h"

namespace P4ExportDriverTest
{
UObject* ImportOwn(FAutomationTestBase&, const FString&, const FString&, bool);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4CreatorGroundTypeTest, "P4MapKit.Parity.CreatorGroundTags",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4CreatorGroundTypeTest::RunTest(const FString&)
{
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!TestNotNull(TEXT("The editor world is available"), World))
        return false;
    TStrongObjectPtr<UStaticMesh> Mesh(Cast<UStaticMesh>(
        P4ExportDriverTest::ImportOwn(*this, TEXT("/Game/Mods/ParityGroundTest"), TEXT("SM_Ground"), true)));
    if (!TestNotNull(TEXT("The creator's surface is imported from an external mesh file"), Mesh.Get()))
        return false;
    ON_SCOPE_EXIT
    {
        FAssetRegistryModule::AssetDeleted(Mesh.Get());
        Mesh->ClearFlags(RF_Public | RF_Standalone);
        Mesh->MarkPendingKill();
        Mesh->GetOutermost()->SetDirtyFlag(false);
        Mesh.Reset();
    };
    Mesh->CreateBodySetup();
    FKBoxElem Box;
    Box.X = Box.Y = Box.Z = 100;
    Mesh->BodySetup->AggGeom.BoxElems.Add(Box);
    Mesh->BodySetup->InvalidatePhysicsData();
    Mesh->BodySetup->CreatePhysicsMeshes();
    AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>();
    if (!TestNotNull(TEXT("A creator mesh actor is placed"), Actor))
        return false;
    ON_SCOPE_EXIT
    {
        World->EditorDestroyActor(Actor, false);
    };
    Actor->GetStaticMeshComponent()->SetStaticMesh(Mesh.Get());
    const int32 SourceSlots = Mesh->StaticMaterials.Num();
    const TArray<FStaticMaterial> SourceMaterials = Mesh->StaticMaterials;
    FP4GroundType Soil;
    Soil.Name = TEXT("Soil");
    Soil.Tag = 0x80400022u;
    FString Error;
    if (!TestTrue(TEXT("The surface gets the game's native terrain tags"), P4SetCreatorGroundType(Actor, Soil, Error)))
    {
        AddError(Error);
        return false;
    }
    TInlineComponentArray<UStaticMeshComponent*> Components(Actor);
    UStaticMeshComponent* Ground = nullptr;
    int32 Tagged = 0;
    for (UStaticMeshComponent* Component : Components)
    {
        TArray<uint32> Tags;
        if (!P4ReadGroundTags(Component, Tags))
            continue;
        Ground = Component;
        ++Tagged;
        TestEqual(TEXT("There is one tag for each material slot"), Tags.Num(), SourceSlots);
        for (uint32 Tag : Tags)
            TestEqual(TEXT("The actual native field holds the chosen game tag"), Tag, Soil.Tag);
    }
    if (!TestNotNull(TEXT("The game's collision component is on the actor"), Ground))
        return false;
    TestEqual(TEXT("Only one native collision component is added"), Tagged, 1);
    TestEqual(TEXT("The component uses the game's class by reference"), Ground->GetClass()->GetPathName(),
        FString(TEXT("/Script/Carrot4.StaticCollisionComponent")));
    TestTrue(TEXT("The visible mesh no longer supplies duplicate collision"),
        Actor->GetStaticMeshComponent()->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
    TestTrue(TEXT("The game component supplies collision on the original creator mesh"),
        Ground->GetStaticMesh() == Mesh.Get() && Ground->GetCollisionEnabled() != ECollisionEnabled::NoCollision);
    TestEqual(TEXT("Carrying ground queries see a WorldStatic terrain body"), Ground->GetCollisionObjectType(),
        ECC_WorldStatic);
    TestEqual(TEXT("The native body uses the game's terrain profile"), Ground->GetCollisionProfileName(),
        FName(TEXT("CP_Terrain")));
    FP4GroundType Sand;
    Sand.Name = TEXT("Sand");
    Sand.Tag = 0x83c00022u;
    TestTrue(TEXT("Changing the type reuses the same native component"), P4SetCreatorGroundType(Actor, Sand, Error));
    TArray<uint32> Changed;
    TestTrue(TEXT("The changed native tags read back"), P4ReadGroundTags(Ground, Changed));
    for (uint32 Tag : Changed)
        TestEqual(TEXT("The new choice is stored in the actual native property"), Tag, Sand.Tag);
    Components.Reset();
    Actor->GetComponents(Components);
    TestEqual(TEXT("Changing ground type does not add another collider"), Components.Num(), 2);
    TestTrue(TEXT("No source mesh material slots are rewritten"), Mesh->StaticMaterials == SourceMaterials);
    FP4GroundType Wall;
    Wall.Tag = 0xc0400022u;
    TestFalse(
        TEXT("A wall-only tag cannot be selected as a ground surface"), P4SetCreatorGroundType(Actor, Wall, Error));
    TestTrue(TEXT("The creator source remains the actual imported mesh"), P4HasCreatorSource(Mesh.Get()));
    return !HasAnyErrors();
}

// The Content Browser import can create BodySetup without any simple shapes.
// The ground action must make that actual surface usable, not just add tags.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4CreatorGroundWithoutShapesTest, "P4MapKit.Parity.CreatorGroundWithoutCollision",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4CreatorGroundWithoutShapesTest::RunTest(const FString&)
{
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!TestNotNull(TEXT("The editor world is available"), World))
        return false;
    TStrongObjectPtr<UStaticMesh> Mesh(Cast<UStaticMesh>(
        P4ExportDriverTest::ImportOwn(*this, TEXT("/Game/Mods/GroundWithoutCollisionTest"), TEXT("SM_Ground"), true)));
    if (!TestNotNull(TEXT("An own mesh is imported with automatic collision disabled"), Mesh.Get()))
        return false;
    ON_SCOPE_EXIT
    {
        FAssetRegistryModule::AssetDeleted(Mesh.Get());
        Mesh->ClearFlags(RF_Public | RF_Standalone);
        Mesh->MarkPendingKill();
        Mesh->GetOutermost()->SetDirtyFlag(false);
    };
    Mesh->CreateBodySetup();
    TestEqual(
        TEXT("The imported BodySetup has no simple collision shapes"), Mesh->BodySetup->AggGeom.GetElementCount(), 0);
    TestTrue(
        TEXT("The imported surface contains triangles usable for collision"), Mesh->ContainsPhysicsTriMeshData(false));
    AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(FVector(20000, 20000, 20000), FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("The own mesh is placed away from other geometry"), Actor))
        return false;
    ON_SCOPE_EXIT
    {
        World->EditorDestroyActor(Actor, false);
    };
    Actor->GetStaticMeshComponent()->SetStaticMesh(Mesh.Get());
    FP4GroundType Soil;
    Soil.Name = TEXT("Soil");
    Soil.Tag = 0x80400022u;
    FString Error;
    if (!TestTrue(TEXT("The ground action accepts an own mesh without simple shapes"),
            P4SetCreatorGroundType(Actor, Soil, Error)))
    {
        AddError(Error);
        return false;
    }
    UStaticMeshComponent* Ground = nullptr;
    for (UStaticMeshComponent* Part : TInlineComponentArray<UStaticMeshComponent*>(Actor))
    {
        TArray<uint32> Tags;
        if (P4ReadGroundTags(Part, Tags))
            Ground = Part;
    }
    if (!TestNotNull(TEXT("The action creates a hidden game terrain component"), Ground))
        return false;
    FHitResult Hit;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(KadanGroundWithoutShapes), false);
    const FVector At = Actor->GetActorLocation();
    TestTrue(TEXT("A simple gameplay trace now hits the own surface"),
        Ground->LineTraceComponent(Hit, At + FVector(0, 0, 150), At - FVector(0, 0, 150), Query));
    FNavigationRelevantData Geometry(*Ground);
    FRecastNavMeshGenerator::ExportComponentGeometry(Ground, Geometry);
    TestTrue(TEXT("Navigation receives actual collision geometry after the action"), Geometry.CollisionData.Num() > 0);
    TestTrue(TEXT("The generated collision stays hidden in the editor and game"),
        !Ground->IsVisible() && Ground->bHiddenInGame);
    TestTrue(TEXT("A repeated ground action reuses the same collision component"),
        P4SetCreatorGroundType(Actor, Soil, Error));
    TestEqual(TEXT("The visible and hidden components are the only two meshes"),
        TInlineComponentArray<UStaticMeshComponent*>(Actor).Num(), 2);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4MultiSlotCollisionAuthoringTest, "P4MapKit.Parity.MultiSlotCollisionAuthoring",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4MultiSlotCollisionAuthoringTest::RunTest(const FString&)
{
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!TestNotNull(TEXT("The editor world is available"), World))
        return false;

    // 1. Verify native Details panel registrations are active for all 4 collision layouts.
    FPropertyEditorModule& PropEditor =
        FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
    TestTrue(TEXT("StaticCollisionComponent has a registered Details layout"),
        PropEditor.GetClassNameToDetailLayoutNameMap().Contains(TEXT("StaticCollisionComponent")));
    TestTrue(TEXT("StaticMeshActor has a registered Details layout"),
        PropEditor.GetClassNameToDetailLayoutNameMap().Contains(TEXT("StaticMeshActor")));
    TestTrue(TEXT("LandscapeProxy has a registered Details layout"),
        PropEditor.GetClassNameToDetailLayoutNameMap().Contains(TEXT("LandscapeProxy")));

    // 2. Import two creator meshes: one multi-slot visual/terrain mesh and one separate collision mesh.
    TStrongObjectPtr<UStaticMesh> MultiMesh(Cast<UStaticMesh>(
        P4ExportDriverTest::ImportOwn(*this, TEXT("/Game/Mods/MultiSlotCollisionTest"), TEXT("SM_Multi"), true)));
    TStrongObjectPtr<UStaticMesh> SeparateCol(Cast<UStaticMesh>(
        P4ExportDriverTest::ImportOwn(*this, TEXT("/Game/Mods/MultiSlotCollisionTest"), TEXT("COL_Separate"), true)));
    if (!TestNotNull(TEXT("Multi-slot creator mesh imported"), MultiMesh.Get()) ||
        !TestNotNull(TEXT("Separate collision creator mesh imported"), SeparateCol.Get()))
        return false;
    ON_SCOPE_EXIT
    {
        for (UStaticMesh* M : {MultiMesh.Get(), SeparateCol.Get()})
        {
            if (!M)
                continue;
            FAssetRegistryModule::AssetDeleted(M);
            M->ClearFlags(RF_Public | RF_Standalone);
            M->MarkPendingKill();
            M->GetOutermost()->SetDirtyFlag(false);
        }
        MultiMesh.Reset();
        SeparateCol.Reset();
    };

    auto GiveBox = [](UStaticMesh* Mesh)
    {
        Mesh->CreateBodySetup();
        FKBoxElem Box;
        Box.X = Box.Y = Box.Z = 100;
        Mesh->BodySetup->AggGeom.BoxElems.Add(Box);
        Mesh->BodySetup->InvalidatePhysicsData();
        Mesh->BodySetup->CreatePhysicsMeshes();
    };
    GiveBox(MultiMesh.Get());
    GiveBox(SeparateCol.Get());

    // Give MultiMesh 3 named material slots (Ground Soil, Wall WoodThick slide, Ceiling Rock).
    MultiMesh->StaticMaterials.SetNum(3);
    MultiMesh->StaticMaterials[0].MaterialSlotName = FName(TEXT("MI_Tag_G_Soil_cx"));
    MultiMesh->StaticMaterials[1].MaterialSlotName = FName(TEXT("MI_Tag_W_WoodThick_cs"));
    MultiMesh->StaticMaterials[2].MaterialSlotName = FName(TEXT("MI_Tag_C_Rock_c"));
    SeparateCol->StaticMaterials.SetNum(2);
    SeparateCol->StaticMaterials[0].MaterialSlotName = FName(TEXT("MI_Tag_G_Sand_cx"));
    SeparateCol->StaticMaterials[1].MaterialSlotName = FName(TEXT("W_IgnoreRadar"));

    TArray<uint32> AutoDetected;
    int32 MatchedCount = 0;
    TestTrue(TEXT("Auto-detection matches all 3 MI_Tag_* slots"),
        P4AutoDetectMeshSlotTags(MultiMesh.Get(), AutoDetected, MatchedCount));
    TestEqual(TEXT("Auto-detection matched count"), MatchedCount, 3);
    if (AutoDetected.Num() == 3)
    {
        TestEqual(TEXT("Slot 0 auto-detected as G_Soil_cx"), AutoDetected[0], 0x80400022u);
        TestEqual(TEXT("Slot 1 auto-detected as W_WoodThick_cs"), AutoDetected[1], 0xc0c0000au);
        TestEqual(TEXT("Slot 2 auto-detected as C_Rock_c"), AutoDetected[2], 0x41c00002u);
    }

    AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>();
    if (!TestNotNull(TEXT("Creator StaticMeshActor spawned"), Actor))
        return false;
    ON_SCOPE_EXIT { World->EditorDestroyActor(Actor, false); };
    Actor->GetStaticMeshComponent()->SetStaticMesh(MultiMesh.Get());

    // 3. Enable visual CP_Dither first, then attach CP_Terrain and confirm CP_Dither is preserved.
    FString Error;
    if (!TestTrue(TEXT("Visual mesh accepts CP_Dither"),
            P4SetCreatorVisualDither(Actor->GetStaticMeshComponent(), true, Error)))
    {
        AddError(Error);
        return false;
    }
    TestEqual(TEXT("Visual mesh uses CP_Dither"), Actor->GetStaticMeshComponent()->GetCollisionProfileName(),
        FName(TEXT("CP_Dither")));

    UStaticMeshComponent* TerrainComp = nullptr;
    if (!TestTrue(TEXT("Attach CP_Terrain with auto-detected multi-slot tags"),
            P4AttachCreatorCollisionComponent(Actor, nullptr, FName(TEXT("CP_Terrain")), {}, TerrainComp, Error)))
    {
        AddError(Error);
        return false;
    }
    TestEqual(TEXT("Visual CP_Dither is preserved after attaching collision"),
        Actor->GetStaticMeshComponent()->GetCollisionProfileName(), FName(TEXT("CP_Dither")));

    TArray<uint32> ReadTags;
    TestTrue(TEXT("Multi-slot tags read back from StaticCollisionComponent"), P4ReadGroundTags(TerrainComp, ReadTags));
    if (TestEqual(TEXT("Read back 3 distinct per-slot tags"), ReadTags.Num(), 3))
    {
        TestEqual(TEXT("Slot 0 tag"), ReadTags[0], 0x80400022u);
        TestEqual(TEXT("Slot 1 tag"), ReadTags[1], 0xc0c0000au);
        TestEqual(TEXT("Slot 2 tag"), ReadTags[2], 0x41c00002u);
    }

    // 4. Update all 3 slot tags to distinct custom values + switch to CP_TerrainIgnorePikmin and back.
    const TArray<uint32> CustomTags = {0x83c00022u, 0xc2c00002u, 0x45000102u};
    if (!TestTrue(TEXT("Update per-slot tags + profile"),
            P4SetComponentCollisionTags(TerrainComp, CustomTags, FName(TEXT("CP_TerrainIgnorePikmin")), Error)))
    {
        AddError(Error);
        return false;
    }
    TestEqual(TEXT("Collision profile updated to CP_TerrainIgnorePikmin"), TerrainComp->GetCollisionProfileName(),
        FName(TEXT("CP_TerrainIgnorePikmin")));
    TestTrue(TEXT("CP_TerrainIgnorePikmin affects navigation"), TerrainComp->CanEverAffectNavigation());
    TestTrue(TEXT("Updated multi-slot tags read back"), P4ReadGroundTags(TerrainComp, ReadTags));
    TestEqual(TEXT("Updated multi-slot tags match exactly"), ReadTags, CustomTags);

    // 5. Attach a SECOND collision component with a SEPARATE collision mesh and CP_DroneWall profile.
    UStaticMeshComponent* DroneComp = nullptr;
    if (!TestTrue(TEXT("Attach separate collision mesh with CP_DroneWall"),
            P4AttachCreatorCollisionComponent(
                Actor, SeparateCol.Get(), FName(TEXT("CP_DroneWall")), {}, DroneComp, Error)))
    {
        AddError(Error);
        return false;
    }
    TestTrue(TEXT("Drone wall uses separate collision mesh"), DroneComp->GetStaticMesh() == SeparateCol.Get());
    TestTrue(TEXT("Visual mesh stays on SM_Multi"), Actor->GetStaticMeshComponent()->GetStaticMesh() == MultiMesh.Get());
    TestEqual(TEXT("Drone wall profile is CP_DroneWall"), DroneComp->GetCollisionProfileName(),
        FName(TEXT("CP_DroneWall")));
    TestFalse(TEXT("Drone wall does not affect navigation"), DroneComp->CanEverAffectNavigation());
    TestTrue(TEXT("Drone wall auto-detected separate mesh slot tags"), P4ReadGroundTags(DroneComp, ReadTags));
    if (TestEqual(TEXT("Separate collision mesh has 2 slot tags"), ReadTags.Num(), 2))
    {
        TestEqual(TEXT("Separate mesh slot 0"), ReadTags[0], 0x83c00022u);
        TestEqual(TEXT("Separate mesh slot 1"), ReadTags[1], 0xc0000040u);
    }

    // 6. Swap TerrainComp to SeparateCol via P4SetComponentCollisionMesh and confirm slot count resizes cleanly.
    if (!TestTrue(TEXT("Swap collision mesh on existing component"),
            P4SetComponentCollisionMesh(TerrainComp, SeparateCol.Get(), Error)))
    {
        AddError(Error);
        return false;
    }
    TestTrue(TEXT("Swapped component mesh updated"), TerrainComp->GetStaticMesh() == SeparateCol.Get());
    TestTrue(TEXT("Swapped component tags resized to 2"), P4ReadGroundTags(TerrainComp, ReadTags) && ReadTags.Num() == 2);

    // 7. Refuse invalid visual profile on StaticCollisionComponent and cleanly remove DroneComp.
    TestFalse(TEXT("CP_Dither is refused on StaticCollisionComponent"),
        P4SetComponentCollisionTags(TerrainComp, ReadTags, FName(TEXT("CP_Dither")), Error));
    TestTrue(TEXT("Remove instance-added DroneComp"), P4RemoveCreatorCollisionComponent(DroneComp, Error));
    TestTrue(TEXT("Disable visual CP_Dither"), P4SetCreatorVisualDither(Actor->GetStaticMeshComponent(), false, Error));
    TestTrue(TEXT("Visual mesh returns to NoCollision"),
        Actor->GetStaticMeshComponent()->GetCollisionEnabled() == ECollisionEnabled::NoCollision);

    // 8. Removing the last physical collision component gives back only what adding one took: a visual mesh the
    // add turned off blocks again, and a mesh that was off for another reason stays off.
    UStaticMeshComponent* VisualComp = Actor->GetStaticMeshComponent();
    TestTrue(TEXT("Remove the last physical collision component"),
        P4RemoveCreatorCollisionComponent(TerrainComp, Error));
    TestEqual(TEXT("A visual mesh on the NoCollision profile stays off"), VisualComp->GetCollisionProfileName(),
        UCollisionProfile::NoCollision_ProfileName);
    VisualComp->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
    UStaticMeshComponent* PhysicalComp = nullptr;
    UStaticMeshComponent* QueryComp = nullptr;
    if (!TestTrue(TEXT("Attach CP_Terrain to a blocking visual mesh"),
            P4AttachCreatorCollisionComponent(Actor, nullptr, FName(TEXT("CP_Terrain")), {}, PhysicalComp, Error)) ||
        !TestTrue(TEXT("Attach CP_DroneWall beside it"),
            P4AttachCreatorCollisionComponent(
                Actor, SeparateCol.Get(), FName(TEXT("CP_DroneWall")), {}, QueryComp, Error)))
    {
        AddError(Error);
        return false;
    }
    TestTrue(TEXT("Adding physical collision turns the visual mesh off"),
        VisualComp->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
    TestTrue(TEXT("Remove the physical component"), P4RemoveCreatorCollisionComponent(PhysicalComp, Error));
    TestEqual(TEXT("The visual mesh blocks again"), VisualComp->GetCollisionProfileName(),
        UCollisionProfile::BlockAll_ProfileName);
    VisualComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    TestTrue(TEXT("Remove the query-only component"), P4RemoveCreatorCollisionComponent(QueryComp, Error));
    TestTrue(TEXT("Removing a query-only component leaves the visual mesh off"),
        VisualComp->GetCollisionEnabled() == ECollisionEnabled::NoCollision);

    return !HasAnyErrors();
}
#endif
