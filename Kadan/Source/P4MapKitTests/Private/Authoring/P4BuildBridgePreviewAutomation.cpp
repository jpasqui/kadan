#if P4_MAPKIT_TESTS
#include "P4BuildObjectPreview.h"
#include "P4ExportDriverTestShared.h"
#include "P4NativeConstructionPreview.h"
#include "Components/ChildActorComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Engine/StaticMesh.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4BuildBridgePreviewTest, "P4MapKit.Editor.BuildBridgePreviewCave006",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4BuildBridgePreviewTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    const TCHAR* const Cave = TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave006/Cave006_F02/Cave006_F02_P");
    const FString Root = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_ROOT"));
    if (Root.IsEmpty() || FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_ORIGINAL_CONTAINERS")).IsEmpty())
    {
        AddWarning(TEXT("P4MapKit test not run. BuildBridgePreviewCave006 requires P4_NATIVE_ROOT and ")
                   TEXT("P4_NATIVE_ORIGINAL_CONTAINERS."));
        return true;
    }
    TUniquePtr<FImported> Imported;
    if (!FPackageName::DoesPackageExist(Cave))
    {
        Imported = MakeUnique<FImported>(TEXT("BuildBridgePreviewCave006"));
        FP4ExportModRequest Request;
        FP4ModNames Names;
        if (!TestTrue(TEXT("the test can keep its import cleanup list"), Imported->Ready) ||
            !P4ExportDriverTest::Request(*this, TEXT("native.bridge.test"), TEXT("Native Bridge Test"), Request, Names))
            return false;
        FP4KadanImportSettings Settings;
        Settings.GameFolder = Root / TEXT("host/Saved/P4MapKit/FullNativeCave000/game");
        Settings.GamePaks = Request.GamePaksDirectory;
        Settings.Retoc = Request.Tools.Retoc;
        Settings.Repak = Request.Tools.Repak;
        Settings.AllowGameBackedLevels = true;
        const FP4KadanImportResult Import = P4KadanImportMap(Settings, Cave, true);
        for (const FString& Problem : Import.Problems)
            AddInfo(Problem);
        if (!KeepImport(*this, TEXT("BuildBridgePreviewCave006"), Import))
            return false;
    }
    UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(Cave);
    if (!TestNotNull(TEXT("the cave opens"), World))
        return false;
    AActor* Bridge = nullptr;
    AActor* Pile = nullptr;
    for (ULevel* Level : World->GetLevels())
        if (Level)
            for (AActor* Actor : Level->Actors)
                if (IsValid(Actor))
                {
                    if (Actor->GetFName() == FName(TEXT("GBridgeFlexibleCave_2")))
                        Bridge = Actor;
                    else if (Actor->GetFName() == FName(TEXT("GBridgeStation_2")))
                        Pile = Actor;
                }
    if (!TestTrue(TEXT("Cave006 contains its flexible bridge"), Bridge && P4IsPreviewBuildObject(Bridge)))
        return false;

    const auto FindAI = [&]() -> UActorComponent*
    {
        for (UActorComponent* Part : Bridge->GetComponents())
            if (Part && Part->GetClass()->GetFName() == FName(TEXT("BridgeFlexibleAIComponent")))
                return Part;
        return nullptr;
    };
    UActorComponent* AI = FindAI();
    FIntProperty* Length = AI ? FindFProperty<FIntProperty>(AI->GetClass(), TEXT("NeedColumnNum")) : nullptr;
    if (!TestNotNull(TEXT("the bridge has its column count"), Length))
        return false;
    const int32 Saved = Length->GetPropertyValue_InContainer(AI);
    TestEqual(TEXT("Cave006 asks for seven bridge columns"), Saved, 7);

    const auto FindColumn = [&]() -> UChildActorComponent*
    {
        TInlineComponentArray<UChildActorComponent*> Children(Bridge);
        for (UChildActorComponent* Child : Children)
            if (Child && Child->GetName().StartsWith(TEXT("BP_Bridge_Column")))
                return Child;
        return nullptr;
    };
    const auto TemplateMeshes = [&](UChildActorComponent* Column)
    {
        TArray<UStaticMeshComponent*> Meshes;
        TArray<AActor*> Actors;
        if (Column && Column->GetChildActor())
            Actors.Add(Column->GetChildActor());
        for (int32 Index = 0; Index < Actors.Num(); ++Index)
        {
            TInlineComponentArray<UActorComponent*> Components(Actors[Index]);
            for (UActorComponent* Part : Components)
                if (auto* Child = Cast<UChildActorComponent>(Part))
                {
                    if (Child->GetChildActor())
                        Actors.Add(Child->GetChildActor());
                }
                else if (auto* Mesh = Cast<UStaticMeshComponent>(Part))
                {
                    if (Mesh->IsVisible() && Mesh->GetStaticMesh())
                        Meshes.Add(Mesh);
                }
        }
        return Meshes;
    };
    const auto CheckDeck = [&](int32 Columns)
    {
        UChildActorComponent* Column = FindColumn();
        if (!Column || !Column->GetAttachParent())
            return false;
        const TArray<UStaticMeshComponent*> Added = P4BuildObjectPreviewPieces(Bridge);
        // Six fragments and the finished surface in each column, including the first.
        constexpr int32 MeshesPerColumn = 7;
        if (Columns <= 0 || Added.Num() != Columns * MeshesPerColumn ||
            !Added[MeshesPerColumn - 1]->GetStaticMesh() ||
            Added[MeshesPerColumn - 1]->GetStaticMesh()->GetFName() != FName(TEXT("SM_stg_Bridge_Line")))
            return false;
        const FVector Step = Column->GetAttachParent()->GetRightVector() * 40.f;
        for (int32 Index = 0; Index < Columns; ++Index)
            for (int32 PieceIndex = 0; PieceIndex < MeshesPerColumn; ++PieceIndex)
            {
                const UStaticMeshComponent* Piece = Added[Index * MeshesPerColumn + PieceIndex];
                const UStaticMeshComponent* Source = Added[PieceIndex];
                if (Piece->GetStaticMesh() != Source->GetStaticMesh() || !Piece->IsRegistered() ||
                    !Piece->IsRenderStateCreated() || !Piece->IsVisible() || !Piece->HasAnyFlags(RF_Transient) ||
                    !Piece->GetComponentLocation().Equals(Source->GetComponentLocation() + Step * Index, 0.05f))
                    return false;
            }
        TInlineComponentArray<UChildActorComponent*> Children(Bridge);
        for (UChildActorComponent* Child : Children)
            if (Child && Child->ComponentHasTag(TEXT("BridgeTo")) && Child->GetChildActor())
                return Child->GetChildActor()->GetActorLocation().Equals(
                    Bridge->GetActorLocation() + Bridge->GetActorRightVector() * (Columns * 40.f), 0.05f);
        return false;
    };
    TestTrue(TEXT("the editor opens the cave with the whole seven-column deck"), CheckDeck(Saved));
    FVector AuthoredBridgeTo = FVector::ZeroVector;
    bool bHasBridgeTo = false;
    {
        FP4SuspendNativePreviews Suspended;
        TestEqual(TEXT("a save sees no added bridge pieces"), P4BuildObjectPreviewPieces(Bridge).Num(), 0);
        TestTrue(TEXT("a save still sees the authored column"), TemplateMeshes(FindColumn()).Num() >= 6);
        TInlineComponentArray<UChildActorComponent*> Children(Bridge);
        for (UChildActorComponent* Child : Children)
            if (Child && Child->ComponentHasTag(TEXT("BridgeTo")))
            {
                AuthoredBridgeTo = Child->GetRelativeLocation();
                bHasBridgeTo = true;
            }
    }
    TestTrue(TEXT("the deck returns after suspension"), CheckDeck(Saved));
    if (bHasBridgeTo)
    {
        FP4SuspendNativePreviews SuspendedAgain;
        TInlineComponentArray<UChildActorComponent*> Children(Bridge);
        for (UChildActorComponent* Child : Children)
            if (Child && Child->ComponentHasTag(TEXT("BridgeTo")))
                TestEqual(TEXT("suspending the bridge preview restores BridgeTo RelativeLocation bit-for-bit"),
                    Child->GetRelativeLocation(), AuthoredBridgeTo);
    }

    const auto SetOption = [](UActorComponent* CurrentAI, FIntProperty* Property, int32 Count)
    {
        if (!CurrentAI || !Property)
            return false;
        FEditPropertyChain Chain;
        Chain.AddHead(Property);
        static_cast<UObject*>(CurrentAI)->PreEditChange(Chain);
        Property->SetPropertyValue_InContainer(CurrentAI, Count);
        FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
        FPropertyChangedChainEvent ChainEvent(Chain, Event);
        CurrentAI->PostEditChangeChainProperty(ChainEvent);
        FTicker::GetCoreTicker().Tick(0.f);
        return true;
    };
    const auto SetLength = [&](int32 Count) { return SetOption(FindAI(), Length, Count); };
    TestTrue(TEXT("editing the bridge length redraws nine columns"), SetLength(9) && CheckDeck(9));
    TestTrue(TEXT("zero columns hides the template"), SetLength(0) && TemplateMeshes(FindColumn()).Num() == 0 &&
        !P4BuildObjectPreviewPieces(Bridge).Num());
    TestTrue(TEXT("restoring the length redraws the original deck"), SetLength(Saved) && CheckDeck(Saved));

    if (!TestNotNull(TEXT("the cave has the raw-material pile beside the bridge"), Pile))
        return false;
    const auto PileMesh = [&]() -> UStaticMeshComponent*
    {
        TInlineComponentArray<UStaticMeshComponent*> Meshes(Pile);
        for (UStaticMeshComponent* Mesh : Meshes)
            if (Mesh && Mesh->GetFName() == FName(TEXT("BodyMesh")))
                return Mesh;
        return nullptr;
    };
    const auto ShowsMesh = [&](const TCHAR* Name)
    {
        const UStaticMeshComponent* Body = PileMesh();
        return Body && Body->IsVisible() && Body->GetStaticMesh() && Body->GetStaticMesh()->GetFName() == FName(Name);
    };
    const auto SetPileCount = [&](int32 Count)
    {
        for (UActorComponent* Part : Pile->GetComponents())
            if (Part && Part->GetClass()->GetFName() == FName(TEXT("PieceStationAIComponent")))
                return SetOption(Part, FindFProperty<FIntProperty>(Part->GetClass(), TEXT("PieceNum")), Count);
        return false;
    };
    TestTrue(TEXT("the pile opens with its fifteen-piece mesh"), ShowsMesh(TEXT("SM_stg_ShizaiStation15")));
    {
        FP4SuspendNativePreviews Suspended;
        TestTrue(TEXT("a save sees the blueprint's authored mesh"), ShowsMesh(TEXT("SM_stg_ShizaiStation30")));
    }
    TestTrue(TEXT("editing the pile count draws its four-piece mesh"),
        SetPileCount(4) && ShowsMesh(TEXT("SM_stg_ShizaiStation04")));
    TestTrue(TEXT("an empty pile hides its mesh"), SetPileCount(0) && PileMesh() && !PileMesh()->IsVisible());
    TestTrue(TEXT("restoring the pile count restores the preview"),
        SetPileCount(15) && ShowsMesh(TEXT("SM_stg_ShizaiStation15")));
    return !HasAnyErrors();
}
#endif
