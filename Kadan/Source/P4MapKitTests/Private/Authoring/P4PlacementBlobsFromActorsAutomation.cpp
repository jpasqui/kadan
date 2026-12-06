#if P4_MAPKIT_TESTS
#include "P4ExportDriverTestShared.h"
#include "P4GameNames.h"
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
    // sound triggers, dirt mounds and crystal crabs, demo areas, trampolines, the flexible bridge and the sidecut wall.
    static const TCHAR* const Maps[] = {
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave000/Cave000_F00/Cave000_F00_P"),
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave002/Cave002_F01/Cave002_F01_P"),
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave005/Cave005_F00/Cave005_F00_P"),
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave005/Cave005_F01/Cave005_F01_P"),
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave006/Cave006_F02/Cave006_F02_P"),
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave008/Cave008_F00/Cave008_F00_P"),
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave011/Cave011_F00/Cave011_F00_P"),
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave011/Cave011_F01/Cave011_F01_P"),
        TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave013/Cave013_F02/Cave013_F02_P"),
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
// locations of every component whose name starts with TargetLocation (case-insensitive) in component order.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4TrampolinePlacementExportTest, "P4MapKit.Editor.TrampolinePlacementExport",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4TrampolinePlacementExportTest::RunTest(const FString&)
{
    UClass* GActorClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".GActor"));
    UClass* TrampolineAIClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".TrampolineAIComponent"));
    if (!GActorClass || !TrampolineAIClass)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UPackage* WorldPackage = CreatePackage(*(TEXT("/Game/__P4TrampolineWorld_") + Id));
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, FName(*(TEXT("TrampolineWorld_") + Id)), WorldPackage);
    TArray<UObject*> Trash;
    TArray<UPackage*> Packages{WorldPackage};
    bool bWorldContext = false;
    ON_SCOPE_EXIT
    {
        if (World)
        {
            World->DestroyWorld(false);
            if (bWorldContext && GEngine)
                GEngine->DestroyWorldContext(World);
            World->ClearFlags(RF_Public | RF_Standalone);
            World->MarkPendingKill();
        }
        for (UObject* Obj : Trash)
            if (Obj)
            {
                Obj->ClearFlags(RF_Public | RF_Standalone);
                Obj->MarkPendingKill();
            }
        for (UPackage* Pkg : Packages)
            if (Pkg)
            {
                Pkg->SetDirtyFlag(false);
                Pkg->ClearFlags(RF_Public | RF_Standalone);
                Pkg->MarkPendingKill();
            }
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    };
    if (!TestNotNull(TEXT("Isolated world created"), World))
        return false;
    GEngine->CreateNewWorldContext(EWorldType::Editor).SetCurrentWorld(World);
    bWorldContext = true;

    const auto FloatOf = [](uint32 Bits)
    {
        float V = 0.f;
        FMemory::Memcpy(&V, &Bits, sizeof(V));
        return V;
    };
    const auto VecOf = [&](const P4MapKit::Placement::Value& V)
    { return FVector(FloatOf(V.Words[0]), FloatOf(V.Words[1]), FloatOf(V.Words[2])); };

    const auto CheckCase = [&](const FString& Suffix, const TArray<FName>& TargetNames, const TArray<FVector>& RelLocs) -> bool
    {
        UPackage* BPPackage = CreatePackage(*(TEXT("/Game/__P4TrampolineTest_") + Suffix + TEXT("_") + Id));
        Packages.Add(BPPackage);
        UBlueprint* BP = FKismetEditorUtilities::CreateBlueprint(GActorClass, BPPackage,
            FName(*(TEXT("BP_TrampolineTest_") + Suffix + TEXT("_") + Id)), BPTYPE_Normal, UBlueprint::StaticClass(),
            UBlueprintGeneratedClass::StaticClass());
        Trash.Add(BP);
        if (!TestNotNull(Suffix + TEXT(" Blueprint created"), BP) ||
            !TestNotNull(Suffix + TEXT(" SimpleConstructionScript"), BP->SimpleConstructionScript))
            return false;
        USCS_Node* RootNode = BP->SimpleConstructionScript->CreateNode(USphereComponent::StaticClass(), TEXT("Sphere"));
        for (const FName& Name : TargetNames)
            RootNode->AddChildNode(BP->SimpleConstructionScript->CreateNode(USceneComponent::StaticClass(), Name));
        BP->SimpleConstructionScript->AddNode(RootNode);
        BP->SimpleConstructionScript->AddNode(BP->SimpleConstructionScript->CreateNode(TrampolineAIClass, TEXT("TrampolineAI")));
        FKismetEditorUtilities::CompileBlueprint(BP);
        Trash.Add(BP->GeneratedClass.Get());
        if (!TestNotNull(Suffix + TEXT(" Blueprint compiled"), BP->GeneratedClass.Get()))
            return false;

        const FTransform ActorTransform(FRotator(0.f, 90.f, 0.f).Quaternion(), FVector(-139.f, -275.f, 110.f));
        AActor* Actor = World->SpawnActor<AActor>(BP->GeneratedClass, ActorTransform);
        UActorComponent* AI = Actor ? FindObject<UActorComponent>(Actor, TEXT("TrampolineAI")) : nullptr;
        if (!TestNotNull(Suffix + TEXT(" actor spawned"), Actor) || !TestNotNull(Suffix + TEXT(" TrampolineAI"), AI))
            return false;
        TArray<FVector> ExpectedWorld;
        for (int32 I = 0; I < TargetNames.Num(); ++I)
        {
            USceneComponent* Target = FindObject<USceneComponent>(Actor, *TargetNames[I].ToString());
            if (!TestNotNull(Suffix + TEXT(" target component ") + TargetNames[I].ToString(), Target))
                return false;
            Target->SetRelativeLocation(RelLocs[I]);
        }
        Actor->UpdateComponentTransforms();
        for (const FName& Name : TargetNames)
            ExpectedWorld.Add(FindObject<USceneComponent>(Actor, *Name.ToString())->GetComponentLocation());

        FStructProperty* ParamProp = FindFProperty<FStructProperty>(TrampolineAIClass, TEXT("TrampolineAIParameter"));
        FBoolProperty* HiddenProp = ParamProp ? FindFProperty<FBoolProperty>(ParamProp->Struct, TEXT("bHiddenTsubo")) : nullptr;
        if (!TestNotNull(Suffix + TEXT(" bHiddenTsubo property"), HiddenProp))
            return false;
        HiddenProp->SetPropertyValue_InContainer(ParamProp->ContainerPtrToValuePtr<void>(AI), true);

        FP4PlacementList List;
        ON_SCOPE_EXIT { P4ReleasePlacementList(List); };
        FString Error;
        const bool Built = P4BuildPlacementList(TEXT("test.trampoline.") + Suffix,
            TEXT("/Game/Mods/test_trampoline_") + Suffix + TEXT("_") + Id, WorldPackage->GetName(), {Actor}, List, Error,
            false, FString(), false, true);
        if (!TestTrue(Suffix + TEXT(" placement list built: ") + Error, Built))
            return false;
        TestEqual(Suffix + TEXT(" no notices"), List.Told.Num(), 0);
        if (!TestEqual(Suffix + TEXT(" one row written"), List.Rows.Num(), 1))
            return false;
        const TArray<uint8>* AIStatic = List.Rows[0].Blobs.Find(TEXT("AI.Static"));
        if (!TestNotNull(Suffix + TEXT(" AI.Static written"), AIStatic))
            return false;

        namespace P = P4MapKit::Placement;
        P::Context Context;
        Context.ActorChain = {"GActor", "Actor", "Object"};
        Context.ComponentChain = {"TrampolineAIComponent", "ObjectAIComponent", "CarrotAIComponent", "ActorComponent", "Object"};
        std::vector<uint8> Bytes(AIStatic->GetData(), AIStatic->GetData() + AIStatic->Num());
        P::Blob Decoded;
        std::string DecodeError;
        if (!TestTrue(Suffix + TEXT(" AI.Static decodes cleanly"),
                P::Decode(P::Slot::AIStatic, Context, Bytes, P::RowVersion, Decoded, DecodeError) && Decoded.Exact()))
            return false;
        const P::Value* Hidden = Decoded.Root.Find("TrampolineAIParameter.bHiddenTsubo");
        const P::Value* Run = Decoded.Root.Find("target_locations");
        if (!TestTrue(Suffix + TEXT(" bHiddenTsubo and target_locations present"), Hidden && Run))
            return false;
        TestEqual(Suffix + TEXT(" bHiddenTsubo serialized as 1"), Hidden->Bits, uint64(1));
        if (!TestEqual(Suffix + TEXT(" target_locations count"), int32(Run->Items.size()), ExpectedWorld.Num()))
            return false;
        for (int32 I = 0; I < ExpectedWorld.Num(); ++I)
            TestTrue(FString::Printf(TEXT("%s target_locations[%d] matches world location"), *Suffix, I),
                VecOf(Run->Items[I]).Equals(ExpectedWorld[I], 0.01f));
        return true;
    };

    // Stock two-target shape plus custom one-target and three-target (case-insensitive prefix) Blueprints.
    CheckCase(TEXT("Two"), {TEXT("TargetLocation"), TEXT("TargetLocation2")},
        {FVector(-320.f, 15.f, 108.f), FVector(98.f, 0.f, 105.f)});
    CheckCase(TEXT("One"), {TEXT("TargetLocation")}, {FVector(42.f, -18.f, 75.f)});
    CheckCase(TEXT("Three"), {TEXT("TargetLocation"), TEXT("targetlocation_mid"), TEXT("TargetLocation3")},
        {FVector(-100.f, 0.f, 50.f), FVector(0.f, 80.f, 60.f), FVector(120.f, -20.f, 70.f)});
    return !HasAnyErrors();
}
#endif
