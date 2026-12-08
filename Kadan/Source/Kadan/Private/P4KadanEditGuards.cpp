#include "P4KadanReadOnly.h"
#include "P4LevelContent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/Package.h"

namespace P4Kadan
{
namespace
{
// Imported game actors of each open level, keyed weakly so unloaded worlds evict automatically.
TMap<TWeakObjectPtr<UWorld>, TSet<FName>> GameActors;
} //namespace

AActor* GameActorOf(const UObject* Object)
{
    if (!Object || Object->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
        return nullptr;
    AActor* Actor = const_cast<AActor*>(Cast<AActor>(Object));
    if (!Actor)
        Actor = Object->GetTypedOuter<AActor>();
    if (!Actor || !Actor->GetLevel())
        return nullptr;
    UWorld* World = UWorld::FindWorldInPackage(Actor->GetOutermost());
    if (!World || World->PersistentLevel != Actor->GetLevel())
        return nullptr;
    const TSet<FName>* Names = GameActors.Find(World);
    if (!Names)
    {
        for (auto It = GameActors.CreateIterator(); It; ++It)
            if (!It.Key().IsValid())
                It.RemoveCurrent();
        Names = &GameActors.Add(World, P4ImportedLevelActors(World));
    }
    return Names->Contains(Actor->GetFName()) ? Actor : nullptr;
}

#if P4_KADAN_TEST_SEAMS
void ForgetGameActorNamesForTest(UWorld* World)
{
    GameActors.Remove(World);
}
#endif
} //namespace P4Kadan
