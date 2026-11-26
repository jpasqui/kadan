#if P4_MAPKIT_TESTS
#include "P4DandoriStage.h"
#include "P4ModDescriptor.h"
#include "AssetRegistryModule.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

namespace
{
// A level of the stage in memory, removed again when the test ends.
struct FStageLevel
{
    UPackage* Package = nullptr;
    UWorld* World = nullptr;

    explicit FStageLevel(const FString& PackageName)
    {
        Package = CreatePackage(*PackageName);
        World = UWorld::CreateWorld(EWorldType::Editor, false, *FPackageName::GetShortName(PackageName), Package);
        if (World)
            World->SetFlags(RF_Public | RF_Standalone);
    }
    ~FStageLevel()
    {
        if (World)
            World->DestroyWorld(false);
        Package->ClearFlags(RF_Public | RF_Standalone);
        Package->SetDirtyFlag(false);
        Package->MarkPendingKill();
    }
    void Stream(const FString& Sublevel)
    {
        ULevelStreamingAlwaysLoaded* Streaming = NewObject<ULevelStreamingAlwaysLoaded>(World, NAME_None, RF_Transactional);
        Streaming->SetWorldAssetByPackageName(FName(*Sublevel));
        World->AddStreamingLevel(Streaming);
    }
};
} // namespace

// The Dandori stage form: what export would generate for a complete form, and what Review says of incomplete ones.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4DandoriStageFormTest, "P4MapKit.Kadan.DandoriStageForm",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4DandoriStageFormTest::RunTest(const FString&)
{
    FP4ModDescriptor Mod;
    Mod.Id = TEXT("test.stage");
    Mod.Name = TEXT("Stage test");
    Mod.Version = TEXT("1.0.0");
    FP4ModNames Names;
    FString Error;
    if (!TestTrue(TEXT("The mod has a content folder"), P4ModDerivedNames(Mod, Names, Error)))
        return false;
    const FString WorldName = Names.PackageRoot / TEXT("Stages/Riverbank_P");
    FStageLevel Level(WorldName);
    if (!TestNotNull(TEXT("The stage's level is created"), Level.World))
        return false;
    Level.Stream(Names.PackageRoot / TEXT("Stages/Riverbank_Player"));
    UPackage* FormPackage = CreatePackage(*(Names.PackageRoot / TEXT("Stages/DS_Riverbank")));
    UP4DandoriStage* Form = NewObject<UP4DandoriStage>(FormPackage, TEXT("DS_Riverbank"), RF_Public | RF_Standalone);
    Form->Menu = EP4DandoriMenu::Challenge;
    Form->ShortName = TEXT("riverbank");
    Form->DisplayName = TEXT("Riverbank");
    Form->Level = Level.World;
    Form->From = TEXT("CaveSP003");

    FP4DandoriStagePlan Plan;
    const bool Planned = P4PlanDandoriStage(Form, Mod, Plan, Error);
    TestTrue(TEXT("A complete form plans its stage: ") + Error, Planned);
    TestEqual(TEXT("The key joins the mod's and the stage's IDs"), Plan.Key, FString(TEXT("CaveSP_test_stage_riverbank")));
    TestEqual(TEXT("The floor adds _F00 to the scene"), Plan.FloorPackage, Plan.ScenePackage + TEXT("_F00"));
    TestEqual(TEXT("A challenge's parent scene inherits from SD_Cave"), Plan.StockParent, FString(TEXT("SD_Cave")));
    TestEqual(TEXT("The plan names the level's one sublevel"), Plan.Sublevels.Num(), 1);
    TestTrue(TEXT("The entry is a challenge with a menu row"),
        Plan.Entry.Contains(TEXT("\"kind\":\"challenge\"")) && Plan.Entry.Contains(TEXT("\"ui\":{")));

    FString Json;
    TArray<FP4DandoriStagePlan> Plans;
    TestTrue(TEXT("The section declares the stage"), P4DandoriStageSection({Form}, Mod, Json, Plans, Error));
    TestTrue(TEXT("The section's key is the stage's ID"), Json.StartsWith(TEXT("{\"riverbank\":{")));
    TestFalse(TEXT("A stage counted twice is refused"), P4DandoriStageSection({Form, Form}, Mod, Json, Plans, Error));

    auto Refused = [&](const TCHAR* What, TFunction<void()> Change, TFunction<void()> Undo)
    {
        Change();
        FP4DandoriStagePlan Ignored;
        FString Why;
        const bool Accepted = P4PlanDandoriStage(Form, Mod, Ignored, Why);
        TestFalse(What, Accepted);
        TestFalse(FString(What) + TEXT(" says what to change"), Why.IsEmpty());
        Undo();
    };
    Refused(TEXT("A stage from a battle's donor is refused for a challenge"),
        [&] { Form->From = TEXT("CaveVS001"); }, [&] { Form->From = TEXT("CaveSP003"); });
    Refused(TEXT("A stage with no donor is refused"), [&] { Form->From = NAME_None; }, [&] { Form->From = TEXT("CaveSP003"); });
    Refused(TEXT("An uppercase ID is refused"), [&] { Form->ShortName = TEXT("Riverbank"); },
        [&] { Form->ShortName = TEXT("riverbank"); });
    Refused(TEXT("A stage without a name is refused"), [&] { Form->DisplayName.Empty(); },
        [&] { Form->DisplayName = TEXT("Riverbank"); });
    Refused(TEXT("More than 100 starting Pikmin are refused"),
        [&] { Form->bSetStartingPikmin = true; Form->StartingPikmin.Red = 60; Form->StartingPikmin.Blue = 41; },
        [&] { Form->bSetStartingPikmin = false; Form->StartingPikmin = FP4StagePikmin(); });
    Refused(TEXT("A stage without a level is refused"), [&] { Form->Level.Reset(); }, [&] { Form->Level = Level.World; });
    Refused(TEXT("A sublevel whose name does not contain the level's is refused"),
        [&] { Level.Stream(Names.PackageRoot / TEXT("Stages/Lighting")); },
        [&] { Level.World->RemoveStreamingLevel(Level.World->GetStreamingLevels().Last()); });
    Form->Menu = EP4DandoriMenu::TitleBattle;
    Form->From = TEXT("CaveLVS000");
    TestTrue(TEXT("A title-screen battle plans: ") + Error, P4PlanDandoriStage(Form, Mod, Plan, Error));
    TestTrue(TEXT("A title-screen battle has no menu row"), Plan.MenuTable.IsEmpty() && !Plan.Entry.Contains(TEXT("\"ui\"")));
    TestEqual(TEXT("A title-screen battle inherits from SD_CaveLVS"), Plan.StockParent, FString(TEXT("SD_CaveLVS")));

    Form->ClearFlags(RF_Public | RF_Standalone);
    FormPackage->MarkPendingKill();
    return true;
}
#endif
