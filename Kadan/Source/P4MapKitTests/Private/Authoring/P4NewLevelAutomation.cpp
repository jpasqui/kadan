#if P4_MAPKIT_TESTS
#include "P4NewLevel.h"
#include "P4DandoriStage.h"
#include "P4GameNames.h"
#include "P4ModDescriptor.h"
#include "P4MapKitCore/new_level.h"
#include "AssetRegistryModule.h"
#include "Editor.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NavMesh/NavMeshBoundsVolume.h"

namespace
{
// A Blueprint at a game class's path, made here when the project lacks the class.
struct FStandIn
{
    UBlueprint* Made = nullptr;
    UPackage* Package = nullptr;
    FStandIn(const FString& ClassPath, UClass* Parent)
    {
        const FString PackageName = FPackageName::ObjectPathToPackageName(ClassPath);
        if (LoadObject<UClass>(nullptr, *ClassPath, nullptr, LOAD_NoWarn | LOAD_Quiet) || !Parent)
            return;
        Package = CreatePackage(*PackageName);
        Made = FKismetEditorUtilities::CreateBlueprint(Parent, Package, FName(*FPackageName::GetShortName(PackageName)),
            BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    }
    ~FStandIn()
    {
        if (!Made)
            return;
        Made->ClearFlags(RF_Public | RF_Standalone);
        Package->SetDirtyFlag(false);
        Package->MarkPendingKill();
    }
};
} // namespace

// New level for a Dandori Challenge: the level and its three sublevels named for it, the game's rule with the clock
// of the game's own challenge in the level itself, the captain in the Player sublevel and the ship in the Objects
// one, navigation bounds, and a Dandori stage form pointing at the level. Set up then finds nothing to add, and adds
// the rule back once it is taken out.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4NewLevelTest, "P4MapKit.Kadan.NewLevel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4NewLevelTest::RunTest(const FString&)
{
    const FString Game = TEXT(P4_GAME_SCRIPT_PACKAGE ".");
    UClass* RuleParent = FindObject<UClass>(nullptr, *(Game + TEXT("CarrotGameRule")));
    UClass* GActor = FindObject<UClass>(nullptr, *(Game + TEXT("GActor")));
    if (!RuleParent || !GActor || !GEditor)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    // A data table another test leaves without its row type is emptied when the new map replaces the editor's.
    AddExpectedError(TEXT("Missing RowStruct while"), EAutomationExpectedErrorFlags::Contains, 0);
    namespace NL = P4MapKit::NewLevel;
    const NL::Recipe Recipe = NL::RecipeFor(NL::Kind::Challenge);
    TArray<TUniquePtr<FStandIn>> StandIns;
    TSet<FString> Done;
    for (const NL::Actor& Actor : Recipe.Actors)
    {
        const FString Path = UTF8_TO_TCHAR(Actor.Class.c_str());
        if (Path.StartsWith(TEXT("/Script/")) || Done.Contains(Path))
            continue;
        Done.Add(Path);
        StandIns.Add(MakeUnique<FStandIn>(Path, Path.Contains(TEXT("GameRule")) ? RuleParent : GActor));
    }
    StandIns.Add(MakeUnique<FStandIn>(UTF8_TO_TCHAR(Recipe.Floor.c_str()), AActor::StaticClass()));

    FP4ModDescriptor Mod;
    Mod.Id = TEXT("test.newlevel");
    Mod.Name = TEXT("New level test");
    Mod.Version = TEXT("1.0.0");
    FP4ModNames Names;
    FString Error;
    if (!TestTrue(TEXT("The mod has a content folder"), P4ModDerivedNames(Mod, Names, Error)))
        return false;
    const FString Folder = FPaths::ConvertRelativePathToFull(
        FPackageName::LongPackageNameToFilename(Names.PackageRoot + TEXT("/"), TEXT("")));
    ON_SCOPE_EXIT
    {
        GEditor->NewMap();
        IFileManager::Get().DeleteDirectory(*Folder, false, true);
    };

    FP4NewLevelOptions Options;
    Options.Open = false;
    Options.ImportClasses = false;
    FP4NewLevelResult Made;
    if (!TestTrue(TEXT("New level makes a challenge: ") + Error, P4MakeNewLevel(EP4LevelKind::Challenge, Mod, TEXT("meadow"), Options, Made, Error)))
        return false;
    for (const FString& Problem : Made.Problems)
        AddInfo(TEXT("To look at: ") + Problem);
    TestEqual(TEXT("The level is named for the ID"), Made.World, Names.PackageRoot + TEXT("/Stages/Meadow_P"));
    TestTrue(TEXT("Three sublevels named for the level"), Made.Sublevels == TArray<FString>{
        Names.PackageRoot + TEXT("/Stages/Sublevels/Meadow_Ground"), Names.PackageRoot + TEXT("/Stages/Sublevels/Meadow_Objects"),
        Names.PackageRoot + TEXT("/Stages/Sublevels/Meadow_Player")});
    for (const FString& Package : Made.Sublevels)
        TestTrue(TEXT("Saved: ") + Package, FPackageName::DoesPackageExist(Package));
    TestTrue(TEXT("The level is saved"), FPackageName::DoesPackageExist(Made.World));

    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!TestTrue(TEXT("The new level is the editor's"), World && World->GetOutermost()->GetName() == Made.World))
        return false;
    auto CountIn = [&](const FString& Leaf, const FString& ClassPath)
    {
        UClass* Class = LoadObject<UClass>(nullptr, *ClassPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
        int32 Count = 0;
        for (ULevel* Level : World->GetLevels())
            if (Level && (Leaf.IsEmpty() ? Level == World->PersistentLevel
                                         : FPackageName::GetShortName(Level->GetOutermost()->GetName()) == Leaf))
                for (AActor* Actor : Level->Actors)
                    Count += IsValid(Actor) && Class && Actor->IsA(Class);
        return Count;
    };
    const FString RulePath = UTF8_TO_TCHAR(NL::Rule("BP_CarrotGameRuleStoryCaveOtakaraCollect").c_str());
    TestEqual(TEXT("The game rule is in the level itself"), CountIn(FString(), RulePath), 1);
    TestEqual(TEXT("The captain is in the Player sublevel"), CountIn(TEXT("Meadow_Player"), UTF8_TO_TCHAR(NL::kCaptain)), 1);
    TestEqual(TEXT("The ship is in the Objects sublevel"), CountIn(TEXT("Meadow_Objects"), UTF8_TO_TCHAR(NL::kShip)), 1);
    TestEqual(TEXT("The ship's camp is in the Objects sublevel"), CountIn(TEXT("Meadow_Objects"), UTF8_TO_TCHAR(NL::kShipCamp)), 1);
    TestEqual(TEXT("The navigation bounds are in the level itself"), CountIn(FString(), TEXT("/Script/NavigationSystem.NavMeshBoundsVolume")), 1);
    TestTrue(TEXT("The starter floor is in the Ground sublevel"), CountIn(TEXT("Meadow_Ground"), UTF8_TO_TCHAR(Recipe.Floor.c_str())) >= 1);
    // The rule's clock, as the game's own challenge sets it.
    AActor* Rule = nullptr;
    for (AActor* Actor : World->PersistentLevel->Actors)
        if (IsValid(Actor) && Actor->IsA(RuleParent))
            Rule = Actor;
    FStructProperty* Settings = Rule ? FindFProperty<FStructProperty>(Rule->GetClass(), TEXT("GameSettings")) : nullptr;
    FFloatProperty* Minutes = Settings ? FindFProperty<FFloatProperty>(Settings->Struct, TEXT("Minutes")) : nullptr;
    TestTrue(TEXT("The rule's clock is five minutes"),
        Minutes && Minutes->GetPropertyValue_InContainer(Settings->ContainerPtrToValuePtr<void>(Rule)) == 5.f);
    // The form.
    UP4DandoriStage* Form = LoadObject<UP4DandoriStage>(nullptr, *(Made.Form + TEXT(".") + FPackageName::GetShortName(Made.Form)));
    if (TestNotNull(TEXT("The Dandori stage form is made"), Form))
    {
        TestEqual(TEXT("The form is a challenge"), Form->Menu, EP4DandoriMenu::Challenge);
        TestEqual(TEXT("The form's ID"), Form->ShortName, FString(TEXT("meadow")));
        TestEqual(TEXT("The form names the level"), Form->Level.ToSoftObjectPath().GetLongPackageName(), Made.World);
        FP4DandoriStagePlan Plan;
        TestTrue(TEXT("The form plans: ") + Error, P4PlanDandoriStage(Form, Mod, Plan, Error));
    }
    // A second level with the same ID is refused.
    FP4NewLevelResult Again;
    FString Why;
    TestFalse(TEXT("The same ID again is refused"), P4MakeNewLevel(EP4LevelKind::Challenge, Mod, TEXT("meadow"), Options, Again, Why));

    // Set up adds nothing to a whole level, and puts the rule back once it is gone.
    FP4NewLevelResult Checked;
    if (TestTrue(TEXT("Set up runs: ") + Error, P4SetUpLevel(World, EP4LevelKind::Challenge, false, Checked, Error)))
    {
        TArray<FString> Actors;
        for (const FString& Line : Checked.Added)
            if (!Line.StartsWith(TEXT("World Settings")))
                Actors.Add(Line);
        TestEqual(TEXT("Set up adds no actor to a new level: ") + FString::Join(Actors, TEXT(", ")), Actors.Num(), 0);
    }
    if (Rule)
        World->DestroyActor(Rule);
    FP4NewLevelResult Restored;
    if (TestTrue(TEXT("Set up runs again: ") + Error, P4SetUpLevel(World, EP4LevelKind::Challenge, false, Restored, Error)))
        TestTrue(TEXT("Set up puts the game rule back: ") + FString::Join(Restored.Added, TEXT(", ")),
            Restored.Added.Contains(TEXT("the game rule")));
    TestEqual(TEXT("The level holds one game rule again"), CountIn(FString(), RulePath), 1);
    return !HasAnyErrors();
}
#endif
