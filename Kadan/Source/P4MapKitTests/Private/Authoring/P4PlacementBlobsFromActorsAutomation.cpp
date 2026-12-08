#if P4_MAPKIT_TESTS
#include "P4ExportDriverTestShared.h"
#include "P4BuildObjectPreview.h"
#include "P4GameNames.h"
#include "P4NativeConstructionPreview.h"
#include "AI/Navigation/NavLinkDefinition.h"
#include "Components/ArrowComponent.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/ChildActorComponent.h"
#include "Components/SphereComponent.h"
#include "Components/SplineComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/StaticMesh.h"
#include "NavAreas/NavArea.h"
#include "NavLinkComponent.h"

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

// Exercises the new component fillers added for full placement coverage: nav_link_first_right (Circulator with and
// without links), relative_rotation (MoveAssist), world_transform (OoAshibaKinoko), oo_ashiba_kinoko_head_location
// (skipping tagged UCapsuleComponent), and futakuchi_vacuum_half_height (FutakuchiAdult vs YukiFutakuchiAdult).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4FullCoveragePlacementFillersTest, "P4MapKit.Editor.FullCoveragePlacementFillers",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4FullCoveragePlacementFillersTest::RunTest(const FString&)
{
    namespace P = P4MapKit::Placement;
    UClass* GActorClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".GActor"));
    UClass* CirculatorAI = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".CirculatorAIComponent"));
    UClass* MoveAssistAI = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".MoveAssistAIComponent"));
    UClass* KinokoAI = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".OoAshibaKinokoAIComponent"));
    UClass* FutakuchiAI = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".FutakuchiAdultAIComponent"));
    if (!GActorClass || !CirculatorAI || !MoveAssistAI || !KinokoAI || !FutakuchiAI)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }

    const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UPackage* WorldPackage = CreatePackage(*(TEXT("/Game/__P4FillersWorld_") + Id));
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, FName(*(TEXT("FillersWorld_") + Id)), WorldPackage);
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

    const auto MakeBP = [&](const FString& Suffix, UClass* ParentClass,
                            TFunctionRef<void(USimpleConstructionScript*, USCS_Node*)> Build) -> UClass*
    {
        UPackage* Pkg = CreatePackage(*(TEXT("/Game/__P4FillBP_") + Suffix + TEXT("_") + Id));
        Packages.Add(Pkg);
        UBlueprint* BP = FKismetEditorUtilities::CreateBlueprint(ParentClass, Pkg,
            FName(*(TEXT("BP_Fill_") + Suffix + TEXT("_") + Id)), BPTYPE_Normal, UBlueprint::StaticClass(),
            UBlueprintGeneratedClass::StaticClass());
        Trash.Add(BP);
        if (!BP || !BP->SimpleConstructionScript)
            return nullptr;
        USCS_Node* Root = BP->SimpleConstructionScript->CreateNode(USceneComponent::StaticClass(), TEXT("Root"));
        BP->SimpleConstructionScript->AddNode(Root);
        Build(BP->SimpleConstructionScript, Root);
        FKismetEditorUtilities::CompileBlueprint(BP);
        Trash.Add(BP->GeneratedClass.Get());
        return BP->GeneratedClass.Get();
    };
    const auto FloatOf = [](uint32 Bits)
    {
        float V = 0.f;
        FMemory::Memcpy(&V, &Bits, sizeof(V));
        return V;
    };
    const auto VecOf = [&](const P::Value* V)
    { return FVector(FloatOf(V->Words[0]), FloatOf(V->Words[1]), FloatOf(V->Words[2])); };
    const auto BuildOne = [&](AActor* Actor, const FString& Tag, TArray<uint8>& OutStatic) -> bool
    {
        FP4PlacementList List;
        ON_SCOPE_EXIT { P4ReleasePlacementList(List); };
        FString Error;
        const bool Ok = P4BuildPlacementList(TEXT("test.") + Tag, TEXT("/Game/Mods/test_") + Tag + TEXT("_") + Id,
            WorldPackage->GetName(), {Actor}, List, Error, false, FString(), false, true);
        for (const FString& Note : List.Told)
            AddInfo(Tag + TEXT(" notice: ") + Note);
        if (!TestTrue(Tag + TEXT(" placement list built: ") + Error, Ok) ||
            !TestEqual(Tag + TEXT(" no notices"), List.Told.Num(), 0) ||
            !TestEqual(Tag + TEXT(" one row"), List.Rows.Num(), 1))
            return false;
        const TArray<uint8>* Found = List.Rows[0].Blobs.Find(TEXT("AI.Static"));
        if (!TestNotNull(Tag + TEXT(" wrote AI.Static"), Found))
            return false;
        OutStatic = *Found;
        return true;
    };

    // 1. Circulator: Variant 0 with NavLink[0].Right, Variant 1 when NavLink has 0 links.
    {
        UClass* Class = MakeBP(TEXT("Circ"), GActorClass, [&](USimpleConstructionScript* SCS, USCS_Node* Root)
        {
            Root->AddChildNode(SCS->CreateNode(UNavLinkComponent::StaticClass(), TEXT("NavLink")));
            SCS->AddNode(SCS->CreateNode(CirculatorAI, TEXT("AI")));
        });
        AActor* Actor = Class ? World->SpawnActor<AActor>(Class) : nullptr;
        UNavLinkComponent* NavLink = Actor ? Actor->FindComponentByClass<UNavLinkComponent>() : nullptr;
        UActorComponent* AI = Actor ? Actor->FindComponentByClass(CirculatorAI) : nullptr;
        if (!TestNotNull(TEXT("Circulator spawned"), NavLink) || !TestNotNull(TEXT("Circulator AI"), AI))
            return false;
        NavLink->Links.SetNum(1);
        NavLink->Links[0].Right = FVector(12.f, 345.f, -67.f);
        TArray<uint8> Bytes;
        if (!BuildOne(Actor, TEXT("circ"), Bytes))
            return false;
        P::Context Ctx;
        Ctx.ActorChain = {"GActor", "Actor", "Object"};
        Ctx.ComponentChain = {"CirculatorAIComponent", "ObjectAIComponent", "CarrotAIComponent", "ActorComponent", "Object"};
        Ctx.ComponentClasses = {"NavLinkComponent"};
        P::Blob Decoded;
        std::string Err;
        std::vector<uint8> Raw(Bytes.GetData(), Bytes.GetData() + Bytes.Num());
        if (!TestTrue(TEXT("Circulator AI.Static decodes"),
                P::Decode(P::Slot::AIStatic, Ctx, Raw, P::RowVersion, Decoded, Err) && Decoded.Exact()))
            return false;
        const P::Value* Right = Decoded.Root.Find("NavLinkComponent.Links[0].Right");
        TestTrue(TEXT("Circulator nav_link_right matches Links[0].Right"),
            Right && VecOf(Right).Equals(FVector(12.f, 345.f, -67.f), 0.01f));

        // 0-link fallback selects Variant 1 cleanly.
        NavLink->Links.Reset();
        FStructProperty* CParam = FindFProperty<FStructProperty>(CirculatorAI, TEXT("CirculatorAIParameter"));
        FBoolProperty* LongProp = CParam ? FindFProperty<FBoolProperty>(CParam->Struct, TEXT("bWindLong")) : nullptr;
        if (!TestTrue(TEXT("CirculatorAIParameter.bWindLong exists"), CParam && LongProp))
            return false;
        LongProp->SetPropertyValue_InContainer(CParam->ContainerPtrToValuePtr<void>(AI), true);
        TArray<uint8> EmptyLinkBytes;
        if (!BuildOne(Actor, TEXT("circ0"), EmptyLinkBytes))
            return false;
        std::vector<uint8> Raw0(EmptyLinkBytes.GetData(), EmptyLinkBytes.GetData() + EmptyLinkBytes.Num());
        P::Blob Decoded0;
        TestTrue(TEXT("Circulator 0-link AI.Static decodes as Variant 1"),
            P::Decode(P::Slot::AIStatic, Ctx, Raw0, P::RowVersion, Decoded0, Err) && Decoded0.Exact() &&
                Decoded0.Variant == 1);
    }

    // 2. MoveAssist: relative_rotation from ArrowComponent.
    {
        UClass* Class = MakeBP(TEXT("MoveAssist"), GActorClass, [&](USimpleConstructionScript* SCS, USCS_Node* Root)
        {
            Root->AddChildNode(SCS->CreateNode(UArrowComponent::StaticClass(), TEXT("Arrow")));
            SCS->AddNode(SCS->CreateNode(MoveAssistAI, TEXT("AI")));
        });
        AActor* Actor = Class ? World->SpawnActor<AActor>(Class) : nullptr;
        UArrowComponent* Arrow = Actor ? Actor->FindComponentByClass<UArrowComponent>() : nullptr;
        if (!TestNotNull(TEXT("MoveAssist spawned"), Arrow))
            return false;
        Arrow->SetRelativeRotation(FRotator(15.f, -45.f, 30.f));
        TArray<uint8> Bytes;
        if (!BuildOne(Actor, TEXT("moveassist"), Bytes))
            return false;
        P::Context Ctx;
        Ctx.ActorChain = {"GActor", "Actor", "Object"};
        Ctx.ComponentChain = {"MoveAssistAIComponent", "ObjectAIComponent", "CarrotAIComponent", "ActorComponent", "Object"};
        Ctx.ComponentClasses = {"ArrowComponent"};
        P::Blob Decoded;
        std::string Err;
        std::vector<uint8> Raw(Bytes.GetData(), Bytes.GetData() + Bytes.Num());
        if (!TestTrue(TEXT("MoveAssist AI.Static decodes"),
                P::Decode(P::Slot::AIStatic, Ctx, Raw, P::RowVersion, Decoded, Err) && Decoded.Exact()))
            return false;
        const P::Value* Rot = Decoded.Root.Find("Arrow.RelativeRotation");
        TestTrue(TEXT("MoveAssist arrow_rotation matches ArrowComponent relative rotation"),
            Rot && VecOf(Rot).Equals(FVector(15.f, -45.f, 30.f), 0.01f));
    }

    // 3. OoAshibaKinoko: oo_ashiba_kinoko_head_location (ignoring tagged UCapsuleComponent) + world_transform.
    {
        UClass* Class = MakeBP(TEXT("Kinoko"), GActorClass, [&](USimpleConstructionScript* SCS, USCS_Node* Root)
        {
            USCS_Node* NavBox = SCS->CreateNode(UBoxComponent::StaticClass(), TEXT("NavBox"));
            NavBox->ComponentTemplate->ComponentTags.Add(TEXT("NavBox"));
            USCS_Node* Head = SCS->CreateNode(UBoxComponent::StaticClass(), TEXT("Col_AF_Head"));
            Head->ComponentTemplate->ComponentTags.Add(TEXT("Col_AF_Head"));
            USCS_Node* TaggedCapsule = SCS->CreateNode(UCapsuleComponent::StaticClass(), TEXT("IgnoredCapsule"));
            TaggedCapsule->ComponentTemplate->ComponentTags.Add(TEXT("Col_AF_Head"));
            USCS_Node* BreakMesh = SCS->CreateNode(UStaticMeshComponent::StaticClass(), TEXT("SM_Tsubo_Break"));
            BreakMesh->ComponentTemplate->ComponentTags.Add(TEXT("SMTsuboBreak"));
            Root->AddChildNode(NavBox);
            Root->AddChildNode(Head);
            Root->AddChildNode(TaggedCapsule);
            Root->AddChildNode(BreakMesh);
            SCS->AddNode(SCS->CreateNode(KinokoAI, TEXT("AI")));
        });
        const FTransform At(FRotator::ZeroRotator, FVector(100.f, 200.f, 300.f));
        AActor* Actor = Class ? World->SpawnActor<AActor>(Class, At) : nullptr;
        UActorComponent* AI = Actor ? Actor->FindComponentByClass(KinokoAI) : nullptr;
        UStaticMeshComponent* BreakMesh = Actor ? FindObject<UStaticMeshComponent>(Actor, TEXT("SM_Tsubo_Break")) : nullptr;
        if (!TestNotNull(TEXT("OoAshibaKinoko spawned"), AI) || !TestNotNull(TEXT("SM_Tsubo_Break present"), BreakMesh))
            return false;
        BreakMesh->SetRelativeLocation(FVector(10.f, 20.f, 30.f));
        Actor->UpdateComponentTransforms();
        FStructProperty* ParamProp = FindFProperty<FStructProperty>(KinokoAI, TEXT("OoAshibaKinokoAIParameter"));
        void* Param = ParamProp ? ParamProp->ContainerPtrToValuePtr<void>(AI) : nullptr;
        FFloatProperty* GrowProp = ParamProp ? FindFProperty<FFloatProperty>(ParamProp->Struct, TEXT("GrowHeight")) : nullptr;
        FFloatProperty* OffProp = ParamProp ? FindFProperty<FFloatProperty>(ParamProp->Struct, TEXT("CollisionOffset")) : nullptr;
        if (!TestTrue(TEXT("OoAshibaKinokoAIParameter fields found"), Param && GrowProp && OffProp))
            return false;
        GrowProp->SetPropertyValue_InContainer(Param, 220.f);
        OffProp->SetPropertyValue_InContainer(Param, -15.f);
        TArray<uint8> Bytes;
        if (!BuildOne(Actor, TEXT("kinoko"), Bytes))
            return false;
        P::Context Ctx;
        Ctx.ActorChain = {"GActor", "Actor", "Object"};
        Ctx.ComponentChain = {"OoAshibaKinokoAIComponent", "ObjectAIComponent", "CarrotAIComponent", "ActorComponent", "Object"};
        P::Blob Decoded;
        std::string Err;
        std::vector<uint8> Raw(Bytes.GetData(), Bytes.GetData() + Bytes.Num());
        if (!TestTrue(TEXT("OoAshibaKinoko AI.Static decodes"),
                P::Decode(P::Slot::AIStatic, Ctx, Raw, P::RowVersion, Decoded, Err) && Decoded.Exact()))
            return false;
        const P::Value* P0 = Decoded.Root.Find("primitive_loc_0");
        const P::Value* P1 = Decoded.Root.Find("primitive_loc_1");
        const P::Value* Brk = Decoded.Root.Find("SM_Tsubo_Break.WorldTransform");
        const P::Value* BrkT = Brk ? Brk->Find("Translation") : nullptr;
        TestTrue(TEXT("primitive_loc_0 = (0, 0, GrowHeight + CollisionOffset)"),
            P0 && VecOf(P0).Equals(FVector(0.f, 0.f, 205.f), 0.01f));
        TestTrue(TEXT("primitive_loc_1 = (0, 0, GrowHeight + CollisionOffset)"),
            P1 && VecOf(P1).Equals(FVector(0.f, 0.f, 205.f), 0.01f));
        TestTrue(TEXT("SM_Tsubo_Break.WorldTransform matches world translation"),
            BrkT && VecOf(BrkT).Equals(FVector(110.f, 220.f, 330.f), 0.01f));
    }

    // 4. FutakuchiAdult vs YukiFutakuchiAdult: futakuchi_vacuum_half_height selects Variant 0 vs Variant 1.
    {
        FNameProperty* CIDProp = FindFProperty<FNameProperty>(GActorClass, TEXT("CID"));
        if (!TestNotNull(TEXT("GActor.CID property exists"), CIDProp))
            return false;
        const auto TestFutakuchi = [&](FName CID, int ExpectedVariant, float ExpectedHalfHeight)
        {
            UPackage* Pkg = CreatePackage(*(TEXT("/Game/__P4FillBP_") + CID.ToString() + TEXT("_") + Id));
            Packages.Add(Pkg);
            UBlueprint* BP = FKismetEditorUtilities::CreateBlueprint(GActorClass, Pkg,
                FName(*(TEXT("BP_Fill_") + CID.ToString() + TEXT("_") + Id)), BPTYPE_Normal, UBlueprint::StaticClass(),
                UBlueprintGeneratedClass::StaticClass());
            Trash.Add(BP);
            if (!TestNotNull(CID.ToString() + TEXT(" BP created"), BP) ||
                !TestNotNull(CID.ToString() + TEXT(" SCS"), BP->SimpleConstructionScript))
                return;
            USCS_Node* Root = BP->SimpleConstructionScript->CreateNode(USceneComponent::StaticClass(), TEXT("Root"));
            BP->SimpleConstructionScript->AddNode(Root);
            BP->SimpleConstructionScript->AddNode(BP->SimpleConstructionScript->CreateNode(FutakuchiAI, TEXT("AI")));
            FKismetEditorUtilities::CompileBlueprint(BP);
            UClass* Class = BP->GeneratedClass.Get();
            if (!TestNotNull(CID.ToString() + TEXT(" class built"), Class))
                return;
            CIDProp->SetPropertyValue_InContainer(Class->GetDefaultObject(), CID);
            FKismetEditorUtilities::CompileBlueprint(BP);
            Class = BP->GeneratedClass.Get();
            Trash.Add(Class);
            AActor* Actor = Class ? World->SpawnActor<AActor>(Class) : nullptr;
            UActorComponent* AI = Actor ? Actor->FindComponentByClass(FutakuchiAI) : nullptr;
            if (!TestNotNull(TEXT("Futakuchi AI spawned"), AI))
                return;
            FStructProperty* ParamProp = FindFProperty<FStructProperty>(FutakuchiAI, TEXT("FutakuchiAdultAIParameter"));
            FFloatProperty* VHProp = ParamProp ? FindFProperty<FFloatProperty>(ParamProp->Struct, TEXT("VacuumHalfHeight")) : nullptr;
            FFloatProperty* EscapeProp = ParamProp ? FindFProperty<FFloatProperty>(ParamProp->Struct, TEXT("EscapeSecMin")) : nullptr;
            if (!TestTrue(TEXT("VacuumHalfHeight and EscapeSecMin properties exist"), ParamProp && VHProp && EscapeProp))
                return;
            void* Param = ParamProp->ContainerPtrToValuePtr<void>(AI);
            VHProp->SetPropertyValue_InContainer(Param, ExpectedHalfHeight);
            EscapeProp->SetPropertyValue_InContainer(Param, 4.5f);
            TArray<uint8> Bytes;
            if (!BuildOne(Actor, CID.ToString().ToLower(), Bytes))
                return;
            P::Context Ctx;
            Ctx.ActorChain = {"GActor", "Actor", "Object"};
            Ctx.ComponentChain = {"FutakuchiAdultAIComponent", "TekiAIComponent", "CarrotAIComponent", "ActorComponent", "Object"};
            P::Blob Decoded;
            std::string Err;
            std::vector<uint8> Raw(Bytes.GetData(), Bytes.GetData() + Bytes.Num());
            if (!TestTrue(CID.ToString() + TEXT(" AI.Static decodes"),
                    P::Decode(P::Slot::AIStatic, Ctx, Raw, P::RowVersion, Decoded, Err) && Decoded.Exact()))
                return;
            TestEqual(CID.ToString() + TEXT(" selects expected variant"), Decoded.Variant, ExpectedVariant);
            const P::Value* VH = Decoded.Root.Find("FutakuchiAdultAIParameter.VacuumHalfHeight");
            if (ExpectedVariant == 0)
                TestTrue(TEXT("FutakuchiAdult writes VacuumHalfHeight"),
                    VH && FMath::IsNearlyEqual(FloatOf(uint32(VH->Bits)), ExpectedHalfHeight, 0.01f));
            else
                TestNull(TEXT("YukiFutakuchiAdult omits VacuumHalfHeight"), VH);
        };
        TestFutakuchi(FName(TEXT("FutakuchiAdult")), 0, 135.f);
        TestFutakuchi(FName(TEXT("YukiFutakuchiAdult")), 1, 135.f);
    }

    return !HasAnyErrors();
}

// Exercises the native OnConstruction / UpdateNavLink previews in P4BuildObjectPreview.cpp across String,
// OoAshibaKinoko (including UCapsuleComponent exclusion), XBox, YBox, Zipline, ConveyorNav, WaterBoxNav, MoveFloor,
// Branch, SlopeBoth, and FenceFall, verifying exact link / transform / spline-mesh outputs and clean
// FP4SuspendNativePreviews restoration.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4PlaceableNativeConstructionPreviewsTest,
    "P4MapKit.Editor.PlaceableNativeConstructionPreviews",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4PlaceableNativeConstructionPreviewsTest::RunTest(const FString&)
{
    UClass* GActorClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".GActor"));
    UClass* ProxyClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".CarrotNavLinkProxy"));
    UClass* StringAI = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".StringAIComponent"));
    UClass* KinokoAI = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".OoAshibaKinokoAIComponent"));
    UClass* XBoxClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".XBoxActor"));
    UClass* YBoxClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".YBoxActor"));
    UClass* ZiplineClass = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".ZiplineActor"));
    UClass* WaterBoxNavAI = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".WaterBoxNavAIComponent"));
    UClass* ConveyorNavAI = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".ConveyorNavAIComponent"));
    UClass* MoveFloorAI = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".MoveFloorAIComponent"));
    UClass* BranchAI = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".BranchAIComponent"));
    UClass* SlopeBothAI = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".SlopeBothAIComponent"));
    UClass* FenceFallAI = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".FenceFallAIComponent"));
    if (!GActorClass || !ProxyClass || !StringAI || !KinokoAI || !XBoxClass || !YBoxClass || !ZiplineClass ||
        !WaterBoxNavAI || !ConveyorNavAI || !MoveFloorAI || !BranchAI || !SlopeBothAI || !FenceFallAI)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }

    const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UPackage* WorldPackage = CreatePackage(*(TEXT("/Game/__P4PreviewWorld_") + Id));
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, FName(*(TEXT("PreviewWorld_") + Id)), WorldPackage);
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
    if (!TestNotNull(TEXT("Isolated preview world created"), World))
        return false;
    GEngine->CreateNewWorldContext(EWorldType::Editor).SetCurrentWorld(World);
    bWorldContext = true;

    const auto MakeBP = [&](const FString& Suffix, UClass* ParentClass,
                            TFunctionRef<void(USimpleConstructionScript*, USCS_Node*)> Build) -> UClass*
    {
        UPackage* Pkg = CreatePackage(*(TEXT("/Game/__P4PrevBP_") + Suffix + TEXT("_") + Id));
        Packages.Add(Pkg);
        UBlueprint* BP = FKismetEditorUtilities::CreateBlueprint(ParentClass, Pkg,
            FName(*(TEXT("BP_Prev_") + Suffix + TEXT("_") + Id)), BPTYPE_Normal, UBlueprint::StaticClass(),
            UBlueprintGeneratedClass::StaticClass());
        Trash.Add(BP);
        if (!BP || !BP->SimpleConstructionScript)
            return nullptr;
        USCS_Node* Root = BP->SimpleConstructionScript->CreateNode(USceneComponent::StaticClass(), TEXT("Root"));
        BP->SimpleConstructionScript->AddNode(Root);
        Build(BP->SimpleConstructionScript, Root);
        FKismetEditorUtilities::CompileBlueprint(BP);
        Trash.Add(BP->GeneratedClass.Get());
        return BP->GeneratedClass.Get();
    };
    const auto AddProxyNode = [&](USimpleConstructionScript* SCS, USCS_Node* Root, const TCHAR* Name,
                                  const TCHAR* Tag = nullptr)
    {
        USCS_Node* Node = SCS->CreateNode(UChildActorComponent::StaticClass(), Name);
        auto* Child = Cast<UChildActorComponent>(Node->ComponentTemplate);
        Child->SetChildActorClass(ProxyClass);
        if (Tag)
            Child->ComponentTags.Add(FName(Tag));
        Root->AddChildNode(Node);
    };
    const auto ReadProxyLink = [&](AActor* Actor, const TCHAR* Tag = nullptr) -> const FNavigationLink*
    {
        TInlineComponentArray<UChildActorComponent*> Children(Actor);
        for (UChildActorComponent* Child : Children)
        {
            if (Tag && !Child->ComponentHasTag(FName(Tag)))
                continue;
            AActor* Proxy = Child->GetChildActor();
            if (!Proxy)
                continue;
            FArrayProperty* Field = FindFProperty<FArrayProperty>(Proxy->GetClass(), TEXT("PointLinks"));
            if (!Field)
                continue;
            FScriptArrayHelper Links(Field, Field->ContainerPtrToValuePtr<void>(Proxy));
            if (Links.Num() > 0)
                return reinterpret_cast<const FNavigationLink*>(Links.GetRawPtr(0));
        }
        return nullptr;
    };

    // 1. String: moves NavBoxTo.Z to -FallHeight and sets proxy link BothWays (0,75,-FallHeight) <-> (0,-75,0).
    {
        UClass* Class = MakeBP(TEXT("String"), GActorClass, [&](USimpleConstructionScript* SCS, USCS_Node* Root)
        {
            USCS_Node* Box = SCS->CreateNode(UBoxComponent::StaticClass(), TEXT("NavBoxTo"));
            Box->ComponentTemplate->ComponentTags.Add(TEXT("NavBoxTo"));
            Cast<UBoxComponent>(Box->ComponentTemplate)->SetRelativeLocation(FVector(12.f, -34.f, 50.f));
            Root->AddChildNode(Box);
            AddProxyNode(SCS, Root, TEXT("Proxy"));
            SCS->AddNode(SCS->CreateNode(StringAI, TEXT("AI")));
        });
        AActor* Actor = Class ? World->SpawnActor<AActor>(Class) : nullptr;
        UBoxComponent* Box = Actor ? Actor->FindComponentByClass<UBoxComponent>() : nullptr;
        UActorComponent* AI = Actor ? Actor->FindComponentByClass(StringAI) : nullptr;
        if (!TestNotNull(TEXT("String spawned"), Box) || !TestNotNull(TEXT("String AI"), AI))
            return false;
        FNavigationLink OrigLink;
        {
            FP4SuspendNativePreviews Suspended;
            const FNavigationLink* Raw = ReadProxyLink(Actor);
            if (!TestNotNull(TEXT("String original proxy link"), Raw))
                return false;
            OrigLink = *Raw;
        }
        FStructProperty* ParamProp = FindFProperty<FStructProperty>(StringAI, TEXT("StringAIParameter"));
        FFloatProperty* FallProp = ParamProp ? FindFProperty<FFloatProperty>(ParamProp->Struct, TEXT("FallHeight")) : nullptr;
        if (!TestNotNull(TEXT("String FallHeight property"), FallProp))
            return false;
        FallProp->SetPropertyValue_InContainer(ParamProp->ContainerPtrToValuePtr<void>(AI), 240.f);
        TestTrue(TEXT("String preview applies"), P4ApplyBuildObjectPreview(Actor));
        TestTrue(TEXT("String NavBoxTo moved to (12, -34, -240)"),
            Box->GetRelativeLocation().Equals(FVector(12.f, -34.f, -240.f), 0.01f));
        const FNavigationLink* Link = ReadProxyLink(Actor);
        TestTrue(TEXT("String proxy link set accurately"),
            Link && Link->Left.Equals(FVector(0.f, 75.f, -240.f), 0.01f) &&
                Link->Right.Equals(FVector(0.f, -75.f, 0.f), 0.01f) &&
                Link->Direction == ENavLinkDirection::BothWays && Link->bUseSnapHeight &&
                Link->GetAreaClass() && Link->GetAreaClass()->GetName() == TEXT("NavArea_AvatarAndWorkPikmin"));
        {
            FP4SuspendNativePreviews Suspended;
            TestTrue(TEXT("String NavBoxTo restored on suspend"),
                Box->GetRelativeLocation().Equals(FVector(12.f, -34.f, 50.f), 0.01f));
            const FNavigationLink* Restored = ReadProxyLink(Actor);
            TestTrue(TEXT("String proxy link restored on suspend"),
                Restored && Restored->Left.Equals(OrigLink.Left, 0.01f) && Restored->Right.Equals(OrigLink.Right, 0.01f));
        }
        TestTrue(TEXT("String preview returns after suspend"),
            Box->GetRelativeLocation().Equals(FVector(12.f, -34.f, -240.f), 0.01f));
    }

    // 2. OoAshibaKinoko: moves NavBox & Col_AF_Head to (0, 0, GrowHeight + CollisionOffset), skips UCapsuleComponent.
    {
        UClass* Class = MakeBP(TEXT("KinokoPrev"), GActorClass, [&](USimpleConstructionScript* SCS, USCS_Node* Root)
        {
            USCS_Node* NavBox = SCS->CreateNode(UBoxComponent::StaticClass(), TEXT("NavBox"));
            NavBox->ComponentTemplate->ComponentTags.Add(TEXT("NavBox"));
            USCS_Node* Head = SCS->CreateNode(UBoxComponent::StaticClass(), TEXT("Col_AF_Head"));
            Head->ComponentTemplate->ComponentTags.Add(TEXT("Col_AF_Head"));
            USCS_Node* Cap = SCS->CreateNode(UCapsuleComponent::StaticClass(), TEXT("CapsuleTagged"));
            Cap->ComponentTemplate->ComponentTags.Add(TEXT("Col_AF_Head"));
            Cast<UCapsuleComponent>(Cap->ComponentTemplate)->SetRelativeLocation(FVector(5.f, 6.f, 7.f));
            Root->AddChildNode(NavBox);
            Root->AddChildNode(Head);
            Root->AddChildNode(Cap);
            SCS->AddNode(SCS->CreateNode(KinokoAI, TEXT("AI")));
        });
        AActor* Actor = Class ? World->SpawnActor<AActor>(Class) : nullptr;
        UBoxComponent* NavBox = Actor ? FindObject<UBoxComponent>(Actor, TEXT("NavBox")) : nullptr;
        UBoxComponent* Head = Actor ? FindObject<UBoxComponent>(Actor, TEXT("Col_AF_Head")) : nullptr;
        UCapsuleComponent* Cap = Actor ? FindObject<UCapsuleComponent>(Actor, TEXT("CapsuleTagged")) : nullptr;
        UActorComponent* AI = Actor ? Actor->FindComponentByClass(KinokoAI) : nullptr;
        if (!TestNotNull(TEXT("Kinoko preview actor"), NavBox) || !TestNotNull(TEXT("Kinoko head"), Head) ||
            !TestNotNull(TEXT("Kinoko capsule"), Cap) || !TestNotNull(TEXT("Kinoko AI"), AI))
            return false;
        FStructProperty* ParamProp = FindFProperty<FStructProperty>(KinokoAI, TEXT("OoAshibaKinokoAIParameter"));
        FFloatProperty* GrowProp = ParamProp ? FindFProperty<FFloatProperty>(ParamProp->Struct, TEXT("GrowHeight")) : nullptr;
        FFloatProperty* OffProp = ParamProp ? FindFProperty<FFloatProperty>(ParamProp->Struct, TEXT("CollisionOffset")) : nullptr;
        if (!TestTrue(TEXT("Kinoko properties exist"), ParamProp && GrowProp && OffProp))
            return false;
        void* Param = ParamProp->ContainerPtrToValuePtr<void>(AI);
        GrowProp->SetPropertyValue_InContainer(Param, 180.f);
        OffProp->SetPropertyValue_InContainer(Param, -10.f);
        TestTrue(TEXT("OoAshibaKinoko preview applies"), P4ApplyBuildObjectPreview(Actor));
        TestTrue(TEXT("NavBox moved to (0, 0, 170)"), NavBox->GetRelativeLocation().Equals(FVector(0.f, 0.f, 170.f), 0.01f));
        TestTrue(TEXT("Col_AF_Head moved to (0, 0, 170)"), Head->GetRelativeLocation().Equals(FVector(0.f, 0.f, 170.f), 0.01f));
        TestTrue(TEXT("Tagged UCapsuleComponent is untouched"), Cap->GetRelativeLocation().Equals(FVector(5.f, 6.f, 7.f), 0.01f));
        {
            FP4SuspendNativePreviews Suspended;
            TestTrue(TEXT("NavBox restored to origin"), NavBox->GetRelativeLocation().Equals(FVector::ZeroVector, 0.01f));
        }
    }

    // 3. XBoxActor: moves NavCollision StaticMeshComponent to Spline key 1.0 world position.
    {
        UClass* Class = MakeBP(TEXT("XBoxPrev"), XBoxClass, [&](USimpleConstructionScript* SCS, USCS_Node* Root)
        {
            Root->AddChildNode(SCS->CreateNode(USplineComponent::StaticClass(), TEXT("Spline")));
            USCS_Node* Col = SCS->CreateNode(UStaticMeshComponent::StaticClass(), TEXT("NavCollision"));
            Col->ComponentTemplate->ComponentTags.Add(TEXT("NavCollision"));
            Root->AddChildNode(Col);
        });
        AActor* Actor = Class ? World->SpawnActor<AActor>(Class, FTransform(FVector(50.f, 60.f, 70.f))) : nullptr;
        USplineComponent* Spline = Actor ? Actor->FindComponentByClass<USplineComponent>() : nullptr;
        UStaticMeshComponent* Col = Actor ? Actor->FindComponentByClass<UStaticMeshComponent>() : nullptr;
        if (!TestNotNull(TEXT("XBox spawned"), Spline) || !TestNotNull(TEXT("XBox NavCollision"), Col))
            return false;
        Spline->ClearSplinePoints(false);
        Spline->AddSplinePoint(FVector(0.f, 0.f, 0.f), ESplineCoordinateSpace::Local, false);
        Spline->AddSplinePoint(FVector(250.f, 0.f, 10.f), ESplineCoordinateSpace::Local, true);
        TestTrue(TEXT("XBox preview applies"), P4ApplyBuildObjectPreview(Actor));
        TestTrue(TEXT("XBox NavCollision moved to Spline point 1 world location"),
            Col->GetComponentLocation().Equals(FVector(300.f, 60.f, 80.f), 0.05f));
        {
            FP4SuspendNativePreviews Suspended;
            TestTrue(TEXT("XBox NavCollision restored"), Col->GetRelativeLocation().Equals(FVector::ZeroVector, 0.01f));
        }
    }

    // 4. ZiplineActor: spawns transient USplineMeshComponents and updates CarrotNavLinkProxy with +RelZ + 30.
    {
        UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
        UClass* Class = MakeBP(TEXT("ZiplinePrev"), ZiplineClass, [&](USimpleConstructionScript* SCS, USCS_Node* Root)
        {
            Root->AddChildNode(SCS->CreateNode(USplineComponent::StaticClass(), TEXT("Spline")));
            USCS_Node* Mesh = SCS->CreateNode(USplineMeshComponent::StaticClass(), TEXT("TemplateSplineMesh"));
            Cast<USplineMeshComponent>(Mesh->ComponentTemplate)->SetStaticMesh(Cube);
            Root->AddChildNode(Mesh);
            AddProxyNode(SCS, Root, TEXT("Proxy"));
        });
        AActor* Actor = Class ? World->SpawnActor<AActor>(Class) : nullptr;
        USplineComponent* Spline = Actor ? Actor->FindComponentByClass<USplineComponent>() : nullptr;
        if (!TestNotNull(TEXT("Zipline spawned"), Spline))
            return false;
        Spline->SetRelativeLocation(FVector(0.f, 0.f, 20.f));
        Spline->ClearSplinePoints(false);
        Spline->AddSplinePoint(FVector(0.f, 0.f, 0.f), ESplineCoordinateSpace::Local, false);
        Spline->AddSplinePoint(FVector(200.f, 0.f, 40.f), ESplineCoordinateSpace::Local, false);
        Spline->AddSplinePoint(FVector(500.f, 10.f, 80.f), ESplineCoordinateSpace::Local, true);
        TestTrue(TEXT("Zipline preview applies"), P4ApplyBuildObjectPreview(Actor));
        TestEqual(TEXT("Zipline spawned two transient spline mesh segments"), P4BuildObjectPreviewPieces(Actor).Num(), 2);
        const FNavigationLink* Link = ReadProxyLink(Actor);
        TestTrue(TEXT("Zipline proxy link ends at last point + RelZ + 30"),
            Link && Link->Left.Equals(FVector::ZeroVector, 0.01f) &&
                Link->Right.Equals(FVector(500.f, 10.f, 130.f), 0.05f) &&
                Link->GetAreaClass() && Link->GetAreaClass()->GetName() == TEXT("NavArea_AvatarAndWorkPikmin"));
        {
            FP4SuspendNativePreviews Suspended;
            TestEqual(TEXT("Zipline spline mesh pieces cleared on suspend"), P4BuildObjectPreviewPieces(Actor).Num(), 0);
        }
        TestEqual(TEXT("Zipline spline mesh pieces restored after suspend"), P4BuildObjectPreviewPieces(Actor).Num(), 2);
    }

    // 5. ConveyorNav, WaterBoxNav, MoveFloor, YBox, Branch, SlopeBoth, FenceFall proxy link previews.
    {
        UClass* ConvClass = MakeBP(TEXT("ConvPrev"), GActorClass, [&](USimpleConstructionScript* SCS, USCS_Node* Root)
        {
            USCS_Node* LA = SCS->CreateNode(UNavLinkComponent::StaticClass(), TEXT("NavLinkA"));
            LA->ComponentTemplate->ComponentTags.Add(TEXT("NavLinkA"));
            USCS_Node* LB = SCS->CreateNode(UNavLinkComponent::StaticClass(), TEXT("NavLinkB"));
            LB->ComponentTemplate->ComponentTags.Add(TEXT("NavLinkB"));
            Root->AddChildNode(LA);
            Root->AddChildNode(LB);
            AddProxyNode(SCS, Root, TEXT("ProxyA"), TEXT("NavLinkProxyA"));
            AddProxyNode(SCS, Root, TEXT("ProxyB"), TEXT("NavLinkProxyB"));
            SCS->AddNode(SCS->CreateNode(ConveyorNavAI, TEXT("AI")));
        });
        AActor* Conv = ConvClass ? World->SpawnActor<AActor>(ConvClass) : nullptr;
        UNavLinkComponent* LA = Conv ? FindObject<UNavLinkComponent>(Conv, TEXT("NavLinkA")) : nullptr;
        UNavLinkComponent* LB = Conv ? FindObject<UNavLinkComponent>(Conv, TEXT("NavLinkB")) : nullptr;
        if (!TestNotNull(TEXT("ConveyorNav spawned"), LA) || !TestNotNull(TEXT("ConveyorNav B"), LB))
            return false;
        LA->Links.SetNum(1);
        LA->Links[0].Left = FVector(1.f, 2.f, 3.f);
        LA->Links[0].Right = FVector(4.f, 5.f, 6.f);
        LB->Links.SetNum(1);
        LB->Links[0].Left = FVector(7.f, 8.f, 9.f);
        LB->Links[0].Right = FVector(10.f, 11.f, 12.f);
        TestTrue(TEXT("ConveyorNav preview applies"), P4ApplyBuildObjectPreview(Conv));
        const FNavigationLink* PA = ReadProxyLink(Conv, TEXT("NavLinkProxyA"));
        const FNavigationLink* PB = ReadProxyLink(Conv, TEXT("NavLinkProxyB"));
        TestTrue(TEXT("ConveyorNav ProxyA copied NavLinkA"),
            PA && PA->Left.Equals(FVector(1.f, 2.f, 3.f), 0.01f) && PA->Right.Equals(FVector(4.f, 5.f, 6.f), 0.01f) &&
                PA->GetAreaClass() && PA->GetAreaClass()->GetName() == TEXT("NavArea_DefaultLowCost"));
        TestTrue(TEXT("ConveyorNav ProxyB copied NavLinkB"),
            PB && PB->Left.Equals(FVector(7.f, 8.f, 9.f), 0.01f) && PB->Right.Equals(FVector(10.f, 11.f, 12.f), 0.01f));

        UClass* WaterClass = MakeBP(TEXT("WaterNavPrev"), GActorClass, [&](USimpleConstructionScript* SCS, USCS_Node* Root)
        {
            AddProxyNode(SCS, Root, TEXT("Proxy"));
            SCS->AddNode(SCS->CreateNode(WaterBoxNavAI, TEXT("AI")));
        });
        AActor* Water = WaterClass ? World->SpawnActor<AActor>(WaterClass) : nullptr;
        UActorComponent* WAI = Water ? Water->FindComponentByClass(WaterBoxNavAI) : nullptr;
        FStructProperty* WOff = FindFProperty<FStructProperty>(WaterBoxNavAI, TEXT("RightOffset"));
        FBoolProperty* WHappy = FindFProperty<FBoolProperty>(WaterBoxNavAI, TEXT("bUseHappyOnly"));
        if (!TestTrue(TEXT("WaterBoxNav spawned with properties"), WAI && WOff && WHappy))
            return false;
        *WOff->ContainerPtrToValuePtr<FVector>(WAI) = FVector(0.f, 150.f, -20.f);
        WHappy->SetPropertyValue_InContainer(WAI, true);
        TestTrue(TEXT("WaterBoxNav preview applies"), P4ApplyBuildObjectPreview(Water));
        const FNavigationLink* WL = ReadProxyLink(Water);
        TestTrue(TEXT("WaterBoxNav happy link applied"),
            WL && WL->Right.Equals(FVector(0.f, 150.f, -20.f), 0.01f) && WL->GetAreaClass() &&
                WL->GetAreaClass()->GetName() == TEXT("NavArea_Happy"));

        UClass* YClass = MakeBP(TEXT("YBoxPrev"), YBoxClass, [&](USimpleConstructionScript* SCS, USCS_Node* Root)
        {
            Root->AddChildNode(SCS->CreateNode(UNavLinkComponent::StaticClass(), TEXT("NavLink")));
            AddProxyNode(SCS, Root, TEXT("Proxy"));
        });
        AActor* YBox = YClass ? World->SpawnActor<AActor>(YClass) : nullptr;
        UNavLinkComponent* YNL = YBox ? YBox->FindComponentByClass<UNavLinkComponent>() : nullptr;
        if (!TestNotNull(TEXT("YBox spawned"), YNL))
            return false;
        YNL->Links.SetNum(1);
        YNL->Links[0].Left = FVector(-40.f, 0.f, 0.f);
        YNL->Links[0].Right = FVector(40.f, 0.f, 0.f);
        TestTrue(TEXT("YBox preview applies"), P4ApplyBuildObjectPreview(YBox));
        const FNavigationLink* YL = ReadProxyLink(YBox);
        TestTrue(TEXT("YBox proxy link copied with NavArea_Off"),
            YL && YL->Left.Equals(FVector(-40.f, 0.f, 0.f), 0.01f) &&
                YL->Right.Equals(FVector(40.f, 0.f, 0.f), 0.01f) && YL->GetAreaClass() &&
                YL->GetAreaClass()->GetName() == TEXT("NavArea_Off"));

        UClass* BranchClass = MakeBP(TEXT("BranchPrev"), GActorClass, [&](USimpleConstructionScript* SCS, USCS_Node* Root)
        {
            AddProxyNode(SCS, Root, TEXT("Proxy"));
            SCS->AddNode(SCS->CreateNode(BranchAI, TEXT("AI")));
        });
        AActor* Branch = BranchClass ? World->SpawnActor<AActor>(BranchClass) : nullptr;
        UActorComponent* BAI = Branch ? Branch->FindComponentByClass(BranchAI) : nullptr;
        FStructProperty* BParam = FindFProperty<FStructProperty>(BranchAI, TEXT("BranchAIParameter"));
        FStructProperty* BOff = BParam ? FindFProperty<FStructProperty>(BParam->Struct, TEXT("NavLinkRightOffset")) : nullptr;
        if (!TestTrue(TEXT("Branch spawned with properties"), BAI && BParam && BOff))
            return false;
        *BOff->ContainerPtrToValuePtr<FVector>(BParam->ContainerPtrToValuePtr<void>(BAI)) = FVector(5.f, 180.f, 90.f);
        TestTrue(TEXT("Branch preview applies"), P4ApplyBuildObjectPreview(Branch));
        const FNavigationLink* BL = ReadProxyLink(Branch);
        TestTrue(TEXT("Branch proxy link uses NavArea_WorkPikminOnly"),
            BL && BL->Right.Equals(FVector(5.f, 180.f, 90.f), 0.01f) && BL->GetAreaClass() &&
                BL->GetAreaClass()->GetName() == TEXT("NavArea_WorkPikminOnly"));

        UClass* SlopeClass = MakeBP(TEXT("SlopePrev"), GActorClass, [&](USimpleConstructionScript* SCS, USCS_Node* Root)
        {
            AddProxyNode(SCS, Root, TEXT("Proxy"));
            SCS->AddNode(SCS->CreateNode(SlopeBothAI, TEXT("AI")));
        });
        AActor* Slope = SlopeClass ? World->SpawnActor<AActor>(SlopeClass) : nullptr;
        UActorComponent* SAI = Slope ? Slope->FindComponentByClass(SlopeBothAI) : nullptr;
        FStructProperty* SOff = FindFProperty<FStructProperty>(SlopeBothAI, TEXT("NavLinkOffset"));
        if (!TestTrue(TEXT("SlopeBoth spawned with properties"), SAI && SOff))
            return false;
        *SOff->ContainerPtrToValuePtr<FVector>(SAI) = FVector(77.f, 160.f, 55.f);
        TestTrue(TEXT("SlopeBoth preview applies"), P4ApplyBuildObjectPreview(Slope));
        const FNavigationLink* SL = ReadProxyLink(Slope);
        TestTrue(TEXT("SlopeBoth zeros X and uses NavArea_Work"),
            SL && SL->Right.Equals(FVector(0.f, 160.f, 55.f), 0.01f) && SL->GetAreaClass() &&
                SL->GetAreaClass()->GetName() == TEXT("NavArea_Work"));

        UClass* MFClass = MakeBP(TEXT("MFPrev"), GActorClass, [&](USimpleConstructionScript* SCS, USCS_Node* Root)
        {
            Root->AddChildNode(SCS->CreateNode(UNavLinkComponent::StaticClass(), TEXT("NavLink")));
            AddProxyNode(SCS, Root, TEXT("Proxy"));
            SCS->AddNode(SCS->CreateNode(MoveFloorAI, TEXT("AI")));
        });
        AActor* MF = MFClass ? World->SpawnActor<AActor>(MFClass) : nullptr;
        UActorComponent* MAI = MF ? MF->FindComponentByClass(MoveFloorAI) : nullptr;
        UNavLinkComponent* MNL = MF ? MF->FindComponentByClass<UNavLinkComponent>() : nullptr;
        FStructProperty* MParam = FindFProperty<FStructProperty>(MoveFloorAI, TEXT("MoveFloorAIParameter"));
        FBoolProperty* CanMove = MParam ? FindFProperty<FBoolProperty>(MParam->Struct, TEXT("bCanMove")) : nullptr;
        if (!TestTrue(TEXT("MoveFloor spawned with properties"), MAI && MNL && MParam && CanMove))
            return false;
        MNL->Links.SetNum(1);
        MNL->Links[0].Left = FVector(10.f, 0.f, 0.f);
        MNL->Links[0].Right = FVector(90.f, 0.f, 0.f);
        CanMove->SetPropertyValue_InContainer(MParam->ContainerPtrToValuePtr<void>(MAI), true);
        TestFalse(TEXT("MoveFloor skips preview when bCanMove is true"), P4ApplyBuildObjectPreview(MF));
        CanMove->SetPropertyValue_InContainer(MParam->ContainerPtrToValuePtr<void>(MAI), false);
        TestTrue(TEXT("MoveFloor applies preview when bCanMove is false"), P4ApplyBuildObjectPreview(MF));
        const FNavigationLink* ML = ReadProxyLink(MF);
        TestTrue(TEXT("MoveFloor proxy link copied with NavArea_DefaultLowCost"),
            ML && ML->Right.Equals(FVector(90.f, 0.f, 0.f), 0.01f) && ML->GetAreaClass() &&
                ML->GetAreaClass()->GetName() == TEXT("NavArea_DefaultLowCost"));

        UClass* FFClass = MakeBP(TEXT("FFPrev"), GActorClass, [&](USimpleConstructionScript* SCS, USCS_Node* Root)
        {
            Root->AddChildNode(SCS->CreateNode(UNavLinkComponent::StaticClass(), TEXT("NavLink")));
            AddProxyNode(SCS, Root, TEXT("Proxy"));
            SCS->AddNode(SCS->CreateNode(FenceFallAI, TEXT("AI")));
        });
        AActor* FF = FFClass ? World->SpawnActor<AActor>(FFClass) : nullptr;
        UNavLinkComponent* FNL = FF ? FF->FindComponentByClass<UNavLinkComponent>() : nullptr;
        if (!TestNotNull(TEXT("FenceFall spawned"), FNL))
            return false;
        FNL->Links.SetNum(1);
        FNL->Links[0].Left = FVector(-25.f, 0.f, 0.f);
        FNL->Links[0].Right = FVector(25.f, 0.f, 0.f);
        FNL->Links[0].Direction = ENavLinkDirection::BothWays;
        FNL->Links[0].bUseSnapHeight = false;
        TestTrue(TEXT("FenceFall preview applies"), P4ApplyBuildObjectPreview(FF));
        const FNavigationLink* FL = ReadProxyLink(FF);
        TestTrue(TEXT("FenceFall preserves Direction and bUseSnapHeight with NavArea_AvatarAndWorkPikmin"),
            FL && FL->Direction == ENavLinkDirection::BothWays && !FL->bUseSnapHeight && FL->GetAreaClass() &&
                FL->GetAreaClass()->GetName() == TEXT("NavArea_AvatarAndWorkPikmin"));
    }

    return !HasAnyErrors();
}
#endif
