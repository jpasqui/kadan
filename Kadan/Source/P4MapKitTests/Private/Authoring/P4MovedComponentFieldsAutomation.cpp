#if P4_MAPKIT_TESTS
#include "CoreMinimal.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "NavLinkComponent.h"
#include "P4ExportDriverTestShared.h"
#include "P4GeneratedScene.h"
#include "P4PlacementExport.h"
#include "P4MapKitCore/placement_params.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace
{
namespace P = P4MapKit::Placement;

std::vector<std::string> NativeChain(const UClass* Class)
{
    std::vector<std::string> Out;
    for (; Class; Class = Class->GetSuperClass())
        if (Class->HasAnyClassFlags(CLASS_Native))
            Out.push_back(TCHAR_TO_UTF8(*Class->GetName()));
    return Out;
}

bool SameVector(const P::Value* Value, const FVector& At)
{
    return Value && Value->Words[0] == P::Value::FloatBits(At.X) && Value->Words[1] == P::Value::FloatBits(At.Y) &&
        Value->Words[2] == P::Value::FloatBits(At.Z);
}

// The escape point count of an AI component (ObjectAIParameter.EscapePointSerializeNum).
FNumericProperty* EscapeCount(UObject* AI, void*& Data)
{
    FStructProperty* Outer = CastField<FStructProperty>(AI->GetClass()->FindPropertyByName(TEXT("ObjectAIParameter")));
    FNumericProperty* Inner =
        Outer ? CastField<FNumericProperty>(Outer->Struct->FindPropertyByName(TEXT("EscapePointSerializeNum"))) : nullptr;
    Data = Inner ? Inner->ContainerPtrToValuePtr<void>(Outer->ContainerPtrToValuePtr<void>(AI)) : nullptr;
    return Inner;
}
} // namespace

// What the game takes from a placed object's components into its blob (a geyser's nav link: GeyserAIComponent's
// NavLinkComponent.Links; its escape points' world places) counts as changed when it is not what the class makes: a
// geyser placed as its class has it gets a row with no AI blob, and one with its landing point or an escape point
// moved gets an AI blob that holds the move. Put back, the row has no blob again. The project's GGeyser is used where it
// has one, and a stand-in with the same components at the game's path where it does not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4MovedComponentFieldsTest, "P4MapKit.Export.MovedComponentFields",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4MovedComponentFieldsTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    UClass* GeyserActor = P4GameClassNamed(TEXT("GeyserActor"));
    UClass* GeyserAI = P4GameClassNamed(TEXT("GeyserAIComponent"));
    if (!GeyserActor || !GeyserAI)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    FGameClassHere Geyser(GeyserActor, TEXT("/Game/Carrot4/Placeables/Gimmicks/Geyser/GGeyser"), TEXT("GGeyser"));
    if (Geyser.Made)
    {
        // As the game's GGeyser makes them: its AI component, its nav link to the landing point and an escape point.
        USimpleConstructionScript* Script = Geyser.Made->SimpleConstructionScript;
        USCS_Node* AINode = Script->CreateNode(GeyserAI, TEXT("GeyserAI"));
        Script->AddNode(AINode);
        void* CountData = nullptr;
        if (FNumericProperty* Count = EscapeCount(AINode->ComponentTemplate, CountData))
            Count->SetIntPropertyValue(CountData, int64(1));
        USCS_Node* LinkNode = Script->CreateNode(UNavLinkComponent::StaticClass(), TEXT("NavLink"));
        Script->AddNode(LinkNode);
        if (auto* Template = Cast<UNavLinkComponent>(LinkNode->ComponentTemplate))
            Template->Links = {FNavigationLink(FVector(1.f, 0.f, 0.f), FVector(100.f, 0.f, 10.f))};
        USCS_Node* EscapeNode = Script->CreateNode(USceneComponent::StaticClass(), TEXT("EscapePoint1"));
        Script->AddNode(EscapeNode);
        if (auto* Template = Cast<USceneComponent>(EscapeNode->ComponentTemplate))
        {
            Template->ComponentTags.Add(TEXT("EscapePoint"));
            Template->SetRelativeLocation_Direct(FVector(0.f, 120.f, 0.f));
        }
        FBlueprintEditorUtils::MarkBlueprintAsModified(Geyser.Made);
        FKismetEditorUtilities::CompileBlueprint(Geyser.Made);
    }
    if (!TestNotNull(TEXT("GGeyser is here"), Geyser.Class))
        return false;
    const FString Run = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower().Left(8);
    const FString Root = TEXT("/Game/Mods/moved") + Run;
    UPackage* MapPackage = CreatePackage(*(Root + TEXT("/Maps/MovedTest")));
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, TEXT("MovedTest"), MapPackage, false);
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
    // Turned, so that an escape point's world place is not its relative one.
    AActor* Actor = World->SpawnActor<AActor>(
        Geyser.Class, FTransform(FRotator(0.f, 30.f, 0.f), FVector(500.f, 300.f, 0.f)), Spawn);
    if (!TestNotNull(TEXT("A geyser is placed"), Actor))
        return false;
    UActorComponent* AI = nullptr;
    UNavLinkComponent* Links = nullptr;
    TArray<USceneComponent*> Escapes;
    for (UActorComponent* Part : Actor->GetComponents())
    {
        if (Part && Part->IsA(GeyserAI))
            AI = Part;
        if (!Links)
            Links = Cast<UNavLinkComponent>(Part);
    }
    // In the actor's component order, as the game writes the run.
    TInlineComponentArray<USceneComponent*> Scene(Actor);
    for (USceneComponent* Part : Scene)
        if (Part && Part->ComponentHasTag(TEXT("EscapePoint")))
            Escapes.Add(Part);
    if (!TestTrue(TEXT("The geyser has its AI component and a nav link with a link"), AI && Links && Links->Links.Num()))
        return false;

    P::Context Chain;
    Chain.ComponentChain = NativeChain(AI->GetClass());
    Chain.ActorChain = NativeChain(Actor->GetClass());
    // The AI blob of the geyser's row, or none.
    const auto Build = [&](TOptional<P::Blob>& Out, FString& Error) -> bool
    {
        FP4PlacementList List;
        ON_SCOPE_EXIT
        {
            P4ReleasePlacementList(List);
        };
        if (!P4BuildPlacementList(TEXT("test.moved") + Run, Root, MapPackage->GetName(), {Actor}, List, Error))
            return false;
        if (List.Rows.Num() != 1)
        {
            Error = FString::Printf(TEXT("%d rows"), List.Rows.Num());
            return false;
        }
        const TArray<uint8>* Bytes = List.Rows[0].Blobs.Find(TEXT("AI.Static"));
        if (!Bytes)
            return true;
        P::Blob Blob;
        std::string Why;
        if (!P::Decode(P::Slot::AIStatic, Chain, std::vector<uint8>(Bytes->GetData(), Bytes->GetData() + Bytes->Num()),
                P::RowVersion, Blob, Why) ||
            !Blob.Exact())
        {
            Error = TEXT("the AI.Static blob does not read whole: ") + FString(UTF8_TO_TCHAR(Why.c_str()));
            return false;
        }
        Out = Blob;
        return true;
    };
    const auto NoBlob = [&](const FString& What)
    {
        TOptional<P::Blob> Blob;
        FString Error;
        if (TestTrue(What + TEXT(": the row is written: ") + Error, Build(Blob, Error)))
            TestFalse(What + TEXT(": the row has no AI blob"), Blob.IsSet());
    };
    // The blob's links are the placed ones.
    const auto HoldsLinks = [&](const P::Blob& Blob, const FString& What)
    {
        const P::Value* Said = Blob.Root.Find("NavLinkComponent.Links");
        if (TestTrue(What + TEXT(": the blob has one entry for each link"),
                Said && Said->Items.size() == size_t(Links->Links.Num())))
            for (int32 Each = 0; Each < Links->Links.Num(); ++Each)
                TestTrue(FString::Printf(TEXT("%s: link %d is the placed one"), *What, Each),
                    SameVector(Said->Items[size_t(Each)].Find("Left"), Links->Links[Each].Left) &&
                        SameVector(Said->Items[size_t(Each)].Find("Right"), Links->Links[Each].Right));
    };

    NoBlob(TEXT("As the class has it"));

    // The landing point moved: the link is written.
    const TArray<FNavigationLink> ClassLinks = Links->Links;
    Links->Links[0].Right = FVector(850.f, 0.f, 0.f);
    {
        TOptional<P::Blob> Blob;
        FString Error;
        if (TestTrue(TEXT("Landing point moved: the row is written: ") + Error, Build(Blob, Error)) &&
            TestTrue(TEXT("Landing point moved: the row has an AI blob"), Blob.IsSet()))
            HoldsLinks(*Blob, TEXT("Landing point moved"));
    }
    Links->Links = ClassLinks;
    NoBlob(TEXT("Landing point put back"));

    // An escape point moved: the run holds the placed world places.
    void* CountData = nullptr;
    FNumericProperty* Count = EscapeCount(AI, CountData);
    const int64 Points = Count ? Count->GetSignedIntPropertyValue(CountData) : 0;
    if (Escapes.Num() && Points > 0)
    {
        USceneComponent* Moved = Escapes[0];
        const FVector Was = Moved->GetRelativeLocation();
        Moved->SetRelativeLocation(Was + FVector(40.f, 0.f, 0.f));
        TOptional<P::Blob> Blob;
        FString Error;
        if (TestTrue(TEXT("Escape point moved: the row is written: ") + Error, Build(Blob, Error)) &&
            TestTrue(TEXT("Escape point moved: the row has an AI blob"), Blob.IsSet()))
        {
            const P::Value* Places = Blob->Root.Find("EscapePoints");
            const int32 Written = int32(FMath::Min<int64>(Points, Escapes.Num()));
            if (TestTrue(TEXT("Escape point moved: the blob has the run of escape points"),
                    Places && Places->Items.size() == size_t(Written)))
                for (int32 Each = 0; Each < Written; ++Each)
                    TestTrue(FString::Printf(TEXT("Escape point %d is where it is placed"), Each),
                        SameVector(&Places->Items[size_t(Each)], Escapes[Each]->GetComponentLocation()));
            HoldsLinks(*Blob, TEXT("Escape point moved"));
        }
        Moved->SetRelativeLocation(Was);
        NoBlob(TEXT("Escape point put back"));
    }
    else
        AddWarning(TEXT("The geyser has no escape points to move: that part was not run."));
    return !HasAnyErrors();
}
#endif
