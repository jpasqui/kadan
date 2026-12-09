#if P4_MAPKIT_TESTS
#include "ActorFactories/ActorFactoryBlueprint.h"
#include "AssetData.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/Selection.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "ScopedTransaction.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace
{
const TCHAR* const EditMark = TEXT("P4KadanEditedGameBlueprint");
const TCHAR* const GameRoot = TEXT("/Game/Carrot4/");
const TCHAR* const NavLinkPath = TEXT("/Game/Carrot4/Objects/Other/BP_NavLinkProxyForObjTest.BP_NavLinkProxyForObjTest");

// The game Blueprints in memory: which are marked as edited, and which packages are unsaved.
struct FGameBlueprintState
{
    TMap<UBlueprint*, bool> Marked;
    TMap<UPackage*, bool> Unsaved;

    FGameBlueprintState()
    {
        for (TObjectIterator<UBlueprint> It; It; ++It)
        {
            UPackage* Package = It->GetOutermost();
            if (!Package->GetName().StartsWith(GameRoot))
                continue;
            Marked.Add(*It, Package->GetMetaData()->HasValue(*It, EditMark));
            Unsaved.Add(Package, Package->IsDirty());
        }
    }

    // The Blueprints marked since, with their marks taken off again and every package as unsaved as it was.
    TArray<UBlueprint*> Restore() const
    {
        TArray<UBlueprint*> Newly;
        const FGameBlueprintState Now;
        for (const TPair<UBlueprint*, bool>& Each : Now.Marked)
        {
            const bool* Was = Marked.Find(Each.Key);
            if (!Each.Value || (Was && *Was))
                continue;
            Newly.Add(Each.Key);
            Each.Key->GetOutermost()->GetMetaData()->RemoveValue(Each.Key, EditMark);
        }
        for (const TPair<UPackage*, bool>& Was : Unsaved)
            Was.Key->SetDirtyFlag(Was.Value);
        return Newly;
    }
};
} // namespace

// Placing a game actor is not an edit of a game Blueprint, though the editor places an actor in a transaction and the
// placement modifies objects in game Blueprints' packages on its way. The geyser is the case to hold: it brings a
// child actor of another game Blueprint, BP_NavLinkProxyForObjTest, and modifies a component of that Blueprint's
// default object.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4PlacingLeavesGameBlueprints, "P4MapKit.Kadan.PlacingLeavesGameBlueprints",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4PlacingLeavesGameBlueprints::RunTest(const FString&)
{
    UBlueprint* Geyser = LoadObject<UBlueprint>(nullptr,
        TEXT("/Game/Carrot4/Placeables/Gimmicks/Geyser/GGeyser.GGeyser"), nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!Geyser || !Geyser->GeneratedClass)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no imported GGeyser."));
        return true;
    }
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    UActorFactory* Factory = GEditor ? GEditor->FindActorFactoryByClass(UActorFactoryBlueprint::StaticClass()) : nullptr;
    if (!TestNotNull(TEXT("The editor world is available"), World) ||
        !TestNotNull(TEXT("The editor has its Blueprint actor factory"), Factory))
        return false;
    const FGameBlueprintState Before;
    const bool WorldUnsaved = World->GetOutermost()->IsDirty();

    // What the placement modifies in the game's packages while its transaction is open.
    TArray<FString> Touched;
    bool Transacting = false;
    const auto Note = [&](UObject* Object)
    {
        if (!Object || !GUndo)
            return;
        Transacting = true;
        if (Object->GetOutermost()->GetName().StartsWith(GameRoot))
            Touched.AddUnique(Object->GetPathName());
    };
    const FDelegateHandle OnModified = FCoreUObjectDelegates::OnObjectModified.AddLambda(Note);
    const FDelegateHandle OnChange = FCoreUObjectDelegates::OnPreObjectPropertyChanged.AddLambda(
        [&](UObject* Object, const FEditPropertyChain&) { Note(Object); });
    // As Place Actor and a drop from the Content Browser do it: the actor factory, in the editor's transaction.
    const FTransform Where(FVector(0.f, 0.f, 100000.f));
    AActor* Placed = GEditor->UseActorFactory(Factory, FAssetData(Geyser), &Where);
    FCoreUObjectDelegates::OnObjectModified.Remove(OnModified);
    FCoreUObjectDelegates::OnPreObjectPropertyChanged.Remove(OnChange);

    for (const FString& Path : Touched)
        AddInfo(TEXT("modified in the placement's transaction: ") + Path);
    TestNotNull(TEXT("The geyser is placed"), Placed);
    TestTrue(TEXT("The placement ran in a transaction"), Transacting);
    TestTrue(TEXT("The placement modified something in a game Blueprint's package, so the test holds what it means to"),
        Touched.Num() > 0);
    for (UBlueprint* Blueprint : Before.Restore())
        AddError(TEXT("Placing a geyser marked a game Blueprint as edited: ") + Blueprint->GetPathName());

    GEditor->SelectNone(false, true);
    if (Placed)
        World->EditorDestroyActor(Placed, false);
    World->GetOutermost()->SetDirtyFlag(WorldUnsaved);
    return !HasAnyErrors();
}

// Apply Instance Changes to Blueprint is an edit of the game Blueprint made with its editor closed, and Kadan records
// it: the export ships a game Blueprint only with that record.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ApplyInstanceChangesMarksGameBlueprint,
    "P4MapKit.Kadan.ApplyInstanceChangesMarksGameBlueprint",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ApplyInstanceChangesMarksGameBlueprint::RunTest(const FString&)
{
    UBlueprint* Blueprint = LoadObject<UBlueprint>(nullptr, NavLinkPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!Blueprint || !Blueprint->GeneratedClass)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no imported BP_NavLinkProxyForObjTest."));
        return true;
    }
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!TestNotNull(TEXT("The editor world is available"), World))
        return false;
    const FGameBlueprintState Before;
    const bool WorldUnsaved = World->GetOutermost()->IsDirty();
    const FName Tag(TEXT("KadanApplyInstanceChangesTest"));

    AActor* Actor = World->SpawnActor<AActor>(Blueprint->GeneratedClass, FTransform(FVector(0.f, 0.f, 100000.f)));
    if (!TestNotNull(TEXT("An actor of the game Blueprint is placed"), Actor))
        return false;
    Actor->Tags.Add(Tag);
    // As the Details panel's Apply Instance Changes to Blueprint does it (SSCSEditor::OnApplyChangesToBlueprint, which
    // nothing outside that panel can call).
    int32 Applied = 0;
    {
        const FScopedTransaction Transaction(FText::FromString(TEXT("Apply Changes to Blueprint")));
        Actor->Modify();
        const EditorUtilities::ECopyOptions::Type Options = EditorUtilities::ECopyOptions::Type(
            EditorUtilities::ECopyOptions::OnlyCopyEditOrInterpProperties |
            EditorUtilities::ECopyOptions::PropagateChangesToArchetypeInstances |
            EditorUtilities::ECopyOptions::SkipInstanceOnlyProperties);
        Applied = EditorUtilities::CopyActorProperties(Actor, Blueprint->GeneratedClass->GetDefaultObject<AActor>(), Options);
        // The compile may replace the actor, so it is found again by its tag.
        Actor = nullptr;
        if (Applied > 0)
        {
            FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
            FKismetEditorUtilities::CompileBlueprint(Blueprint);
        }
    }
    TestTrue(TEXT("The actor's change is applied to the Blueprint"), Applied > 0);
    AActor* Defaults = Blueprint->GeneratedClass ? Blueprint->GeneratedClass->GetDefaultObject<AActor>() : nullptr;
    TestTrue(TEXT("The Blueprint's default object has the change"), Defaults && Defaults->Tags.Contains(Tag));

    const TArray<UBlueprint*> Newly = Before.Restore();
    const bool* Was = Before.Marked.Find(Blueprint);
    TestTrue(TEXT("The Blueprint is marked as edited"), (Was && *Was) || Newly.Contains(Blueprint));
    for (UBlueprint* Other : Newly)
        if (Other != Blueprint)
            AddError(TEXT("Another game Blueprint was marked as edited: ") + Other->GetPathName());

    // The project is left as it was.
    if (Defaults)
        Defaults->Tags.Remove(Tag);
    TArray<AActor*> Mine;
    for (TActorIterator<AActor> It(World); It; ++It)
        if (It->Tags.Contains(Tag))
            Mine.Add(*It);
    for (AActor* Each : Mine)
        World->EditorDestroyActor(Each, false);
    Before.Restore();
    World->GetOutermost()->SetDirtyFlag(WorldUnsaved);
    return !HasAnyErrors();
}
#endif
