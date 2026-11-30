#if P4_MAPKIT_TESTS
#include "P4ExportDriverTestShared.h"
#include "P4BuildObjectPreview.h"
#include "P4NativeConstructionPreview.h"
#include "Components/ChildActorComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "AI/Navigation/NavLinkDefinition.h"
#include "Engine/StaticMesh.h"

// The climbing wall of Cave033_F00 (GWallFlexibleCave_C) drawn by the build wall preview: the level holds one column
// of eight pieces, the template, and the wall's height option (NeedColumnNum) asks for two. The game builds the
// other column when the wall begins play; the preview draws it in the editor, and draws the columns, top and
// collision of a new height, while saves and exports see the map as it is. The wall's two navigation links are put
// where the game's construction puts them for the height, and the previews come back in while an export builds the
// level's navigation.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4BuildWallPreviewTest, "P4MapKit.Editor.BuildWallPreviewCave033",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4BuildWallPreviewTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    const TCHAR* const Cave033 = TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave033/Cave033_F00/Cave033_F00_P");
    const FString Root = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_ROOT"));
    if (Root.IsEmpty() || FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_ORIGINAL_CONTAINERS")).IsEmpty())
    {
        AddWarning(TEXT("P4MapKit test not run. BuildWallPreviewCave033 was not exercised. Set P4_NATIVE_ROOT and ")
                       TEXT("P4_NATIVE_ORIGINAL_CONTAINERS."));
        return true;
    }
    FP4ExportModRequest Request;
    FP4ModNames Names;
    if (!P4ExportDriverTest::Request(*this, TEXT("native.wall.test"), TEXT("Native Wall Test"), Request, Names))
        return false;
    // A project that has the cave keeps it; otherwise the panel's importer brings it in from the game's containers
    // and everything it made is taken out again at the end.
    TUniquePtr<FImported> Imported;
    if (!FPackageName::DoesPackageExist(Cave033))
    {
        Imported = MakeUnique<FImported>(TEXT("BuildWallPreviewCave033"));
        if (!TestTrue(TEXT("the test can keep its import cleanup list"), Imported->Ready))
            return false;
        FP4KadanImportSettings Settings;
        Settings.GameFolder = Root / TEXT("host/Saved/P4MapKit/FullNativeCave000/game");
        Settings.GamePaks = Request.GamePaksDirectory;
        Settings.Retoc = Request.Tools.Retoc;
        Settings.Repak = Request.Tools.Repak;
        Settings.AllowGameBackedLevels = true;
        const FP4KadanImportResult Import = P4KadanImportMap(Settings, Cave033, true);
        for (const FString& Problem : Import.Problems)
            AddInfo(TEXT("Not imported. ") + Problem);
        if (!KeepImport(*this, TEXT("BuildWallPreviewCave033"), Import))
            return false;
    }
    if (!TestTrue(TEXT("the project has Cave033_F00"), FPackageName::DoesPackageExist(Cave033)))
        return false;
    UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(Cave033);
    if (!TestNotNull(TEXT("the map opens in the editor"), World))
        return false;
    AActor* Wall = nullptr;
    for (ULevel* Level : World->GetLevels())
        for (AActor* Actor : Level ? Level->Actors : TArray<AActor*>())
            if (P4IsPreviewBuildObject(Actor) && Actor->GetClass()->GetName().StartsWith(TEXT("GWallFlexibleCave")))
                Wall = Wall ? Wall : Actor;
    if (!Wall)
        // What the map holds in the wall's place: every level's size, and each actor that is a wall or a build object.
        for (ULevel* Level : World->GetLevels())
        {
            if (!Level)
                continue;
            AddInfo(FString::Printf(TEXT("%s has %d actors"), *Level->GetOutermost()->GetName(), Level->Actors.Num()));
            for (AActor* Actor : Level->Actors)
                if (Actor && (Actor->GetClass()->GetName().Contains(TEXT("Wall")) || P4IsPreviewBuildObject(Actor)))
                {
                    TArray<FString> Parts;
                    for (UActorComponent* Component : Actor->GetComponents())
                        if (Component && Component->GetClass()->GetName().Contains(TEXT("AI")))
                            Parts.Add(Component->GetClass()->GetName());
                    AddInfo(FString::Printf(TEXT("%s of %s, a build object %d: %s"), *Actor->GetName(),
                        *Actor->GetClass()->GetName(), int32(P4IsPreviewBuildObject(Actor)), *FString::Join(Parts, TEXT(", "))));
                }
        }
    if (!TestNotNull(TEXT("the cave's climbing wall is in the map"), Wall))
        return false;
    UActorComponent* AI = nullptr;
    for (UActorComponent* Component : Wall->GetComponents())
        if (Component && Component->GetClass()->GetName() == TEXT("BuildWallFlexibleAIComponent"))
            AI = Component;
    FIntProperty* Height = AI ? FindFProperty<FIntProperty>(AI->GetClass(), TEXT("NeedColumnNum")) : nullptr;
    FFloatProperty* TopOffset = AI ? FindFProperty<FFloatProperty>(AI->GetClass(), TEXT("ToOffsetZ")) : nullptr;
    if (!TestTrue(TEXT("the wall has its build AI with its height option"), Height && TopOffset))
        return false;
    const int32 Saved = Height->GetPropertyValue_InContainer(AI);
    AddInfo(FString::Printf(TEXT("%s: NeedColumnNum %d, ToOffsetZ %g"), *Wall->GetPathName(), Saved,
        TopOffset->GetPropertyValue_InContainer(AI)));
    TestEqual(TEXT("the wall's saved height is two columns"), Saved, 2);

    const auto Tagged = [&](const TCHAR* Tag) -> USceneComponent*
    {
        TInlineComponentArray<USceneComponent*> Parts(Wall);
        for (USceneComponent* Part : Parts)
            if (Part && Part->ComponentHasTag(FName(Tag)) && !P4BuildObjectPreviewPieces(Wall).Contains(Part))
                return Part;
        return nullptr;
    };
    // The shown meshes of the template column: its pieces, child actors of the column's child actor.
    const auto Template = [&]()
    {
        TArray<UStaticMeshComponent*> Out;
        auto* Column = Cast<UChildActorComponent>(Tagged(TEXT("WallColumn")));
        TArray<AActor*> Actors;
        if (Column && Column->GetChildActor())
            Actors.Add(Column->GetChildActor());
        for (int32 Index = 0; Index < Actors.Num(); ++Index)
        {
            TInlineComponentArray<UActorComponent*> Parts(Actors[Index]);
            for (UActorComponent* Part : Parts)
                if (auto* Mesh = Cast<UStaticMeshComponent>(Part))
                {
                    if (Mesh->IsVisible() && Mesh->GetStaticMesh())
                        Out.Add(Mesh);
                }
                else if (auto* Child = Cast<UChildActorComponent>(Part))
                    if (Child->GetChildActor())
                        Actors.Add(Child->GetChildActor());
        }
        return Out;
    };
    const FVector Up = Wall->GetActorUpVector();
    // Each preview piece is a template piece one or more columns up, with its mesh.
    const auto Columns = [&](int32 Expected)
    {
        const TArray<UStaticMeshComponent*> Pieces = P4BuildObjectPreviewPieces(Wall);
        const TArray<UStaticMeshComponent*> Below = Template();
        bool Placed = Pieces.Num() == Below.Num() * FMath::Max(Expected - 1, 0);
        // Every template piece once in every column above the template.
        TSet<TPair<UStaticMeshComponent*, int32>> Seen;
        for (UStaticMeshComponent* Piece : Pieces)
        {
            bool Found = false;
            for (UStaticMeshComponent* Source : Below)
                for (int32 Column = 1; Column < Expected && !Found; ++Column)
                    if (Piece->GetComponentLocation().Equals(Source->GetComponentLocation() + Up * 40.f * Column, 0.01f) &&
                        Piece->GetStaticMesh() == Source->GetStaticMesh() && !Seen.Contains(TPair<UStaticMeshComponent*, int32>(Source, Column)))
                    {
                        Seen.Add(TPair<UStaticMeshComponent*, int32>(Source, Column));
                        Found = true;
                    }
            Found = Found && Piece->IsVisible() && Piece->IsRegistered() && Piece->IsRenderStateCreated() &&
                Piece->HasAnyFlags(RF_Transient);
            if (!Found)
                AddInfo(FString::Printf(TEXT("a preview piece at %s is no template piece a column up"),
                    *Piece->GetComponentLocation().ToString()));
            Placed = Placed && Found;
        }
        AddInfo(FString::Printf(TEXT("%d template pieces, %d preview pieces"), Below.Num(), Pieces.Num()));
        return Placed;
    };

    // The wall's two links: down from behind the top to before the foot, and up the other way (core/build_wall.h).
    const auto Links = [&](int32 Expected)
    {
        const FBoolProperty* Off = FindFProperty<FBoolProperty>(AI->GetClass(), TEXT("bDisableNavLink"));
        const bool bDisabled = Off && Off->GetPropertyValue_InContainer(AI);
        const FVector High(0.f, 80.f, 50.f + 40.f * Expected), Low(0.f, -80.f, 50.f);
        int32 Placed = 0;
        TInlineComponentArray<UChildActorComponent*> Children(Wall);
        for (UChildActorComponent* Child : Children)
        {
            const bool bUpper = Child && Child->ComponentHasTag(TEXT("UpperNavLink"));
            AActor* Proxy = Child ? Child->GetChildActor() : nullptr;
            FArrayProperty* Field = Proxy ? FindFProperty<FArrayProperty>(Proxy->GetClass(), TEXT("PointLinks")) : nullptr;
            const FStructProperty* Inner = Field ? CastField<FStructProperty>(Field->Inner) : nullptr;
            if (!Inner || Inner->Struct != FNavigationLink::StaticStruct() ||
                (!bUpper && !Child->ComponentHasTag(TEXT("LowerNavLink"))))
                continue;
            FScriptArrayHelper Held(Field, Field->ContainerPtrToValuePtr<void>(Proxy));
            if (!Held.Num())
                continue;
            const FNavigationLink& Link = *reinterpret_cast<const FNavigationLink*>(Held.GetRawPtr(0));
            const UClass* Area = Link.GetAreaClass();
            const TCHAR* Wanted = bUpper && !bDisabled ? TEXT("NavArea_DefaultLowCost") : TEXT("NavArea_Branch");
            AddInfo(FString::Printf(TEXT("%s: %s to %s, direction %d, area %s"), *Child->GetName(), *Link.Left.ToString(),
                *Link.Right.ToString(), int32(Link.Direction), Area ? *Area->GetName() : TEXT("none")));
            Placed += Link.Left.Equals(bUpper ? High : Low, 0.01f) && Link.Right.Equals(bUpper ? Low : High, 0.01f) &&
                Link.Direction == ENavLinkDirection::LeftToRight && Link.bUseSnapHeight && Area && Area->GetName() == Wanted;
        }
        return Placed == 2;
    };

    TestTrue(TEXT("the map opens with both columns drawn"), Columns(2));
    TestTrue(TEXT("the wall's two links span two columns"), Links(2));

    // The map's own values, with the previews out.
    FVector TopAt, BoxAt, ClimbScale;
    int32 TemplatePieces = 0;
    {
        FP4SuspendNativePreviews Out;
        USceneComponent* Top = Tagged(TEXT("WallTo"));
        USceneComponent* Box = Tagged(TEXT("NavBoxTo"));
        USceneComponent* Climb = Tagged(TEXT("ClimbMesh"));
        if (!TestTrue(TEXT("the wall has its top, navigation box and climbing collision"), Top && Box && Climb))
            return false;
        TopAt = Top->GetRelativeLocation();
        BoxAt = Box->GetRelativeLocation();
        ClimbScale = Climb->GetRelativeScale3D();
        TemplatePieces = Template().Num();
        TestEqual(TEXT("no preview piece while the previews are out"), P4BuildObjectPreviewPieces(Wall).Num(), 0);
    }
    TestEqual(TEXT("the level's template column has eight pieces"), TemplatePieces, 8);
    for (UStaticMeshComponent* Piece : Template())
        TestTrue(TEXT("a template piece has the fragment mesh"),
            Piece->GetStaticMesh()->GetName() == TEXT("SM_stg_ShizaiAF"));

    // Drawn as the game builds it: a second column of eight, the top and its box where the level has them (the
    // game's editor saved them for two columns), the climbing collision three units tall.
    TestTrue(TEXT("both columns are drawn again after suspension"), Columns(2));
    TestTrue(TEXT("the top is where the level has it"), Tagged(TEXT("WallTo"))->GetRelativeLocation().Equals(TopAt, 0.01f));
    TestTrue(TEXT("the navigation box is where the level has it"),
        Tagged(TEXT("NavBoxTo"))->GetRelativeLocation().Equals(BoxAt, 0.01f));
    TestTrue(TEXT("the climbing collision spans the wall"),
        Tagged(TEXT("ClimbMesh"))->GetRelativeScale3D().Equals(FVector(1, 1, 3), 0.0001f));

    // A taller wall, set in the Details panel on the wall's AI. The change runs the wall's construction again, which
    // makes its components again (its AI among them); the preview draws the wall on the next frame.
    const auto SetHeight = [&](int32 Value)
    {
        AI = nullptr;
        for (UActorComponent* Component : Wall->GetComponents())
            if (Component && Component->GetClass()->GetName() == TEXT("BuildWallFlexibleAIComponent"))
                AI = Component;
        if (!AI)
            return;
        FEditPropertyChain Chain;
        Chain.AddHead(Height);
        // The chain form, as the Details panel calls it: it tells the delegates before the value changes.
        static_cast<UObject*>(AI)->PreEditChange(Chain);
        Height->SetPropertyValue_InContainer(AI, Value);
        FPropertyChangedEvent Event(Height, EPropertyChangeType::ValueSet);
        FPropertyChangedChainEvent ChainEvent(Chain, Event);
        AI->PostEditChangeChainProperty(ChainEvent);
        FTicker::GetCoreTicker().Tick(0.f);
    };
    SetHeight(4);
    TestTrue(TEXT("four columns are the template and three more"), Columns(4));
    TestTrue(TEXT("the top is two columns higher"),
        Tagged(TEXT("WallTo"))->GetRelativeLocation().Equals(TopAt + FVector(0, 0, 80), 0.01f));
    TestTrue(TEXT("the navigation box follows the top"),
        Tagged(TEXT("NavBoxTo"))->GetRelativeLocation().Equals(BoxAt + FVector(0, 0, 80), 0.01f));
    TestTrue(TEXT("the climbing collision spans the taller wall"),
        Tagged(TEXT("ClimbMesh"))->GetRelativeScale3D().Equals(FVector(1, 1, 5), 0.0001f));
    TestTrue(TEXT("the links span the taller wall"), Links(4));
    {
        // A save or an export sees the map's own values, and the preview's again after.
        FP4SuspendNativePreviews Out;
        TestEqual(TEXT("no preview piece while the previews are out"), P4BuildObjectPreviewPieces(Wall).Num(), 0);
        TestTrue(TEXT("the map's top while the previews are out"),
            Tagged(TEXT("WallTo"))->GetRelativeLocation().Equals(TopAt, 0.01f));
        TestTrue(TEXT("the map's climbing collision while the previews are out"),
            Tagged(TEXT("ClimbMesh"))->GetRelativeScale3D().Equals(ClimbScale, 0.0001f));
        TestFalse(TEXT("the map's own links while the previews are out, not the taller wall's"), Links(4));
        {
            // An export builds the level's navigation with the previews in again.
            FP4ResumeNativePreviews In;
            TestEqual(TEXT("the pieces are drawn while navigation is built inside an export"),
                P4BuildObjectPreviewPieces(Wall).Num(), 24);
            TestTrue(TEXT("the top is the taller wall's then"),
                Tagged(TEXT("WallTo"))->GetRelativeLocation().Equals(TopAt + FVector(0, 0, 80), 0.01f));
        }
        TestEqual(TEXT("and out again after the build"), P4BuildObjectPreviewPieces(Wall).Num(), 0);
        TestTrue(TEXT("the map's top again after the build"),
            Tagged(TEXT("WallTo"))->GetRelativeLocation().Equals(TopAt, 0.01f));
    }
    TestEqual(TEXT("the pieces come back with the previews"), P4BuildObjectPreviewPieces(Wall).Num(), 24);

    // No column: the template is hidden, as the game hides it; a height again shows it.
    SetHeight(0);
    TestEqual(TEXT("a wall of no columns has no preview piece"), P4BuildObjectPreviewPieces(Wall).Num(), 0);
    TestEqual(TEXT("a wall of no columns hides the template column"), Template().Num(), 0);
    SetHeight(Saved);
    TestEqual(TEXT("the template column is shown again"), Template().Num(), TemplatePieces);
    TestTrue(TEXT("the saved height draws the second column again"), Columns(2));
    TestTrue(TEXT("the saved height puts the top back"), Tagged(TEXT("WallTo"))->GetRelativeLocation().Equals(TopAt, 0.01f));
    return !HasAnyErrors();
}
#endif
