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

// A game class whose AI blob holds the links of its NavLinkForAdjust. Base is the Blueprint that makes the component,
// Placed a child of it that is placed instead (GYBox, whose NavLinkForAdjust is GYBoxBase's).
struct FAdjusted
{
    const TCHAR* Actor;
    const TCHAR* AI;
    const TCHAR* Base;
    const TCHAR* Placed;
};

const FAdjusted Adjusted[] = {
    {TEXT("HandleBoardActor"), TEXT("HandleBoardAIComponent"), TEXT("/Game/Carrot4/Placeables/WorkObjects/HandleBoard/GHandleBoard"), nullptr},
    {TEXT("PullNekkoActor"), TEXT("PullNekkoAIComponent"), TEXT("/Game/Carrot4/Placeables/WorkObjects/PullNekko/GPullNekko"), nullptr},
    {TEXT("YBoxActor"), TEXT("PushGimmickAIComponent"), TEXT("/Game/Carrot4/Placeables/WorkObjects/YBox/GYBoxBase"),
        TEXT("/Game/Carrot4/Placeables/WorkObjects/YBox/GYBox")},
};

bool SameVector(const P::Value* Value, const FVector& At)
{
    return Value && Value->Words[0] == P::Value::FloatBits(At.X) && Value->Words[1] == P::Value::FloatBits(At.Y) &&
        Value->Words[2] == P::Value::FloatBits(At.Z);
}
} // namespace

// The game's flipboard, pull-cat and climbable box write the links of their NavLinkForAdjust into their AI blob
// (PlacedActor.NavLinkForAdjust.Links), and their Blueprints make that component, so the class defaults have none: the
// class's links are in the component's template. A placed one with the class's links gets a row with no AI blob; with
// a link moved, the blob holds the placed links. The project's own classes are used where it has them, and stand-ins
// with the same components at the game's paths where it does not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4NavLinkForAdjustTest, "P4MapKit.Export.NavLinkForAdjust",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4NavLinkForAdjustTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    for (const FAdjusted& Case : Adjusted)
        if (!P4GameClassNamed(Case.Actor) || !P4GameClassNamed(Case.AI))
        {
            AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
            return true;
        }
    // A child class goes before its parent, and the world before the classes of its actors.
    TArray<TUniquePtr<FGameClassHere>> Classes;
    ON_SCOPE_EXIT
    {
        while (Classes.Num())
            Classes.Pop();
    };
    const FString Run = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower().Left(8);
    const FString Root = TEXT("/Game/Mods/navlink") + Run;
    UPackage* MapPackage = CreatePackage(*(Root + TEXT("/Maps/NavLinkTest")));
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, TEXT("NavLinkTest"), MapPackage, false);
    if (!TestNotNull(TEXT("A world of the test's own is made"), World))
        return false;
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        MapPackage->SetDirtyFlag(false);
        MapPackage->MarkPendingKill();
    };

    float Along = 0.f;
    for (const FAdjusted& Case : Adjusted)
    {
        UClass* AIClass = P4GameClassNamed(Case.AI);
        const FString BaseName = FPackageName::GetLongPackageAssetName(Case.Base);
        FGameClassHere& Base = *Classes.Add_GetRef(MakeUnique<FGameClassHere>(P4GameClassNamed(Case.Actor), Case.Base, *BaseName));
        if (Base.Made)
        {
            // As the game's Blueprint makes them: the AI component and NavLinkForAdjust are its own components.
            USimpleConstructionScript* Script = Base.Made->SimpleConstructionScript;
            Script->AddNode(Script->CreateNode(AIClass, TEXT("ObjectAI")));
            USCS_Node* Node = Script->CreateNode(UNavLinkComponent::StaticClass(), TEXT("NavLinkForAdjust"));
            Script->AddNode(Node);
            if (auto* Template = Cast<UNavLinkComponent>(Node->ComponentTemplate))
                Template->Links = {FNavigationLink(FVector(-60.f, 0.f, 0.f), FVector(140.f, 0.f, 40.f))};
            FBlueprintEditorUtils::MarkBlueprintAsModified(Base.Made);
            FKismetEditorUtilities::CompileBlueprint(Base.Made);
        }
        UClass* Class = Base.Class;
        if (Case.Placed && Base.Class)
        {
            const FString PlacedName = FPackageName::GetLongPackageAssetName(Case.Placed);
            Class = Classes.Add_GetRef(MakeUnique<FGameClassHere>(Base.Class, Case.Placed, *PlacedName))->Class;
        }
        const FString Name = Class ? Class->GetName() : FString(Case.Base);
        if (!TestNotNull(Name + TEXT(" is here"), Class))
            continue;
        bool OnDefaults = false;
        for (UActorComponent* Part : TInlineComponentArray<UActorComponent*>(Class->GetDefaultObject<AActor>()))
            OnDefaults |= Part && Part->GetFName() == TEXT("NavLinkForAdjust");
        TestFalse(Name + TEXT("'s class defaults have no NavLinkForAdjust: its Blueprint makes it"), OnDefaults);

        FActorSpawnParameters Spawn;
        Spawn.ObjectFlags = RF_Transient | RF_Transactional;
        AActor* Actor = World->SpawnActor<AActor>(Class, FTransform(FVector(Along, 300.f, 0.f)), Spawn);
        Along += 1000.f;
        if (!TestNotNull(Name + TEXT(" is placed"), Actor))
            continue;
        UNavLinkComponent* Links = nullptr;
        UActorComponent* AI = nullptr;
        for (UActorComponent* Part : Actor->GetComponents())
        {
            if (Part && Part->GetFName() == TEXT("NavLinkForAdjust"))
                Links = Cast<UNavLinkComponent>(Part);
            if (Part && Part->IsA(AIClass))
                AI = Part;
        }
        if (!TestTrue(Name + TEXT(" placed has its AI component and a NavLinkForAdjust its Blueprint made"),
                AI && Links && Links->CreationMethod == EComponentCreationMethod::SimpleConstructionScript))
            continue;

        P::Context Chain;
        Chain.ComponentChain = NativeChain(AI->GetClass());
        Chain.ActorChain = NativeChain(Actor->GetClass());
        // The AI blob of the placed object's row, or none.
        const auto Build = [&](TOptional<P::Blob>& Out, FString& Error) -> bool
        {
            FP4PlacementList List;
            ON_SCOPE_EXIT
            {
                P4ReleasePlacementList(List);
            };
            if (!P4BuildPlacementList(TEXT("test.navlink") + Run, Root, MapPackage->GetName(), {Actor}, List, Error))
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

        // The class's links: the options are the class's, so the row has no AI blob.
        {
            TOptional<P::Blob> Blob;
            FString Error;
            if (TestTrue(Name + TEXT("'s row is written with the class's links: ") + Error, Build(Blob, Error)))
                TestFalse(Name + TEXT("'s row has no AI blob, as its options are the class's"), Blob.IsSet());
        }

        // A link moved: the blob holds the placed links.
        if (!Links->Links.Num())
            Links->Links.Add(FNavigationLink());
        Links->Links[0].Right += FVector(35.f, 20.f, 15.f);
        {
            TOptional<P::Blob> Blob;
            FString Error;
            if (TestTrue(Name + TEXT("'s row is written with a link moved: ") + Error, Build(Blob, Error)) &&
                TestTrue(Name + TEXT("'s row has an AI blob for the moved link"), Blob.IsSet()))
            {
                const P::Value* Said = Blob->Root.Find("PlacedActor.NavLinkForAdjust.Links");
                if (TestTrue(Name + TEXT("'s blob has one entry for each of its links"),
                        Said && Said->Items.size() == size_t(Links->Links.Num())))
                    for (int32 Each = 0; Each < Links->Links.Num(); ++Each)
                    {
                        const P::Value& Link = Said->Items[size_t(Each)];
                        TestTrue(FString::Printf(TEXT("%s's link %d is the placed one"), *Name, Each),
                            SameVector(Link.Find("Left"), Links->Links[Each].Left) &&
                                SameVector(Link.Find("Right"), Links->Links[Each].Right));
                    }
            }
        }
    }
    return !HasAnyErrors();
}
#endif
