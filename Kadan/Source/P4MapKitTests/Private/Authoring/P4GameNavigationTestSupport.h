#pragma once
#if P4_MAPKIT_TESTS
#include "P4ExportNavigation.h"
#include "P4GameNames.h"
#include "P4NewLevel.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "NavigationSystem.h"
#include "UObject/UnrealType.h"

// What a test's level needs before it exports as an area, a cave floor or a stage: the game's navigation, which
// export refuses such a level without (docs/internals/navigation.md).
namespace P4GameNavigationTest
{
// While it lives, the game's navigation system has the game's three agents. A project set up by Kadan has them from
// its settings; a test host that has none of the game's gets them here, and loses them again.
struct FAgents
{
    UNavigationSystemV1* Defaults = nullptr;
    FArrayProperty* Field = nullptr;
    FString Before;
    bool bGiven = false;

    FAgents()
    {
        UClass* Class = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".CarrotNavigationSystem"));
        Defaults = Class ? Cast<UNavigationSystemV1>(Class->GetDefaultObject()) : nullptr;
        Field = FindFProperty<FArrayProperty>(UNavigationSystemV1::StaticClass(), TEXT("SupportedAgents"));
        if (!Defaults || !Field)
            return;
        for (const FNavDataConfig& Agent : Defaults->GetSupportedAgents())
            if (const UClass* Data = Agent.GetNavDataClass<ANavigationData>())
                if (Data->GetOutermost()->GetName() == TEXT(P4_GAME_SCRIPT_PACKAGE))
                    return;
        void* Value = Field->ContainerPtrToValuePtr<void>(Defaults);
        Field->ExportTextItem(Before, Value, nullptr, Defaults, PPF_None, nullptr);
        // The three agents as the game's settings have them, but for the colors and query extents.
        const TCHAR* Agents = TEXT("(")
            TEXT("(Name=\"Pikmin\",NavDataClass=/Script/Carrot4.RecastNavMeshPikmin,AgentRadius=12.0,AgentHeight=10.0,")
            TEXT("AgentStepHeight=-1.0,PreferredNavData=/Script/Carrot4.RecastNavMeshPikmin),")
            TEXT("(Name=\"SmallOtakara\",NavDataClass=/Script/Carrot4.RecastNavMeshOtakaraSmall,AgentRadius=34.0,")
            TEXT("AgentHeight=10.0,AgentStepHeight=-1.0,PreferredNavData=/Script/Carrot4.RecastNavMeshOtakaraSmall),")
            TEXT("(Name=\"BigOtakara\",NavDataClass=/Script/Carrot4.RecastNavMeshOtakaraBig,AgentRadius=70.0,")
            TEXT("AgentHeight=10.0,AgentStepHeight=6.0,PreferredNavData=/Script/Carrot4.RecastNavMeshOtakaraBig)")
            TEXT(")");
        bGiven = Field->ImportText(Agents, Value, PPF_None, Defaults) != nullptr;
    }
    ~FAgents()
    {
        if (!bGiven)
            return;
        void* Value = Field->ContainerPtrToValuePtr<void>(Defaults);
        FScriptArrayHelper(Field, Value).EmptyValues();
        if (!Before.IsEmpty())
            Field->ImportText(*Before, Value, PPF_None, Defaults);
    }
    FAgents(const FAgents&) = delete;
    FAgents& operator=(const FAgents&) = delete;
};

// Puts a 20 m floor and navigation bounds around it in the level, and builds the game's navigation there.
inline bool Build(FAutomationTestBase& Test, UWorld* World)
{
    if (!Test.TestTrue(TEXT("The level is there to get its navigation"), World && World->PersistentLevel))
        return false;
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    FActorSpawnParameters Spawn;
    Spawn.OverrideLevel = World->PersistentLevel;
    AStaticMeshActor* Floor = Cube
        ? World->SpawnActor<AStaticMeshActor>(FVector(0.f, 0.f, -50.f), FRotator::ZeroRotator, Spawn)
        : nullptr;
    if (!Test.TestNotNull(TEXT("The test level's floor"), Floor))
        return false;
    Floor->GetStaticMeshComponent()->SetStaticMesh(Cube);
    Floor->SetActorScale3D(FVector(20.f, 20.f, 1.f));
    if (!Test.TestNotNull(TEXT("The test level's navigation bounds"),
            P4PlaceNavigationBounds(World->PersistentLevel, FVector(4000.f, 4000.f, 2000.f))))
        return false;
    TArray<FString> Built;
    FString Error;
    return Test.TestTrue(TEXT("The test level gets the game's navigation: ") + Error,
        P4BuildGameNavigation(World, Built, Error));
}
} // namespace P4GameNavigationTest
#endif
