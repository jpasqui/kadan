#if P4_MAPKIT_TESTS
#include "P4ExportDriverTestShared.h"
#include "Components/SphereComponent.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"

// The fields of a placement row that the game's serializers take from an object's components (its sound emitter's
// place, its nav links, its spline's points, its trigger boxes) are what Kadan's fillers take from the imported
// object's components, for every gameplay object of the caves below that has a row in the game's lists.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4PlacementBlobsFromActorsTest, "P4MapKit.Editor.PlacementBlobsFromActors",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4PlacementBlobsFromActorsTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    // Caves chosen so that every class with a filled field has rows in them.
    // Between them they hold rows of every class with a filled field: fences, geysers, conveyors and sprinklers,
    // moving floors, pushed boxes, route splines and narrow spaces, portals and nav mesh triggers, trigger doors,
    // sound triggers, dirt mounds and crystal crabs, demo areas, the flexible bridge and the sidecut wall.
    static const TCHAR* const Maps[] = {
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave000/Cave000_F00/Cave000_F00_P"),
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave002/Cave002_F01/Cave002_F01_P"),
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave005/Cave005_F00/Cave005_F00_P"),
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave005/Cave005_F01/Cave005_F01_P"),
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave006/Cave006_F02/Cave006_F02_P"),
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave008/Cave008_F00/Cave008_F00_P"),
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave011/Cave011_F00/Cave011_F00_P"),
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave011/Cave011_F01/Cave011_F01_P"),
    };
    const FString Root = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_ROOT"));
    if (Root.IsEmpty() || FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_ORIGINAL_CONTAINERS")).IsEmpty())
    {
        AddWarning(TEXT("P4MapKit test not run. PlacementBlobsFromActors was not exercised. Set P4_NATIVE_ROOT and ")
                       TEXT("P4_NATIVE_ORIGINAL_CONTAINERS."));
        return true;
    }
    FP4ExportModRequest Request;
    FP4ModNames Names;
    if (!P4ExportDriverTest::Request(*this, TEXT("native.fill.test"), TEXT("Native Fill Test"), Request, Names))
        return false;
    const FString Game = Root / TEXT("host/Saved/P4MapKit/FullNativeCave000/game");
    TUniquePtr<FImported> Imported;
    TMap<FString, int32> Compared;
    int32 Total = 0;
    for (const TCHAR* Map : Maps)
    {
        if (!FPackageName::DoesPackageExist(Map))
        {
            if (!Imported)
            {
                Imported = MakeUnique<FImported>(TEXT("PlacementBlobsFromActors"));
                if (!TestTrue(TEXT("the test can keep its import cleanup list"), Imported->Ready))
                    return false;
            }
            FP4KadanImportSettings Settings;
            Settings.GameFolder = Game;
            Settings.GamePaks = Request.GamePaksDirectory;
            Settings.Retoc = Request.Tools.Retoc;
            Settings.Repak = Request.Tools.Repak;
            Settings.AllowGameBackedLevels = true;
            const FP4KadanImportResult Import = P4KadanImportMap(Settings, Map, true);
            for (const FString& Problem : Import.Problems)
                AddInfo(TEXT("Not imported. ") + Problem);
            if (!KeepImport(*this, TEXT("PlacementBlobsFromActors"), Import))
                return false;
        }
        UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(Map);
        if (!TestNotNull(FString(TEXT("the map opens: ")) + Map, World))
            return false;
        TArray<FP4GamePlacementRow> Rows;
        FString Error;
        const FString Lists = P4MapPlacementFolder(Game, Map);
        if (!TestTrue(FString(TEXT("the map's placement lists are read: ")) + Error,
                !Lists.IsEmpty() && P4ReadGamePlacementLists(Lists, Rows, Error) && Rows.Num() > 0))
            return false;
        int32 MapCompared = 0;
        for (ULevel* Level : World->GetLevels())
            for (AActor* Actor : Level ? Level->Actors : TArray<AActor*>())
            {
                const FP4GamePlacementRow* Row = Actor && P4IsGameplayActor(Actor) ? P4GamePlacementRowOf(Actor, Rows) : nullptr;
                if (!Row)
                    continue;
                TArray<FString> Differences;
                const int32 Here = P4PlacementFilledFields(Actor, *Row, Differences);
                if (!Here)
                    continue;
                Compared.FindOrAdd(Actor->GetClass()->GetName()) += Here;
                MapCompared += Here;
                for (const FString& Line : Differences)
                    AddError(FString::Printf(TEXT("%s (%s): %s"), *Actor->GetName(), *Actor->GetClass()->GetName(), *Line));
            }
        TestTrue(FString(TEXT("filled fields were compared in ")) + Map, MapCompared > 0);
        Total += MapCompared;
    }
    Compared.KeySort(TLess<FString>());
    for (const auto& Pair : Compared)
        AddInfo(FString::Printf(TEXT("%s: %d filled fields compared"), *Pair.Key, Pair.Value));
    return TestTrue(TEXT("filled fields were compared"), Total > 0);
}

// A trampoline placed in a level writes its TrampolineAIComponent AI.Static blob with bHiddenTsubo and the world
// locations of its TargetLocation and TargetLocation2 SceneComponents.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4TrampolinePlacementExportTest, "P4MapKit.Editor.TrampolinePlacementExport",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4TrampolinePlacementExportTest::RunTest(const FString&)
{
    UClass* GActorClass = FindObject<UClass>(nullptr, TEXT("/Script/Carrot4.GActor"));
    UClass* TrampolineAIClass = FindObject<UClass>(nullptr, TEXT("/Script/Carrot4.TrampolineAIComponent"));
    if (!TestNotNull(TEXT("Carrot4.GActor is loaded"), GActorClass) ||
        !TestNotNull(TEXT("Carrot4.TrampolineAIComponent is loaded"), TrampolineAIClass))
        return false;
    const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UPackage* BPPackage = CreatePackage(*(TEXT("/Game/__P4TrampolineTest_") + Id));
    UBlueprint* BP = FKismetEditorUtilities::CreateBlueprint(
        GActorClass, BPPackage, FName(*(TEXT("BP_TrampolineTest_") + Id)), BPTYPE_Normal, UBlueprint::StaticClass(),
        UBlueprintGeneratedClass::StaticClass());
    if (!TestNotNull(TEXT("Synthetic trampoline Blueprint created"), BP) ||
        !TestNotNull(TEXT("Blueprint has SimpleConstructionScript"), BP->SimpleConstructionScript))
        return false;
    USCS_Node* RootNode = BP->SimpleConstructionScript->CreateNode(USphereComponent::StaticClass(), TEXT("Sphere"));
    USCS_Node* Target1Node = BP->SimpleConstructionScript->CreateNode(USceneComponent::StaticClass(), TEXT("TargetLocation"));
    USCS_Node* Target2Node = BP->SimpleConstructionScript->CreateNode(USceneComponent::StaticClass(), TEXT("TargetLocation2"));
    USCS_Node* AINode = BP->SimpleConstructionScript->CreateNode(TrampolineAIClass, TEXT("TrampolineAI"));
    RootNode->AddChildNode(Target1Node);
    RootNode->AddChildNode(Target2Node);
    BP->SimpleConstructionScript->AddNode(RootNode);
    BP->SimpleConstructionScript->AddNode(AINode);
    FKismetEditorUtilities::CompileBlueprint(BP);
    if (!TestNotNull(TEXT("Synthetic trampoline Blueprint compiled"), BP->GeneratedClass.Get()))
        return false;
    UPackage* WorldPackage = CreatePackage(*(TEXT("/Game/__P4TrampolineWorld_") + Id));
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, FName(*(TEXT("TrampolineWorld_") + Id)), WorldPackage);
    if (!TestNotNull(TEXT("Isolated world created"), World))
        return false;
    GEngine->CreateNewWorldContext(EWorldType::Editor).SetCurrentWorld(World);
    FP4PlacementList List;
    ON_SCOPE_EXIT
    {
        P4ReleasePlacementList(List);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
        WorldPackage->SetDirtyFlag(false);
        BPPackage->SetDirtyFlag(false);
    };
    const FTransform ActorTransform(FRotator(0.f, 90.f, 0.f).Quaternion(), FVector(-139.f, -275.f, 110.f));
    AActor* Actor = World->SpawnActor<AActor>(BP->GeneratedClass, ActorTransform);
    if (!TestNotNull(TEXT("Trampoline actor spawned"), Actor))
        return false;
    USceneComponent* Target1 = FindObject<USceneComponent>(Actor, TEXT("TargetLocation"));
    USceneComponent* Target2 = FindObject<USceneComponent>(Actor, TEXT("TargetLocation2"));
    UActorComponent* AI = FindObject<UActorComponent>(Actor, TEXT("TrampolineAI"));
    if (!TestNotNull(TEXT("TargetLocation component present"), Target1) ||
        !TestNotNull(TEXT("TargetLocation2 component present"), Target2) ||
        !TestNotNull(TEXT("TrampolineAI component present"), AI))
        return false;
    Target1->SetRelativeLocation(FVector(-320.f, 15.f, 108.f));
    Target2->SetRelativeLocation(FVector(98.f, 0.f, 105.f));
    Actor->UpdateComponentTransforms();
    FStructProperty* ParamProp = FindFProperty<FStructProperty>(TrampolineAIClass, TEXT("TrampolineAIParameter"));
    FBoolProperty* HiddenProp = ParamProp ? FindFProperty<FBoolProperty>(ParamProp->Struct, TEXT("bHiddenTsubo")) : nullptr;
    if (!TestNotNull(TEXT("TrampolineAIParameter.bHiddenTsubo exists"), HiddenProp))
        return false;
    HiddenProp->SetPropertyValue_InContainer(ParamProp->ContainerPtrToValuePtr<void>(AI), true);

    FString Error;
    const bool Built = P4BuildPlacementList(TEXT("test.trampoline"), TEXT("/Game/Mods/test_trampoline_") + Id,
        WorldPackage->GetName(), {Actor}, List, Error, false, FString(), false, true);
    if (!TestTrue(TEXT("Placement list built: ") + Error, Built))
        return false;
    TestEqual(TEXT("No unsupported-option notices emitted"), List.Told.Num(), 0);
    if (!TestEqual(TEXT("One placement row written"), List.Rows.Num(), 1))
        return false;
    const TArray<uint8>* AIStatic = List.Rows[0].Blobs.Find(TEXT("AI.Static"));
    if (!TestNotNull(TEXT("AI.Static blob was written for trampoline"), AIStatic))
        return false;
    TestTrue(TEXT("AI.Static blob holds ObjectAI plus 28-byte trampoline tail"), AIStatic->Num() > 28);

    namespace P = P4MapKit::Placement;
    P::Context Context;
    Context.ActorChain = {"GActor", "Actor", "Object"};
    Context.ComponentChain = {"TrampolineAIComponent", "ObjectAIComponent", "CarrotAIComponent", "ActorComponent", "Object"};
    std::vector<uint8> Bytes(AIStatic->GetData(), AIStatic->GetData() + AIStatic->Num());
    P::Blob Decoded;
    std::string DecodeError;
    if (!TestTrue(TEXT("Emitted AI.Static decodes cleanly"),
            P::Decode(P::Slot::AIStatic, Context, Bytes, P::RowVersion, Decoded, DecodeError) && Decoded.Exact()))
        return false;
    const auto FloatOf = [](uint32 Bits)
    {
        float V = 0.f;
        FMemory::Memcpy(&V, &Bits, sizeof(V));
        return V;
    };
    const auto VecOf = [&](const P::Value* V) { return FVector(FloatOf(V->Words[0]), FloatOf(V->Words[1]), FloatOf(V->Words[2])); };
    const P::Value* Hidden = Decoded.Root.Find("TrampolineAIParameter.bHiddenTsubo");
    const P::Value* Loc1 = Decoded.Root.Find("target_location");
    const P::Value* Loc2 = Decoded.Root.Find("target_location_2");
    if (!TestTrue(TEXT("All three trampoline fields present in decoded blob"), Hidden && Loc1 && Loc2))
        return false;
    TestEqual(TEXT("bHiddenTsubo serialized as 1"), Hidden->Bits, uint64(1));
    TestTrue(TEXT("target_location matches TargetLocation world location"),
        VecOf(Loc1).Equals(Target1->GetComponentLocation(), 0.01f));
    TestTrue(TEXT("target_location_2 matches TargetLocation2 world location"),
        VecOf(Loc2).Equals(Target2->GetComponentLocation(), 0.01f));

    FP4GamePlacementRow GameRow;
    GameRow.AssetVersion = P::RowVersion;
    GameRow.GeneratorVersion = P::RowVersion;
    GameRow.Blobs.Add(TEXT("AI.Static"), *AIStatic);
    TArray<FString> Diffs;
    TestEqual(TEXT("P4PlacementFilledFields compares both trampoline targets"), P4PlacementFilledFields(Actor, GameRow, Diffs), 2);
    TestEqual(TEXT("No differences between actor and game row"), Diffs.Num(), 0);
    return !HasAnyErrors();
}
#endif
