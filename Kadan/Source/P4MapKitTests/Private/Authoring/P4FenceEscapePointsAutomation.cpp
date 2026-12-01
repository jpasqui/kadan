#if P4_MAPKIT_TESTS
#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "P4ExportDriver.h"
#include "P4GameNames.h"
#include "P4PlacementExport.h"
#include "P4MapKitCore/placement_params.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace
{
namespace P = P4MapKit::Placement;
const TCHAR* const FenceClass = TEXT("/Game/Carrot4/Placeables/Gimmicks/Fence/GFence.GFence_C");

// The struct value of a property path on an object ("ObjectAIParameter.bIgnoreLaterTask").
FProperty* Field(UObject* Object, const TCHAR* Struct, const TCHAR* Name, void*& Data)
{
    FStructProperty* Outer = CastField<FStructProperty>(Object->GetClass()->FindPropertyByName(Struct));
    FProperty* Inner = Outer ? Outer->Struct->FindPropertyByName(Name) : nullptr;
    Data = Inner ? Inner->ContainerPtrToValuePtr<void>(Outer->ContainerPtrToValuePtr<void>(Object)) : nullptr;
    return Inner;
}

std::vector<std::string> NativeChain(const UClass* Class)
{
    std::vector<std::string> Out;
    for (; Class; Class = Class->GetSuperClass())
        if (Class->HasAnyClassFlags(CLASS_Native))
            Out.push_back(TCHAR_TO_UTF8(*Class->GetName()));
    return Out;
}
} // namespace

// GFence says it has escape points (ObjectAIParameter.EscapePointSerializeNum, 2 in GFenceBase) but has no
// components tagged EscapePoint, and the game's rows of it hold that count and no points (AP_Cave033_F00_P_Objects).
// A placed GFence whose options changed gets that blob: the count and no run. With two tagged components the row
// has their two places; with one, fewer than the count, export refuses it by name.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4FenceEscapePointsTest, "P4MapKit.Export.FenceEscapePoints",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4FenceEscapePointsTest::RunTest(const FString&)
{
    UClass* Fence = LoadObject<UClass>(nullptr, FenceClass, nullptr, LOAD_NoWarn | LOAD_Quiet);
    UClass* AIClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".ObjectAIComponent"));
    if (!Fence || !AIClass)
    {
        AddWarning(TEXT("P4MapKit test not run. FenceEscapePoints needs a project with the game's GFence imported ")
                       TEXT("(kadan_fixture.py copy ux-split-flow)."));
        return true;
    }
    const FString Run = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower().Left(8);
    const FString Root = TEXT("/Game/Mods/fence") + Run;
    UPackage* MapPackage = CreatePackage(*(Root + TEXT("/Maps/FenceTest")));
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, TEXT("FenceTest"), MapPackage, false);
    if (!TestNotNull(TEXT("A world of the test's own is made"), World))
        return false;
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        MapPackage->SetDirtyFlag(false);
        MapPackage->MarkPendingKill();
    };
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags = RF_Transient | RF_Transactional;
    AActor* Actor = World->SpawnActor<AActor>(Fence, FTransform(FVector(100.f, 200.f, 0.f)), Spawn);
    if (!TestNotNull(TEXT("A GFence is placed"), Actor))
        return false;
    UActorComponent* AI = nullptr;
    for (UActorComponent* Component : Actor->GetComponents())
        if (Component && Component->IsA(AIClass))
            AI = Component;
    void* CountData = nullptr;
    void* OptionData = nullptr;
    FNumericProperty* Count =
        AI ? CastField<FNumericProperty>(Field(AI, TEXT("ObjectAIParameter"), TEXT("EscapePointSerializeNum"), CountData))
           : nullptr;
    FBoolProperty* Option =
        AI ? CastField<FBoolProperty>(Field(AI, TEXT("ObjectAIParameter"), TEXT("bIgnoreLaterTask"), OptionData)) : nullptr;
    if (!TestTrue(TEXT("The fence has its AI component with the escape point count and an option"), AI && Count && Option))
        return false;
    const uint64 Points = Count->GetUnsignedIntPropertyValue(CountData);
    if (!TestTrue(TEXT("GFence says it has escape points"), Points > 0))
        return false;
    TestFalse(TEXT("GFence has no component tagged EscapePoint"),
        Actor->GetComponentsByTag(USceneComponent::StaticClass(), TEXT("EscapePoint")).Num() > 0);
    // An option changed, so export writes the AI blob from the actor's values.
    Option->SetPropertyValue(OptionData, !Option->GetPropertyValue(OptionData));

    P::Context Chain;
    Chain.ComponentChain = NativeChain(AI->GetClass());
    Chain.ActorChain = NativeChain(Actor->GetClass());
    const auto Build = [&](P::Blob& Out, FString& Error) -> bool
    {
        FP4PlacementList List;
        ON_SCOPE_EXIT
        {
            P4ReleasePlacementList(List);
        };
        if (!P4BuildPlacementList(TEXT("test.fence") + Run, Root, MapPackage->GetName(), {Actor}, List, Error))
            return false;
        const FP4PlacementRow* Row = List.Rows.FindByPredicate([&](const FP4PlacementRow& One) { return One.Blobs.Contains(TEXT("AI.Static")); });
        if (!Row)
        {
            Error = TEXT("no row has an AI.Static blob");
            return false;
        }
        const TArray<uint8>& Bytes = Row->Blobs[TEXT("AI.Static")];
        std::string Why;
        if (!P::Decode(P::Slot::AIStatic, Chain, std::vector<uint8>(Bytes.GetData(), Bytes.GetData() + Bytes.Num()),
                P::RowVersion, Out, Why) ||
            !Out.Exact())
        {
            Error = TEXT("the AI.Static blob does not read whole: ") + FString(UTF8_TO_TCHAR(Why.c_str()));
            return false;
        }
        return true;
    };

    // No tagged components: the game's way, the count and no points.
    {
        P::Blob Blob;
        FString Error;
        if (TestTrue(TEXT("The fence's row is written: ") + Error, Build(Blob, Error)))
        {
            const P::Value* Said = Blob.Root.Find("ObjectAIParameter.EscapePointSerializeNum");
            TestTrue(TEXT("The row keeps the fence's escape point count"), Said && Said->Bits == Points);
            TestNull(TEXT("The row has no escape points, as the game's rows of GFence"), Blob.Root.Find("EscapePoints"));
        }
    }

    // As many tagged components as the count: the row has their places, in component order.
    TArray<USceneComponent*> Added;
    for (uint64 Each = 0; Each < Points; ++Each)
    {
        USceneComponent* One = NewObject<USceneComponent>(Actor, *FString::Printf(TEXT("EscapePoint%llu"), Each + 1));
        One->ComponentTags.Add(TEXT("EscapePoint"));
        One->SetupAttachment(Actor->GetRootComponent());
        One->SetRelativeLocation(FVector(10.f * float(Each + 1), 0.f, 5.f));
        Actor->AddInstanceComponent(One);
        One->RegisterComponent();
        Added.Add(One);
    }
    {
        P::Blob Blob;
        FString Error;
        if (TestTrue(TEXT("The fence's row is written with its escape points: ") + Error, Build(Blob, Error)))
        {
            const P::Value* Escape = Blob.Root.Find("EscapePoints");
            if (TestTrue(TEXT("The row has one escape point for each tagged component"), Escape && Escape->Items.size() == Points))
                for (uint64 Each = 0; Each < Points; ++Each)
                {
                    const FVector At = Added[int32(Each)]->GetComponentLocation();
                    const P::Value& Point = Escape->Items[size_t(Each)];
                    TestTrue(FString::Printf(TEXT("Escape point %llu is where its component is"), Each + 1),
                        Point.Words[0] == P::Value::FloatBits(At.X) && Point.Words[1] == P::Value::FloatBits(At.Y) &&
                            Point.Words[2] == P::Value::FloatBits(At.Z));
                }
        }
    }

    // Some tagged components, but fewer than the count: refused, by name.
    if (Points > 1)
    {
        for (int32 Each = 1; Each < Added.Num(); ++Each)
            Added[Each]->DestroyComponent();
        P::Blob Blob;
        FString Error;
        TestFalse(TEXT("A fence with fewer tagged components than its count is refused"), Build(Blob, Error));
        TestTrue(TEXT("The refusal names the tag: ") + Error, Error.Contains(TEXT("fewer components tagged EscapePoint")));
    }
    return !HasAnyErrors();
}
#endif
