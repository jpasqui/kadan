#if P4_MAPKIT_TESTS
#include "P4ExportDriverTestShared.h"
#include "P4DandoriStage.h"
#include "P4ExportSelection.h"
#include "P4GameNavigationTestSupport.h"
#include "P4KadanCreatorReview.h"
#include "P4MaterialGameSettings.h"
#include "P4MaterialNotDrawn.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Materials/Material.h"
#include "MeshDescription.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"

namespace
{
// A level of the mod's in memory, registered as a saved one would be, removed again when the test ends.
struct FNotDrawnWorld
{
    UPackage* Package = nullptr;
    UWorld* World = nullptr;

    explicit FNotDrawnWorld(const FString& PackageName)
    {
        Package = CreatePackage(*PackageName);
        World = UWorld::CreateWorld(EWorldType::Editor, false, *FPackageName::GetShortName(PackageName), Package);
        if (!World)
            return;
        World->SetFlags(RF_Public | RF_Standalone);
        FAssetRegistryModule::AssetCreated(World);
    }
    ~FNotDrawnWorld()
    {
        if (World)
        {
            FAssetRegistryModule::AssetDeleted(World);
            World->DestroyWorld(false);
        }
        Package->ClearFlags(RF_Public | RF_Standalone);
        Package->SetDirtyFlag(false);
        Package->MarkPendingKill();
    }
};

// Registered as a creator's new asset would be, unless it stands in for one of the game's.
template <typename T>
T* MakeAsset(const FString& Package, TArray<UObject*>& Made, bool Register = true)
{
    T* Asset = NewObject<T>(CreatePackage(*Package), FName(*FPackageName::GetShortName(Package)),
        RF_Public | RF_Standalone);
    if (Register)
        FAssetRegistryModule::AssetCreated(Asset);
    Made.Add(Asset);
    return Asset;
}

// The test's assets leave the editor again: nothing of them is saved.
void Discard(const TArray<UObject*>& Made)
{
    for (UObject* Asset : Made)
    {
        if (!IsValid(Asset))
            continue;
        const IAssetRegistry& Registry =
            FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
        if (Registry.GetAssetByObjectPath(FName(*Asset->GetPathName())).IsValid())
            FAssetRegistryModule::AssetDeleted(Asset);
        UPackage* Package = Asset->GetOutermost();
        Package->SetDirtyFlag(false);
        TArray<UObject*> Objects;
        GetObjectsWithOuter(Package, Objects, true);
        for (UObject* Object : Objects)
        {
            Object->ClearFlags(RF_Public | RF_Standalone);
            Object->SetFlags(RF_Transient);
        }
        Package->SetFlags(RF_Transient);
    }
}

// A static mesh of one LOD with a triangle for each material slot.
UStaticMesh* MakeSlotsMesh(const FString& Package, int32 Slots, TArray<UObject*>& Made)
{
    UStaticMesh* Mesh = MakeAsset<UStaticMesh>(Package, Made);
    Mesh->AddSourceModel();
    FMeshDescription* Description = Mesh->CreateMeshDescription(0);
    FStaticMeshAttributes Attributes(*Description);
    Attributes.Register();
    auto Positions = Attributes.GetVertexPositions();
    auto Names = Attributes.GetPolygonGroupMaterialSlotNames();
    for (int32 Slot = 0; Slot < Slots; ++Slot)
    {
        const FName Name(*FString::Printf(TEXT("Part%d"), Slot));
        const FPolygonGroupID Group = Description->CreatePolygonGroup();
        Names[Group] = Name;
        TArray<FVertexInstanceID> Instances;
        const float X = Slot * 100.f;
        for (const FVector Point : {FVector(X, 0, 0), FVector(X, 100, 0), FVector(X + 100, 0, 0)})
        {
            const FVertexID Vertex = Description->CreateVertex();
            Positions[Vertex] = Point;
            Instances.Add(Description->CreateVertexInstance(Vertex));
        }
        Description->CreatePolygon(Group, Instances);
        Mesh->StaticMaterials.Add(FStaticMaterial(nullptr, Name, Name));
    }
    Mesh->CommitMeshDescription(0);
    Mesh->Build(true);
    return Mesh;
}

// Gives every other polygon of a mesh to a second material slot, so its one LOD draws with two.
bool SplitInTwo(UStaticMesh* Mesh)
{
    FMeshDescription* Description = Mesh->GetMeshDescription(0);
    if (!Description)
        return false;
    FStaticMeshAttributes Attributes(*Description);
    const FName Name(TEXT("Second"));
    const FPolygonGroupID Second = Description->CreatePolygonGroup();
    Attributes.GetPolygonGroupMaterialSlotNames()[Second] = Name;
    TArray<FPolygonID> Moved;
    int32 At = 0;
    for (const FPolygonID Polygon : Description->Polygons().GetElementIDs())
        if (At++ % 2)
            Moved.Add(Polygon);
    for (const FPolygonID Polygon : Moved)
        Description->SetPolygonPolygonGroup(Polygon, Second);
    Mesh->StaticMaterials.Add(FStaticMaterial(nullptr, Name, Name));
    Mesh->CommitMeshDescription(0);
    Mesh->Build(true);
    return Mesh->RenderData && Mesh->RenderData->LODResources.Num() &&
        Mesh->RenderData->LODResources[0].Sections.Num() == 2;
}

UStaticMeshComponent* Place(UWorld* World, const FString& Label, UStaticMesh* Mesh,
    const TArray<UMaterialInterface*>& Materials)
{
    AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>();
    if (!Actor)
        return nullptr;
    Actor->SetActorLabel(Label);
    UStaticMeshComponent* Component = Actor->GetStaticMeshComponent();
    Component->SetStaticMesh(Mesh);
    for (int32 Slot = 0; Slot < Materials.Num(); ++Slot)
        Component->SetMaterial(Slot, Materials[Slot]);
    return Component;
}
} // namespace

// What the list of what ships says of a creator's level and Blueprint, from the project's copy of each material: a mesh
// whose one LOD has a material on a GroundSoft master beside materials on a default-order master (as the game's
// _SoftOff copies are), the same mesh with one draw order, and a Blueprint's own. Both still ship. Nothing here needs
// the game.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4MaterialNotDrawnReviewTest, "P4MapKit.Kadan.MaterialNotDrawn",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4MaterialNotDrawnReviewTest::RunTest(const FString&)
{
    FP4ModDescriptor Mod;
    Mod.Id = TEXT("test.notdrawn");
    Mod.Name = TEXT("Not drawn");
    Mod.Version = TEXT("1.0.0");
    FP4ModNames Names;
    FString Error;
    if (!TestTrue(TEXT("The mod has its names: ") + Error, P4ModDerivedNames(Mod, Names, Error)))
        return false;
    const FString Root = Names.PackageRoot / (TEXT("NotDrawn") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
    TArray<UObject*> Made;
    ON_SCOPE_EXIT
    {
        Discard(Made);
    };
    UStaticMesh* Mesh = MakeSlotsMesh(Root / TEXT("SM_Beach"), 3, Made);
    if (!TestTrue(TEXT("The mesh has one LOD of three sections"),
            Mesh->RenderData && Mesh->RenderData->LODResources.Num() == 1 &&
                Mesh->RenderData->LODResources[0].Sections.Num() == 3))
        return false;
    UMaterial* SoftMaster = MakeAsset<UMaterial>(Root / TEXT("M_Ground_Soft"), Made);
    UMaterial* OpaqueMaster = MakeAsset<UMaterial>(Root / TEXT("M_Ground"), Made);
    UMaterial* BareMaster = MakeAsset<UMaterial>(Root / TEXT("M_Bare"), Made);
    UP4MaterialGameSettings::FindOrAdd(SoftMaster)->C4MaterialDrawOrder = C4MDO_GroundSoft;
    UP4MaterialGameSettings::FindOrAdd(OpaqueMaster);
    const auto Instance = [&](const TCHAR* Name, UMaterialInterface* Parent)
    {
        UMaterialInstanceConstant* Made1 = MakeAsset<UMaterialInstanceConstant>(Root / Name, Made);
        Made1->SetParentEditorOnly(Parent);
        return Made1;
    };
    UMaterialInstanceConstant* Sand = Instance(TEXT("MI_Sand"), SoftMaster);
    UMaterialInstanceConstant* Wet = Instance(TEXT("MI_Wet"), Sand);
    UMaterialInstanceConstant* SoftOff = Instance(TEXT("MI_Sand_SoftOff"), OpaqueMaster);
    UMaterialInstanceConstant* Rock = Instance(TEXT("MI_Rock"), OpaqueMaster);
    UMaterialInstanceConstant* Bare = Instance(TEXT("MI_Bare"), BareMaster);
    const FString SandName = Sand->GetOutermost()->GetName(), SoftOffName = SoftOff->GetOutermost()->GetName(),
                  MeshName = Mesh->GetOutermost()->GetName();

    FNotDrawnWorld Level(Root / TEXT("Beach_P"));
    if (!TestNotNull(TEXT("The level is made"), Level.World))
        return false;
    UStaticMeshComponent* Beach = Place(Level.World, TEXT("Beach"), Mesh, {SoftOff, Rock, Sand});
    if (!TestNotNull(TEXT("The mesh is placed"), Beach))
        return false;
    const auto Review = [&]() { return FP4MaterialNotDrawn::ReviewNote(Level.World); };
    const auto Use = [&](UMaterialInterface* A, UMaterialInterface* B, UMaterialInterface* C)
    {
        Beach->SetMaterial(0, A);
        Beach->SetMaterial(1, B);
        Beach->SetMaterial(2, C);
        return Review();
    };

    FString Seen = Review();
    TestTrue(TEXT("The note names the slots the game leaves out, the actor and the component: ") + Seen,
        Seen.StartsWith(TEXT("The game will not draw material slots 0 (Part0) and 1 (Part1) of Beach's ")
                        TEXT("component StaticMeshComponent0. ")));
    TestTrue(TEXT("It names the LOD, the mesh and the GroundSoft slot: ") + Seen,
        Seen.Contains(TEXT("In LOD 0 of its mesh ") + MeshName + TEXT(", slot 2 (Part2) uses ") + SandName +
            TEXT(", whose draw order is GroundSoft, and those slots' materials have another draw order.")));
    TestTrue(TEXT("It names the GroundSoft instance beside a _SoftOff one: ") + Seen,
        Seen.EndsWith(TEXT("Give those slots GroundSoft materials too (") + SandName + TEXT(" in place of ") +
            SoftOffName + TEXT("), or move those slots to a mesh of their own.")));
    const FP4ExportAvailability Ships = P4ExportAssetAvailability(Level.World, Mod);
    TestEqual(TEXT("The level ships all the same: ") + Ships.Reason, Ships.Route, EP4ExportAssetRoute::CreatorLevel);
    {
        // The list of what ships keeps the level and says it on the level's row.
        const FString LevelName = Level.World->GetOutermost()->GetName();
        FP4ExportSelectionPreview Selection;
        FP4ExportSelectionRow Row;
        Row.Package = LevelName;
        Row.Disposition = EP4ExportDisposition::CreatorPackage;
        Selection.Rows.Add(Row);
        const FP4KadanCreatorReview Reviewed = P4ReviewCreatorSelection(Mod, Selection, nullptr);
        const FP4ExportSelectionRow* Shown = Reviewed.Rows.FindByPredicate(
            [&](const FP4ExportSelectionRow& One) { return One.Package == LevelName; });
        TestTrue(TEXT("The level's row ships and ends with the note: ") + (Shown ? Shown->Reason : FString()),
            Shown && Shown->Disposition == EP4ExportDisposition::CreatorPackage && !Shown->Reason.StartsWith(Seen) &&
                Shown->Reason.EndsWith(TEXT(" ") + Seen));
        TestFalse(TEXT("Nothing about it blocks the export"),
            Reviewed.Blockers.ContainsByPredicate(
                [](const FString& Blocker) { return Blocker.Contains(TEXT("will not draw")); }));
    }

    Seen = Use(SoftOff, SoftOff, Wet);
    TestTrue(TEXT("When every slot left out has one, the note says to use it. A child of a GroundSoft instance is ")
             TEXT("GroundSoft too: ") + Seen,
        Seen.EndsWith(TEXT("Use ") + SandName + TEXT(" in place of ") + SoftOffName +
            TEXT(", or move those slots to a mesh of their own.")));
    Seen = Use(Sand, SoftOff, Wet);
    TestTrue(TEXT("One slot left out: ") + Seen,
        Seen.StartsWith(TEXT("The game will not draw material slot 1 (Part1) of Beach's component ")) &&
            Seen.Contains(TEXT("slot 0 (Part0) uses ") + SandName));

    Seen = Use(SoftOff, Rock, SoftOff);
    TestTrue(TEXT("A mesh of default-order materials alone gets no note, _SoftOff ones too: ") + Seen, Seen.IsEmpty());
    Seen = Use(Sand, Wet, Sand);
    TestTrue(TEXT("A mesh of GroundSoft materials alone gets no note: ") + Seen, Seen.IsEmpty());
    Seen = Use(Bare, Rock, Sand);
    TestTrue(TEXT("A master the project holds no settings for is left to export: ") + Seen, Seen.IsEmpty());
    UP4MaterialGameSettings::FindOrAdd(SoftMaster)->C4MaterialDrawOrder = C4MDO_Default;
    Seen = Use(SoftOff, Rock, Sand);
    TestTrue(TEXT("With the master's draw order at its default, there is no note: ") + Seen, Seen.IsEmpty());
    UP4MaterialGameSettings::FindOrAdd(SoftMaster)->C4MaterialDrawOrder = C4MDO_GroundSoft;

    // A component Blueprint whose defaults mix them has the note under its own name, and a level component that keeps
    // the Blueprint's mesh and materials is the Blueprint's to fix.
    UPackage* ClassPackage = CreatePackage(*(Root / TEXT("BPC_Beach")));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(UStaticMeshComponent::StaticClass(), ClassPackage,
        TEXT("BPC_Beach"), BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!TestTrue(TEXT("The Blueprint is made"), Blueprint && Blueprint->GeneratedClass))
        return false;
    FAssetRegistryModule::AssetCreated(Blueprint);
    Made.Add(Blueprint);
    UStaticMeshComponent* Defaults = CastChecked<UStaticMeshComponent>(Blueprint->GeneratedClass->GetDefaultObject());
    FindFProperty<FObjectProperty>(UStaticMeshComponent::StaticClass(), TEXT("StaticMesh"))
        ->SetObjectPropertyValue_InContainer(Defaults, Mesh);
    Defaults->OverrideMaterials = {SoftOff, Rock, Sand};
    // A new component takes these from the class as one of a compiled Blueprint does.
    CastChecked<UBlueprintGeneratedClass>(Blueprint->GeneratedClass)->UpdateCustomPropertyListForPostConstruction();
    const FString Class = FP4MaterialNotDrawn::ReviewNote(Blueprint);
    TestTrue(TEXT("The Blueprint's note names its component: ") + Class,
        Class.StartsWith(
            TEXT("The game will not draw material slots 0 (Part0) and 1 (Part1) of component BPC_Beach. ")));
    const FP4ExportAvailability ClassShips = P4ExportAssetAvailability(Blueprint, Mod);
    TestEqual(TEXT("The Blueprint ships all the same: ") + ClassShips.Reason, ClassShips.Route,
        EP4ExportAssetRoute::CreatorBlueprint);
    Use(Sand, Wet, Sand);
    AActor* Holder = Beach->GetOwner();
    UStaticMeshComponent* FromClass = NewObject<UStaticMeshComponent>(Holder, Blueprint->GeneratedClass, TEXT("Shore"));
    FromClass->SetupAttachment(Holder->GetRootComponent());
    Holder->AddInstanceComponent(FromClass);
    FromClass->RegisterComponent();
    if (!TestTrue(TEXT("The level's component starts with its Blueprint's mesh and materials"),
            FromClass->GetStaticMesh() == Mesh && FromClass->GetMaterial(0) == SoftOff &&
                FromClass->GetMaterial(1) == Rock && FromClass->GetMaterial(2) == Sand))
        return false;
    Seen = Review();
    TestTrue(TEXT("A component that keeps its Blueprint's mesh and materials is not the level's: ") + Seen,
        Seen.IsEmpty());
    FromClass->SetMaterial(1, SoftOff);
    Seen = Review();
    TestTrue(TEXT("One the level changes is: ") + Seen, Seen.Contains(TEXT(" of Beach's component Shore. ")));
    return !HasAnyErrors();
}

// The export of a Dandori stage whose cube draws one slot with the game's MI_stg_Area003_G_Ground60_SoftOff and the
// other with its MI_stg_Area003_G_Ground60. The stage ships, and the export's notes say which slot the game will not
// draw and which instance to use in place of which. The export reads the game's own cooked materials, so stand-ins
// at their paths with no parent get the same note as imports.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4ExportMaterialNotDrawnTest, "P4MapKit.Export.MaterialNotDrawn",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4ExportMaterialNotDrawnTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    FP4ExportModRequest RequestData;
    FP4ModNames Names;
    if (!Request(*this, TEXT("test.notdrawnexport"), TEXT("Not drawn export"), RequestData, Names))
        return false;
    FP4ExportGameInventory Inventory;
    FString Error;
    if (!TestTrue(TEXT("The game's packages are listed: ") + Error,
            P4ReadExportGameInventory(RequestData.Tools, RequestData.GamePaksDirectory, RequestData.WorkDirectory,
                Inventory, Error)))
        return false;
    FString SoftOffName;
    for (const TPair<uint64, FName>& Package : Inventory.PackageIds())
        if (Package.Value.ToString().EndsWith(TEXT("/MI_stg_Area003_G_Ground60_SoftOff")))
            SoftOffName = Package.Value.ToString();
    if (!TestFalse(TEXT("The game has MI_stg_Area003_G_Ground60_SoftOff"), SoftOffName.IsEmpty()))
        return false;
    const FString PlainName = SoftOffName.LeftChop(FString(TEXT("_SoftOff")).Len());
    AddInfo(TEXT("The game's instance: ") + SoftOffName);
    if (!TestTrue(TEXT("The game has the plain instance beside it: ") + PlainName,
            Inventory.Contains(FName(*PlainName))))
        return false;

    // The project's import of each when it has one, otherwise a stand-in that only names the game's package.
    TArray<UObject*> Made;
    ON_SCOPE_EXIT
    {
        Discard(Made);
    };
    const auto GameInstance = [&](const FString& Name)
    {
        UMaterialInstanceConstant* Found =
            LoadObject<UMaterialInstanceConstant>(nullptr, *ObjectPathOf(Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
        AddInfo(Name + (Found ? TEXT(": the project has an import of it.")
                              : TEXT(": the project has no import of it, so a stand-in names the game's package.")));
        return Found ? Found : MakeAsset<UMaterialInstanceConstant>(Name, Made, false);
    };
    UMaterialInstanceConstant* SoftOff = GameInstance(SoftOffName);
    UMaterialInstanceConstant* Plain = GameInstance(PlainName);

    const FString WorldName = Names.PackageRoot / TEXT("Stages/Beach_P");
    const FString PlayerName = Names.PackageRoot / TEXT("Stages/Beach_Player");
    FNotDrawnWorld Level(WorldName);
    FNotDrawnWorld Player(PlayerName);
    if (!TestTrue(TEXT("The stage's levels are created"), Level.World && Player.World))
        return false;
    P4GameNavigationTest::FAgents GameAgents;
    if (!P4GameNavigationTest::Build(*this, Level.World))
        return false;
    ULevelStreamingAlwaysLoaded* Streaming =
        NewObject<ULevelStreamingAlwaysLoaded>(Level.World, NAME_None, RF_Transactional);
    Streaming->SetWorldAssetByPackageName(FName(*PlayerName));
    Level.World->AddStreamingLevel(Streaming);
    TStrongObjectPtr<UStaticMesh> Cube(
        Cast<UStaticMesh>(ImportOwn(*this, Names.PackageRoot, TEXT("SM_BeachCube"), true)));
    if (!TestTrue(TEXT("The creator cube is imported"), Cube.IsValid()))
        return false;
    Made.Add(Cube.Get());
    if (!TestTrue(TEXT("The cube's one LOD draws with two material slots"), SplitInTwo(Cube.Get())))
        return false;
    if (!TestNotNull(TEXT("The cube is placed"), Place(Level.World, TEXT("BeachCube"), Cube.Get(), {SoftOff, Plain})))
        return false;

    const FString FormName = Names.PackageRoot / TEXT("Stages/DS_Beach");
    UP4DandoriStage* Form = MakeAsset<UP4DandoriStage>(FormName, Made);
    Form->Menu = EP4DandoriMenu::TitleBattle;
    Form->ShortName = TEXT("beach");
    Form->DisplayName = TEXT("Beach");
    Form->Level = Level.World;
    FP4ExportRoot Root;
    Root.Path = FormName;
    RequestData.Roots.Add(Root);
    FP4ExportModResult Exported;
    if (!TestTrue(TEXT("The stage exports with the mesh as it is"), P4ExportMod(RequestData, Exported, Error)))
    {
        AddError(Error);
        for (const FString& Refused : Exported.Refused)
            AddError(Refused);
        return false;
    }
    const FString* Note = Exported.Told.FindByPredicate(
        [](const FString& Told) { return Told.Contains(TEXT("he game will not draw material slot")); });
    if (!TestNotNull(TEXT("The export's notes say what the game will not draw"), Note))
        return false;
    AddInfo(TEXT("The note: ") + *Note);
    TestTrue(TEXT("It names the level, the slot the game leaves out, the actor and the component: ") + *Note,
        Note->StartsWith(TEXT("Beach_P: the game will not draw material slot 0")) &&
            Note->Contains(TEXT(" of BeachCube's component StaticMeshComponent0. ")));
    TestTrue(TEXT("It names the slot whose material the game's files say is GroundSoft: ") + *Note,
        Note->Contains(TEXT(" uses ") + PlainName + TEXT(", whose draw order is GroundSoft, ")));
    TestTrue(TEXT("It says which of the game's instances to use: ") + *Note,
        Note->EndsWith(TEXT("Use ") + PlainName + TEXT(" in place of ") + SoftOffName +
            TEXT(", or move that slot to a mesh of its own.")));
    TestTrue(TEXT("The stage's level ships"), Exported.Packages.Contains(WorldName));

    return !HasAnyErrors();
}
#endif
