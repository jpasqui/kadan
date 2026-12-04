#if P4_MAPKIT_TESTS
#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "EditorLevelUtils.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "P4GameNames.h"
#include "P4PlacementExport.h"
#include "PackageTools.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

// Named, so a unity build that joins this file to others cannot mix these up with theirs.
namespace P4ClosedLevelTest
{
// Where each scene component of an actor stands, by "Actor.Component".
void Record(const AActor* Actor, TMap<FString, FTransform>& Out)
{
    for (const UActorComponent* Part : Actor->GetComponents())
        if (const USceneComponent* Scene = Cast<USceneComponent>(Part))
            Out.Add(Actor->GetName() + TEXT(".") + Scene->GetName(), Scene->GetComponentTransform());
}

bool Near(const FTransform& A, const FTransform& B)
{
    return A.GetLocation().Equals(B.GetLocation(), 0.1f) && A.GetRotation().AngularDistance(B.GetRotation()) < 1e-3f &&
        A.GetScale3D().Equals(B.GetScale3D(), 1e-3f);
}

FString Said(const FTransform& T)
{
    return FString::Printf(TEXT("at %s turned %s scaled %s"), *T.GetLocation().ToString(), *T.Rotator().ToString(),
        *T.GetScale3D().ToString());
}

FString ObjectPath(const FString& Package)
{
    return Package + TEXT(".") + FPackageName::GetShortName(Package);
}
} // namespace P4ClosedLevelTest

// A placed gameplay object's row stands where the object stands in its map, whether export reads its level with the
// map open in the editor or loads it itself. UE 4.26 works out a component's world transform only when it registers
// it. The editor registers no component of a sublevel it hides, and it registers those of a level loaded without its
// map in a world of the level's own, without the map's streaming transform. Each row, and each part the rows' fills
// read, is checked against where the editor puts it once the level is shown.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ClosedLevelPlacementsTest, "P4MapKit.Export.ClosedLevelPlacements",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ClosedLevelPlacementsTest::RunTest(const FString&)
{
    using namespace P4ClosedLevelTest;
    UClass* GActor = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".GActor"));
    if (!GActor || !GEditor)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    const FString Run = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower().Left(8);
    const FString Root = TEXT("/Game/P4ClosedLevelTest_") + Run;
    const FString ClassPackage = Root + TEXT("/GClosedPlace");
    const FString MapPackage = Root + TEXT("/Maps/Closed_P"), SubPackage = Root + TEXT("/Maps/Closed_Objects"),
                  HiddenPackage = Root + TEXT("/Maps/Closed_Hidden");
    const TArray<FString> Levels{MapPackage, SubPackage, HiddenPackage};
    for (const FString& Package : TArray<FString>{ClassPackage, MapPackage, SubPackage, HiddenPackage})
        if (FPackageName::DoesPackageExist(Package) || FindPackage(nullptr, *Package))
        {
            AddError(TEXT("The test's package is there already: ") + Package);
            return false;
        }
    const auto WorldOf = [](const FString& Package) { return FindObject<UWorld>(nullptr, *ObjectPath(Package)); };
    // Takes packages out of memory, so the next load reads them from disk: the editor's unload, and for one it keeps,
    // a move off its path.
    const auto Unload = [&](const TArray<FString>& Packages)
    {
        TArray<UPackage*> Found;
        for (const FString& Name : Packages)
            if (UPackage* Package = FindPackage(nullptr, *Name))
            {
                Package->SetDirtyFlag(false);
                Found.Add(Package);
            }
        if (!Found.Num())
            return;
        FText Why;
        UPackageTools::UnloadPackages(Found, Why);
        for (const FString& Name : Packages)
            if (UPackage* Package = FindPackage(nullptr, *Name))
            {
                AddInfo(TEXT("Unreal kept ") + Name + TEXT(" in memory; it is moved off its path."));
                ResetLoaders(Package);
                TArray<UObject*> Inside;
                GetObjectsWithOuter(Package, Inside, true);
                for (UObject* Object : Inside)
                    Object->ClearFlags(RF_Public | RF_Standalone);
                Package->Rename(*(TEXT("/Temp/P4ClosedLevel_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)),
                    nullptr, REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional | REN_ForceNoResetLoaders);
                Package->SetDirtyFlag(false);
                Package->MarkPendingKill();
            }
    };
    TArray<FString> Files;
    ON_SCOPE_EXIT
    {
        const UWorld* Editing = GEditor->GetEditorWorldContext().World();
        if (Editing && Editing->GetOutermost()->GetName() == MapPackage)
            UEditorLoadingAndSavingUtils::NewBlankMap(false);
        Unload(Levels);
        Unload({ClassPackage});
        for (const FString& File : Files)
            IFileManager::Get().Delete(*File, false, true, true);
        IFileManager::Get().DeleteDirectory(*FPackageName::LongPackageNameToFilename(Root), false, true);
    };
    const auto Save = [&](UPackage* Package, UObject* Asset, const FString& Extension)
    {
        const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), Extension);
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
        Files.Add(File);
        const bool Saved =
            UPackage::SavePackage(Package, Asset, RF_Standalone, *File, GError, nullptr, false, true, SAVE_NoError);
        Package->SetDirtyFlag(false);
        return Saved;
    };

    // A gameplay class with a root and a part away from it, as the parts a row's fills read.
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(GActor, CreatePackage(*ClassPackage),
        TEXT("GClosedPlace"), BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    USimpleConstructionScript* Script = Blueprint ? Blueprint->SimpleConstructionScript : nullptr;
    if (!TestNotNull(TEXT("A gameplay Blueprint of the test's own is made"), Script))
        return false;
    USCS_Node* Base = Script->CreateNode(USceneComponent::StaticClass(), TEXT("Base"));
    Script->AddNode(Base);
    USCS_Node* Part = Script->CreateNode(USceneComponent::StaticClass(), TEXT("Part"));
    Base->AddChildNode(Part);
    USceneComponent* PartTemplate = CastChecked<USceneComponent>(Part->ComponentTemplate);
    PartTemplate->SetRelativeLocation_Direct(FVector(30.f, 0.f, 20.f));
    PartTemplate->SetRelativeRotation_Direct(FRotator(0.f, 20.f, 0.f));
    FKismetEditorUtilities::CompileBlueprint(Blueprint);
    UClass* Class = Blueprint->GeneratedClass;
    if (!TestNotNull(TEXT("The Blueprint compiles"), Class) ||
        !TestTrue(TEXT("The Blueprint is saved"), Save(Blueprint->GetOutermost(), Blueprint,
                                                      FPackageName::GetAssetPackageExtension())))
        return false;

    // The map streams one sublevel, shown, and another, hidden in the editor, each turned and moved in the map.
    const FTransform SubAt(FRotator(0.f, 90.f, 0.f), FVector(5000.f, 0.f, 0.f));
    const FTransform HiddenAt(FRotator(0.f, -45.f, 0.f), FVector(0.f, -3000.f, 100.f));
    const FTransform LocalA(FRotator(0.f, 30.f, 0.f), FVector(1200.f, -340.f, 56.f));
    const FTransform LocalB(FRotator(0.f, -60.f, 0.f), FVector(-800.f, 600.f, 12.f));
    const FTransform LocalH(FRotator(0.f, 10.f, 0.f), FVector(400.f, 250.f, 30.f), FVector(1.5f));
    {
        TArray<UWorld*> Made;
        ON_SCOPE_EXIT
        {
            for (UWorld* World : Made)
                World->DestroyWorld(false);
        };
        for (const FString& Package : Levels)
        {
            UWorld* World = UWorld::CreateWorld(
                EWorldType::Editor, false, *FPackageName::GetShortName(Package), CreatePackage(*Package), false);
            if (!TestNotNull(TEXT("A level of the test's own is made: ") + Package, World))
                return false;
            World->SetFlags(RF_Public | RF_Standalone);
            Made.Add(World);
        }
        const auto Place = [&](UWorld* World, const TCHAR* Name, const FTransform& At)
        {
            FActorSpawnParameters Spawn;
            Spawn.Name = Name;
            Spawn.OverrideLevel = World->PersistentLevel;
            AActor* Actor = World->SpawnActor<AActor>(Class, At, Spawn);
            // A Blueprint's root takes its template's scale on spawn, not the transform's.
            if (Actor)
                Actor->SetActorScale3D(At.GetScale3D());
            return Actor != nullptr;
        };
        const auto Stream = [&](const FString& Package, const FTransform& At, bool Shown)
        {
            ULevelStreamingAlwaysLoaded* Streaming = NewObject<ULevelStreamingAlwaysLoaded>(Made[0], NAME_None, RF_Transactional);
            Streaming->SetWorldAssetByPackageName(FName(*Package));
            Streaming->LevelTransform = At;
            Streaming->SetShouldBeVisibleInEditor(Shown);
            Made[0]->AddStreamingLevel(Streaming);
        };
        Stream(SubPackage, SubAt, true);
        Stream(HiddenPackage, HiddenAt, false);
        if (!TestTrue(TEXT("The objects are placed"), Place(Made[0], TEXT("ClosedB"), LocalB) &&
                                                          Place(Made[1], TEXT("ClosedA"), LocalA) &&
                                                          Place(Made[2], TEXT("ClosedH"), LocalH)))
            return false;
        // The sublevels first, so the map's are on disk if anything streams them while it saves.
        bool Saved = true;
        for (int32 Index = Made.Num() - 1; Index >= 0; --Index)
            Saved = Save(Made[Index]->GetOutermost(), Made[Index], FPackageName::GetMapPackageExtension()) && Saved;
        if (!TestTrue(TEXT("The levels are saved"), Saved))
            return false;
    }
    Unload(Levels);
    for (const FString& Package : Levels)
        if (!TestNull(TEXT("The level is out of memory before it is opened: ") + Package, WorldOf(Package)))
            return false;

    // Builds a list of the objects: each row's InitTransform as the list holds it, by actor.
    const FString ModId = TEXT("test.closed") + Run, ListRoot = Root + TEXT("/Out");
    const auto Rows = [&](const TArray<AActor*>& Actors, TMap<FString, FTransform>& Got)
    {
        FP4PlacementList List;
        ON_SCOPE_EXIT
        {
            P4ReleasePlacementList(List);
        };
        FString Error;
        const bool Built = P4BuildPlacementList(ModId, ListRoot, MapPackage, Actors, List, Error);
        if (!TestTrue(TEXT("The placement list is built: ") + Error, Built))
            return false;
        UObject* Asset = List.Asset.Get();
        FArrayProperty* Array =
            Asset ? CastField<FArrayProperty>(Asset->GetClass()->FindPropertyByName(TEXT("ActorGeneratorList"))) : nullptr;
        FStructProperty* Row = Array ? CastField<FStructProperty>(Array->Inner) : nullptr;
        FStructProperty* Init =
            Row ? CastField<FStructProperty>(Row->Struct->FindPropertyByName(TEXT("InitTransform"))) : nullptr;
        if (!TestTrue(TEXT("The list's rows have an InitTransform"),
                Init && Init->Struct == TBaseStructure<FTransform>::Get()))
            return false;
        FScriptArrayHelper Held(Array, Array->ContainerPtrToValuePtr<void>(Asset));
        const int32 First = List.bOwn ? 0 : 1;
        if (!TestEqual(TEXT("The list has a row for each object"), Held.Num(), List.Rows.Num() + First))
            return false;
        for (int32 Index = 0; Index < List.Rows.Num(); ++Index)
        {
            const FTransform& Place = *Init->ContainerPtrToValuePtr<FTransform>(Held.GetRawPtr(Index + First));
            TestTrue(List.Rows[Index].Actor + TEXT(": the row's InitTransform is the one export tells"),
                Near(Place, List.Rows[Index].Transform));
            Got.Add(List.Rows[Index].Actor, Place);
        }
        return true;
    };
    // Each part as the fills read it, while export places the objects in the map. A registered part stands where it
    // stood again once that ends.
    const auto PartsInMap = [&](const TCHAR* When, const TArray<AActor*>& Actors, TMap<FString, FTransform>& Parts)
    {
        TMap<FString, FTransform> Before, After;
        TSet<FString> Registered;
        for (const AActor* Actor : Actors)
        {
            Record(Actor, Before);
            for (const UActorComponent* Owned : Actor->GetComponents())
                if (Owned && Owned->IsRegistered())
                    Registered.Add(Actor->GetName() + TEXT(".") + Owned->GetName());
        }
        {
            const FP4PlaceInMap InMap(Actors, MapPackage);
            for (const AActor* Actor : Actors)
                Record(Actor, Parts);
        }
        for (const AActor* Actor : Actors)
            Record(Actor, After);
        for (const TPair<FString, FTransform>& One : Before)
            if (Registered.Contains(One.Key))
                TestTrue(FString::Printf(TEXT("%s: the registered %s stands where it stood again"), When, *One.Key),
                    After.Contains(One.Key) && Near(After[One.Key], One.Value));
    };
    const auto Compare = [&](const TCHAR* When, const TMap<FString, FTransform>& Got, const TMap<FString, FTransform>& Truth)
    {
        for (const TPair<FString, FTransform>& One : Truth)
        {
            const FTransform* Is = Got.Find(One.Key);
            if (!TestNotNull(FString::Printf(TEXT("%s: %s is there"), When, *One.Key), Is))
                continue;
            TestTrue(FString::Printf(TEXT("%s: %s stands %s, where the editor puts it (%s)"), When, *One.Key, *Said(*Is),
                         *Said(One.Value)),
                Near(*Is, One.Value));
        }
    };
    const auto Find = [&](const FString& Package, const TCHAR* Name) -> AActor*
    {
        const UWorld* World = WorldOf(Package);
        return World && World->PersistentLevel ? FindObject<AActor>(World->PersistentLevel, Name) : nullptr;
    };
    TMap<FString, FTransform> Truth, TruthParts;

    // The map open in the editor: the hidden sublevel's object is not registered.
    {
        UWorld* Open = UEditorLoadingAndSavingUtils::LoadMap(MapPackage);
        if (!TestTrue(TEXT("The map opens in the editor"), Open && Open->GetOutermost()->GetName() == MapPackage))
            return false;
        AActor* A = Find(SubPackage, TEXT("ClosedA"));
        AActor* B = Find(MapPackage, TEXT("ClosedB"));
        AActor* H = Find(HiddenPackage, TEXT("ClosedH"));
        if (!TestTrue(TEXT("The objects are in their levels"),
                A && B && H && A->GetRootComponent() && B->GetRootComponent() && H->GetRootComponent()))
            return false;
        TestTrue(TEXT("The shown sublevel's object is registered"), A->GetRootComponent()->IsRegistered());
        if (!TestFalse(TEXT("The hidden sublevel's object is not"), H->GetRootComponent()->IsRegistered()))
            return false;
        AddInfo(TEXT("Before the list, the hidden object says it stands ") + Said(H->GetActorTransform()));
        TMap<FString, FTransform> Got, Parts;
        if (!Rows({A, B, H}, Got))
            return false;
        TestEqual(TEXT("Open map: the rows are the objects'"), Got.Num(), 3);
        PartsInMap(TEXT("Open map"), {A, B, H}, Parts);
        // Shown, the hidden sublevel's object is where the editor puts it.
        UEditorLevelUtils::SetLevelVisibility(H->GetLevel(), true, false, ELevelVisibilityDirtyMode::DontModify);
        if (!TestTrue(TEXT("Shown, the hidden sublevel's object is registered"), H->GetRootComponent()->IsRegistered()))
            return false;
        for (const AActor* Actor : {A, B, H})
        {
            Truth.Add(Actor->GetName(), Actor->GetActorTransform());
            Record(Actor, TruthParts);
        }
        TestTrue(TEXT("The editor puts the shown sublevel's object where its map moves it"),
            Near(Truth[TEXT("ClosedA")], LocalA * SubAt));
        TestTrue(TEXT("and the map's own object where it was placed"), Near(Truth[TEXT("ClosedB")], LocalB));
        TestTrue(TEXT("and the hidden sublevel's object where its map moves it"),
            Near(Truth[TEXT("ClosedH")], LocalH * HiddenAt));
        TestTrue(TEXT("Each object has its part away from its root"), TruthParts.Contains(TEXT("ClosedA.Part")) &&
                TruthParts.Contains(TEXT("ClosedB.Part")) && TruthParts.Contains(TEXT("ClosedH.Part")));
        Compare(TEXT("Open map, rows"), Got, Truth);
        Compare(TEXT("Open map, parts"), Parts, TruthParts);
        UEditorLoadingAndSavingUtils::NewBlankMap(false);
    }
    Unload(Levels);
    for (const FString& Package : Levels)
        if (!TestNull(TEXT("The level is out of memory once the map is closed: ") + Package, WorldOf(Package)))
            return false;

    // The map closed: export loads the levels itself, as it does for a new area, a cave or a Dandori stage.
    {
        for (const FString& Package : Levels)
            LoadObject<UWorld>(nullptr, *ObjectPath(Package), nullptr, LOAD_NoWarn | LOAD_Quiet);
        AActor* A = Find(SubPackage, TEXT("ClosedA"));
        AActor* B = Find(MapPackage, TEXT("ClosedB"));
        AActor* H = Find(HiddenPackage, TEXT("ClosedH"));
        if (!TestTrue(TEXT("The loaded levels hold the objects"),
                A && B && H && A->GetRootComponent() && B->GetRootComponent() && H->GetRootComponent()))
            return false;
        for (const AActor* Actor : {A, B, H})
            AddInfo(FString::Printf(TEXT("Before the list, the loaded %s is %sregistered, in %s, and says it stands %s"),
                *Actor->GetName(), Actor->GetRootComponent()->IsRegistered() ? TEXT("") : TEXT("not "),
                Actor->GetWorld() ? *Actor->GetWorld()->GetName() : TEXT("no world"), *Said(Actor->GetActorTransform())));
        TArray<bool> WasDirty;
        for (const FString& Package : Levels)
            WasDirty.Add(FindPackage(nullptr, *Package)->IsDirty());
        TMap<FString, FTransform> Got, Parts;
        if (!Rows({A, B, H}, Got))
            return false;
        PartsInMap(TEXT("Closed map"), {A, B, H}, Parts);
        Compare(TEXT("Closed map, rows"), Got, Truth);
        Compare(TEXT("Closed map, parts"), Parts, TruthParts);
        TestEqual(TEXT("Closed map: the rows are the objects'"), Got.Num(), 3);
        for (int32 Index = 0; Index < Levels.Num(); ++Index)
            TestFalse(TEXT("The list leaves the level as it was: ") + Levels[Index],
                !WasDirty[Index] && FindPackage(nullptr, *Levels[Index])->IsDirty());
    }
    return !HasAnyErrors();
}
#endif
