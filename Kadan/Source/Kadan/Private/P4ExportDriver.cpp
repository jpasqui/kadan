// The mod export: one run of FP4ExportRun, its steps in order up to the cook of the creator's packages.

#include "P4ExportInternal.h"
#include "UObject/UObjectHash.h"
#include "P4GameBuild.h"
#include "P4KadanImport.h"
#include "P4KadanSourceCatalog.h"
#include "P4GameMaterialUsage.h"
#include "P4MaterialNotDrawn.h"
#include "P4CreatorSurfaceAdvice.h"
#include "P4BuildObjectPreview.h"
#include "P4GateWallPreview.h"
#include "P4NativeConstructionPreview.h"
#include "P4KadanReadOnly.h"
#include "P4MapKitCore/new_area.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/LevelStreaming.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/VolumeTexture.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/ScopeExit.h"

using namespace P4Export;

bool P4ExportModWithReview(const FP4ExportModRequest& Request, const FP4ExportGameInventory* ReviewedInventory,
    const FP4ExportSelectionPreview* ReviewedSelection, FP4ExportModResult& Out, FString& Error)
{
    // The export reads the map as it is, without what the editor previews of the game's native classes,
    // and without internal cook/preview bookkeeping falsely marking game Blueprints as edited.
    P4Kadan::FSuppressBlueprintEditTracking SuppressBpEdits;
    FP4SuspendNativePreviews Previews;
    FP4ExportRun Run(Request, Out, Error, ReviewedInventory, ReviewedSelection);
    return Run.Execute();
}

bool P4ExportMod(const FP4ExportModRequest& Request, FP4ExportModResult& Out, FString& Error)
{
    return P4ExportModWithReview(Request, nullptr, nullptr, Out, Error);
}

FP4ExportRun::FP4ExportRun(const FP4ExportModRequest& InRequest, FP4ExportModResult& InOut, FString& InError,
    const FP4ExportGameInventory* InReviewedInventory, const FP4ExportSelectionPreview* InReviewedSelection)
    : Request(InRequest), ReviewedInventory(InReviewedInventory), ReviewedSelection(InReviewedSelection), Out(InOut),
      Error(InError)
{}

bool FP4ExportRun::Execute()
{
    using FStep = bool (FP4ExportRun::*)();
    static const FStep Steps[] = {&FP4ExportRun::Review, &FP4ExportRun::ReadDeclarations, &FP4ExportRun::ReadLevelEdits,
        &FP4ExportRun::BuildPlacementLists, &FP4ExportRun::BuildDestinations,
        &FP4ExportRun::PreflightCreatorReferences, &FP4ExportRun::TellMaterialsNotDrawn,
        &FP4ExportRun::PrepareWorkFolders,
        &FP4ExportRun::StageMaterials, &FP4ExportRun::BuildNavigation, &FP4ExportRun::ChooseLightingMap,
        &FP4ExportRun::TellGameMaterialUsage, &FP4ExportRun::ExportAddedLevels, &FP4ExportRun::BuildLighting,
        &FP4ExportRun::CookPlacementLists, &FP4ExportRun::CookDestinations, &FP4ExportRun::CookWholeLevels,
        &FP4ExportRun::CookNativePlacements, &FP4ExportRun::CookNativeTables,
        &FP4ExportRun::CookOwnPackages, &FP4ExportRun::AddDestinationMaps,
        &FP4ExportRun::WriteManifest, &FP4ExportRun::PackContainer,
        &FP4ExportRun::WritePreparedFiles, &FP4ExportRun::Publish};
    for (const FStep Step : Steps)
    {
        // Between steps the progress window repaints and a cancel the creator asked for takes effect.
        if (!P4ContinueExport(Error))
            return Fail(Error);
        if (!(this->*Step)())
            return false;
    }
    return true;
}

bool FP4ExportRun::Fail(const FString& Problem)
{
    Error = Problem;
    Result.Refused.Add(Problem);
    Out = MoveTemp(Result);
    return false;
}

bool FP4ExportRun::Review()
{
    if (!IsInGameThread() || !GEditor)
        return Fail(TEXT("Mod export requires the editor thread"));
    if (!P4ReportExportStage(EP4ExportStage::Review, Request.Mod.Id, Error))
    {
        return Fail(Error);
    }
    if (!P4ModDerivedNames(Request.Mod, Names, Error) || !SafeIdLeaf(Request.Mod.Id))
        return Fail(Error.IsEmpty() ? TEXT("Mod ID is a reserved output filename") : Error);
    if (Request.PreparePreviewPackages && !Request.PreviewOnly)
        return Fail(TEXT("Private preview package preparation cannot run in an ordinary mod export."));
    if (Request.PreviewOnly &&
        (!Request.PreviewWorldObjectPath.StartsWith(Names.PackageRoot + TEXT("/"), ESearchCase::CaseSensitive) ||
            (!Request.PreparePreviewPackages && !FindObject<UWorld>(nullptr, *Request.PreviewWorldObjectPath))))
        return Fail(TEXT("Private preview export requires its generated world in this preview namespace."));
    if (Request.ProjectDirectory.IsEmpty() || Request.OutputDirectory.IsEmpty() || Request.WorkDirectory.IsEmpty())
        return Fail(TEXT("Project, output and private work directories are required"));
    FP4ModDescriptor Persisted;
    if (!P4ReadModDescriptor(Request.ProjectDirectory, Request.Mod.Id, Persisted, Error) ||
        Persisted.Name != Request.Mod.Name || Persisted.Version != Request.Mod.Version)
        return Fail(TEXT("Export needs the current persisted project mod descriptor"));
    const FString Unsupported = P4GameBuildUnsupported(Request.GamePaksDirectory);
    if (!Unsupported.IsEmpty())
        return Fail(Unsupported);
    if (ReviewedInventory && ReviewedInventory->IsValid() && ReviewedSelection)
    {
        Inventory = *ReviewedInventory;
        Preview = *ReviewedSelection;
    }
    else
    {
        if (!P4ReadExportGameInventory(Request.Tools, Request.GamePaksDirectory, Request.WorkDirectory, Inventory, Error))
            return Fail(Error);
        if (!P4PreviewExportSelection(Request.Mod, Request.Roots, Inventory, {}, Preview, Error))
            return Fail(Error);
    }
    if (Preview.Refused.Num())
    {
        Result.Refused = Preview.Refused;
        Out = MoveTemp(Result);
        Error = TEXT("Selection has refused packages");
        return false;
    }
    if (!Preview.CookCandidates.Num() && !Preview.GameEditCandidates.Num() && !Preview.TableEditCandidates.Num())
    {
        if (!Inventory.Contains(FName(*Request.MapPackage)))
            return Fail(TEXT("Unchanged levels must target an actual original game map"));
        if (!P4ValidateUnchangedMapSelection(
                Request.Mod, Preview, LoadObject<UWorld>(nullptr, *P4ObjectPathOf(Request.MapPackage)), Error))
            return Fail(Error);
    }
    return true;
}

bool FP4ExportRun::ReadDeclarations()
{
    TSet<FString> ContentNames;
    TArray<const UP4DandoriStage*> Stages;
    TArray<const UP4NewArea*> Areas;
    TArray<const UP4NewCave*> Caves;
    for (const FString& Package : Preview.CookCandidates)
    {
        UObject* Asset = LoadObject<UObject>(nullptr, *P4ObjectPathOf(Package));
        if (const UP4NewCave* CaveForm = Cast<UP4NewCave>(Asset))
        {
            Caves.Add(CaveForm);
            StageDefinitions.Add(Package);
            continue;
        }
        if (const UP4DandoriStage* StageForm = Cast<UP4DandoriStage>(Asset))
        {
            Stages.Add(StageForm);
            StageDefinitions.Add(Package);
            continue;
        }
        if (const UP4NewArea* AreaForm = Cast<UP4NewArea>(Asset))
        {
            Areas.Add(AreaForm);
            StageDefinitions.Add(Package);
            continue;
        }
        const UP4AddedContent* Definition = Cast<UP4AddedContent>(Asset);
        if (!Definition)
            continue;
        TSharedPtr<FJsonObject> Declaration;
        if (!P4AddedContentDeclaration(Definition, Names.PackageRoot, Declaration, Error))
            return Fail(Error);
        const TCHAR* Group = Definition->Kind == EP4AddedContentKind::Treasure ? TEXT("treasures") : TEXT("creatures");
        if (!Content->HasField(Group))
            Content->SetObjectField(Group, MakeShared<FJsonObject>());
        auto Declarations = Content->GetObjectField(Group);
        if (ContentNames.Contains(Definition->ShortName))
            return Fail(TEXT("Two declarations use the same new kind name."));
        ContentNames.Add(Definition->ShortName);
        Declarations->SetObjectField(Definition->ShortName, Declaration);
        if (ContentClasses.Contains(Declaration->GetStringField(TEXT("class"))))
            return Fail(TEXT("Give each new kind a Blueprint child class of its own."));
        ContentClasses.Add(Declaration->GetStringField(TEXT("class")));
        ContentDefinitions.Add(Package);
    }
    if (Stages.Num())
    {
        // A stage's level and the sublevels it streams ship whole, beside the stage's generated assets. No game map
        // loads them: the stage's floor scene opens its level.
        if (!P4DandoriStageSection(Stages, Request.Mod, NewStages, StagePlans, Error))
            return Fail(Error);
        StageForms = Stages;
        for (const FP4DandoriStagePlan& Plan : StagePlans)
        {
            DestinationLevels.Add(Plan.World);
            DestinationWorlds.Add(Plan.World);
            DestinationLevels.Append(Plan.Sublevels);
        }
    }
    if (Areas.Num())
    {
        // Each build's level and its sublevels ship whole. The build's scene opens its level; no game map loads it.
        if (!P4NewAreaSection(Areas, Request.Mod, NewMaps, AreaPlans, Error))
            return Fail(Error);
        for (const FP4NewAreaPlan& Plan : AreaPlans)
            for (const FP4NewAreaBuild& Build : Plan.Builds)
            {
                DestinationLevels.Add(Build.World);
                DestinationWorlds.Add(Build.World);
                if (Plan.bOlimar)
                    OlimarWorlds.Add(Build.World);
                DestinationLevels.Append(Build.Sublevels);
            }
        int32 WithNights = 0;
        for (const FP4NewAreaPlan& Plan : AreaPlans)
            WithNights += Plan.Nights.Num() ? 1 : 0;
        if (WithNights > int32(P4MapKit::NewArea::kNightAreas))
            Result.Told.Add(FString::Printf(
                TEXT("%d of the mod's areas have Night Expeditions. Tsuchi currently runs four such areas at once and refuses the others."),
                WithNights));
    }
    if (Caves.Num() && !ReadCaves(Caves))
        return false;
    for (const FString& Package : Preview.TableEditCandidates)
    {
        UDataTable* Table = LoadObject<UDataTable>(nullptr, *P4ObjectPathOf(Package));
        TSharedPtr<FJsonObject> Changes;
        if (!P4ExportTableChanges(Table, Request.Mod.Id, Changes, Error))
            return Fail(Package + TEXT(" cannot be exported. ") + Error);
        if (Changes->Values.Num())
            Tables->SetObjectField(P4ObjectPathOf(Package), Changes);
    }
    // The quests that open the areas, beside the creator's own changes to the game's quest table. A quest names its
    // area by the map's ID, which only Tsuchi turns into the area's number, so a mod cooked without Tsuchi has none:
    // it would otherwise ship the whole quest table for a row the game cannot use.
    for (const FP4NewAreaPlan& Plan : AreaPlans)
    {
        if (!Plan.Quests.Num() || Request.Native)
            continue;
        const FString QuestTable = P4NewAreaQuestTablePath();
        TSharedPtr<FJsonObject> Rows = Tables->HasTypedField<EJson::Object>(QuestTable)
            ? Tables->GetObjectField(QuestTable)
            : MakeShared<FJsonObject>();
        for (const FP4NewAreaQuest& Quest : Plan.Quests)
        {
            TSharedPtr<FJsonObject> Row;
            if (Rows->HasField(Quest.Row) ||
                !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Quest.Json), Row,
                    FJsonSerializer::EFlags::StoreNumbersAsStrings) ||
                !Row.IsValid())
                return Fail(TEXT("The quest that opens the area ") + Plan.Id + TEXT(" could not be written as ") + Quest.Row);
            Rows->SetObjectField(Quest.Row, Row);
            Result.Told.Add(FString::Printf(
                TEXT("The area %s opens through the quest %s, which Tsuchi adds on game version 1.1.1 only."), *Plan.Id,
                *Quest.Row));
        }
        Tables->SetObjectField(QuestTable, Rows);
    }
    return true;
}

bool FP4ExportRun::ReadCaves(const TArray<const UP4NewCave*>& Caves)
{
    // Each floor's level and its sublevels ship whole; the floor's scene opens its level. Its gameplay objects go into a
    // placement list of the floor's own, as an area's do: Tsuchi gives a "maps" entry's lists in story caves too.
    if (!P4NewCaveSection(Caves, Request.Mod, NewCaves, CavePlans, Error))
        return Fail(Error);
    for (const FP4NewCavePlan& Plan : CavePlans)
    {
        for (const FP4NewCaveFloor& Floor : Plan.Floors)
        {
            DestinationLevels.Add(Floor.World);
            DestinationWorlds.Add(Floor.World);
            DestinationLevels.Append(Floor.Sublevels);
        }
        // Point each floor's unset GDownPortal holes at the next floor for the rest of the export run,
        // preserving any custom ToLevelName authored by the creator.
        for (int32 Index = 0; Index < Plan.Floors.Num(); ++Index)
        {
            const FP4NewCaveFloor& Floor = Plan.Floors[Index];
            const bool Last = Index + 1 == Plan.Floors.Num();
            int32 Holes = 0;
            TArray<FString> Levels{Floor.World};
            Levels.Append(Floor.Sublevels);
            for (const FString& Package : Levels)
            {
                const UWorld* Level = LoadObject<UWorld>(nullptr, *P4ObjectPathOf(Package), nullptr, LOAD_NoWarn | LOAD_Quiet);
                if (Level && Level->PersistentLevel)
                    for (AActor* Actor : Level->PersistentLevel->Actors)
                        if (IsValid(Actor) && P4IsDownPortal(Actor))
                        {
                            ++Holes;
                            if (!Last)
                                Portals.PointIfUnset(Actor, FName(*Plan.Floors[Index + 1].Key));
                        }
            }
            if (!Last && !Holes)
                Result.Told.Add(FString::Printf(
                    TEXT("%s has no hole down to the next floor of its cave. Place a GDownPortal in it."),
                    *FPackageName::GetShortName(Floor.World)));
            else if (Last && Holes)
                Result.Told.Add(FString::Printf(
                    TEXT("%s is the last floor of its cave, and its hole leads nowhere. Remove it, or add a floor."),
                    *FPackageName::GetShortName(Floor.World)));
        }
    }
    // Tell the creator of each cave that no placed portal in the mod leads into. Looked for once every cave's floors
    // are listed above: the way into one cave may be on a floor of another.
    TSet<FName> FirstFloors;
    for (const FP4NewCavePlan& Plan : CavePlans)
        if (Plan.Floors.Num())
            FirstFloors.Add(FName(*Plan.Floors[0].Key));
    TSet<FString> SearchLevels;
    for (const FString& Level : DestinationLevels)
        SearchLevels.Add(Level);
    for (const FString& Level : Preview.GameEditCandidates)
        SearchLevels.Add(Level);
    TSet<FName> Entered;
    for (const FString& Package : SearchLevels)
    {
        if (Entered.Num() == FirstFloors.Num())
            break;
        const UWorld* Level = LoadObject<UWorld>(nullptr, *P4ObjectPathOf(Package), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (!Level || !Level->PersistentLevel)
            continue;
        for (AActor* Actor : Level->PersistentLevel->Actors)
        {
            UActorComponent* Trigger = IsValid(Actor) ? P4PortalTrigger(Actor) : nullptr;
            const FNameProperty* To =
                Trigger ? FindFProperty<FNameProperty>(Trigger->GetClass(), TEXT("ToLevelName")) : nullptr;
            if (To && FirstFloors.Contains(To->GetPropertyValue_InContainer(Trigger)))
                Entered.Add(To->GetPropertyValue_InContainer(Trigger));
        }
    }
    for (const FP4NewCavePlan& Plan : CavePlans)
        if (Plan.Floors.Num() && !Entered.Contains(FName(*Plan.Floors[0].Key)))
            Result.Told.Add(FString::Printf(
                TEXT("No portal in this mod leads to %s (first floor of cave %s). Set an entrance's PortalTrigger To Level Name to %s so players can enter it."),
                *Plan.Floors[0].Key, *Plan.Id, *Plan.Floors[0].Key));
    return true;
}

bool FP4ExportRun::ReadLevelEdits()
{
    if (!P4GroupExportMaps(Preview.GameEditCandidates, Inventory, Request.MapPackage, Groups, Error))
        return Fail(Error);
    Maps.resize(Groups.Num());
    // The rows of the game's placement lists of each edited map, read from the game's files once per map.
    TMap<FString, TArray<FP4GamePlacementRow>> GameRows;
    for (int32 Index = 0; Index < Groups.Num(); ++Index)
    {
        Maps[Index].Package = TCHAR_TO_UTF8(*Groups[Index].Map);
        for (const FString& Package : Groups[Index].Levels)
        {
            UWorld* World = LoadObject<UWorld>(nullptr, *P4ObjectPathOf(Package));
            FLevelEdit Edit;
            Edit.MapIndex = Index;
            if (Request.WholeLevels || Request.Native)
            {
                if (!World)
                    return Fail(TEXT("Selected original World could not be loaded"));
                // Nothing is translated, and what is walked on can be anything in the level.
                Edit.World = World;
                Edit.Package = Package;
                Edit.Level = Package;
                // Without Tsuchi nothing swaps a map's navigation: the level keeps the navigation it holds.
                Edit.Navigation = !Request.Native;
                Edit.NavigationWhy = TEXT("The whole level");
                // The level keeps the game's built lighting only while nothing drawn with it changed. A mesh added
                // to it or a lit actor of the game's moved, changed or taken out has no baked lighting there (it
                // draws black in a cave), so the map's lighting is built again with the level as it is and ships
                // with it. Gameplay objects the game builds from placement lists update those placement lists
                // (through Tsuchi's PlacementChanges/Placements when WholeLevels, or by patching the stock AP_*
                // assets directly when Native/Without Tsuchi) and leave the level's lighting as it is.
                {
                    const FP4LevelChangesResult Changes = P4AnalyzeOriginalLevelChanges(World);
                    const FString ListFolder = P4MapPlacementFolder(Request.ExtractedGameDirectory, Package);
                    const bool NeedsRows = Changes.IsValid() &&
                        (Changes.Moved.Num() || Changes.OtherChanged.Num() || Changes.Removed.Num() ||
                            Changes.LitByGame.Num());
                    if (NeedsRows && !ListFolder.IsEmpty() && !GameRows.Contains(ListFolder))
                    {
                        TArray<FP4GamePlacementRow> Rows;
                        if (!P4ReadGamePlacementLists(ListFolder, Rows, Error))
                            return Fail(TEXT("The game's placement lists of ") + Groups[Index].Map +
                                TEXT(" could not be read (") + Error + TEXT(")."));
                        GameRows.Add(ListFolder, MoveTemp(Rows));
                    }
                    TArray<AActor*> Gameplay;
                    if (World->PersistentLevel)
                        for (AActor* Actor : World->PersistentLevel->Actors)
                            if (P4IsGameplayActor(Actor))
                                Gameplay.Add(Actor);
                    const FP4PlaceInMap InLevel(Gameplay, FString());
                    if (!WholeLevelPlacements(World, Changes, Maps[Index], Edit, Error,
                            ListFolder.IsEmpty() ? nullptr : GameRows.Find(ListFolder)))
                        return Fail(Error);
                    Result.GameRowEdits.Append(Edit.RowEdits);
                    Result.Told.Append(Edit.Told);
                    // Gameplay actors placed inside a non-auto-loaded LevelStreamingDynamic sublevel (Objects, Teki,
                    // NPC, etc.) stay in the cooked .umap just like stock maps; actors placed directly in an
                    // AlwaysLoaded level (_P, GameArea, etc.) are left out of the cooked .umap so they do not spawn twice.
                    if (Edit.Placed.Num())
                    {
                        bool bDynamicSublevel = false;
                        if (Package != Groups[Index].Map)
                        {
                            if (UWorld* MapWorld = LoadObject<UWorld>(
                                    nullptr, *P4ObjectPathOf(Groups[Index].Map), nullptr, LOAD_NoWarn | LOAD_Quiet))
                            {
                                for (const ULevelStreaming* Streaming : MapWorld->GetStreamingLevels())
                                {
                                    const ULevelStreamingDynamic* Dynamic = Cast<ULevelStreamingDynamic>(Streaming);
                                    if (Dynamic && Dynamic->GetWorldAssetPackageName() == Package &&
                                        !Dynamic->bInitiallyLoaded && !Dynamic->ShouldBeLoaded())
                                    {
                                        bDynamicSublevel = true;
                                        break;
                                    }
                                }
                            }
                        }
                        if (!bDynamicSublevel && World->PersistentLevel)
                        {
                            TSet<const AActor*> PlacedSet;
                            for (AActor* Actor : Edit.Placed)
                            {
                                PlacedSet.Add(Actor);
                                LeftOutOfCook.FindOrAdd(Package).Add(Actor);
                            }
                            for (AActor* Actor : World->PersistentLevel->Actors)
                            {
                                if (!IsValid(Actor))
                                    continue;
                                const AActor* Top = Actor;
                                while (const AActor* Parent = Top->GetParentActor())
                                    Top = Parent;
                                if (Top != Actor && PlacedSet.Contains(Top))
                                    LeftOutOfCook.FindOrAdd(Package).Add(Actor);
                            }
                        }
                    }
                }
                // The creator's assets the level names (an added cube's mesh, the materials set on it), so they
                // are staged and cooked as an added actor's would be.
                TArray<UObject*> Objects, Referenced;
                GetObjectsWithPackage(World->GetOutermost(), Objects, true);
                FReferenceFinder Finder(Referenced, nullptr, false, true, false, true);
                for (UObject* Object : Objects)
                    Finder.FindReferences(Object);
                for (UObject* Object : Referenced)
                {
                    const FString Referred = Object ? Object->GetOutermost()->GetName() : FString();
                    if (!Referred.IsEmpty() && Referred != Package && !Inventory.Contains(FName(*Referred)) &&
                        P4IsContentPackage(Referred) && FPackageName::DoesPackageExist(Referred))
                        Edit.References.AddUnique(Referred);
                }
                WholeLevels.AddUnique(Package);
                Edits.Add(MoveTemp(Edit));
                continue;
            }
            // A game folder without the map's lists (one imported from the game's containers): the lists the import
            // converted from them into this project.
            const FString ListFolder = P4MapPlacementFolder(Request.ExtractedGameDirectory, Package);
            if (!ListFolder.IsEmpty() && !GameRows.Contains(ListFolder))
            {
                TArray<FP4GamePlacementRow> Rows;
                if (!P4ReadGamePlacementLists(ListFolder, Rows, Error))
                    return Fail(TEXT("The game's placement lists of ") + Groups[Index].Map +
                        TEXT(" could not be read (") + Error + TEXT(")."));
                GameRows.Add(ListFolder, MoveTemp(Rows));
            }
            // The blobs a changed gameplay object gives its row read where its parts stand, in the numbers of its
            // level, as its move does (P4AnalyzeOriginalLevelChanges).
            TArray<AActor*> Gameplay;
            if (World && World->PersistentLevel)
                for (AActor* Actor : World->PersistentLevel->Actors)
                    if (P4IsGameplayActor(Actor))
                        Gameplay.Add(Actor);
            const FP4PlaceInMap InLevel(Gameplay, FString());
            if (!World ||
                !LevelChanges(World, P4AnalyzeOriginalLevelChanges(World), Maps[Index], Edit, Error, true,
                    GameRows.Find(ListFolder)))
                return Fail(Error.IsEmpty() ? TEXT("Selected original World could not be loaded") : Error);
            Result.GameRowEdits.Append(Edit.RowEdits);
            Result.Told.Append(Edit.Told);
            Edits.Add(MoveTemp(Edit));
        }
    }
    return true;
}

bool FP4ExportRun::BuildPlacementLists()
{
    // Without Tsuchi, added gameplay actors are appended directly into the stock map's AP_* assets in
    // CookNativePlacements() instead of shipping separate mod placement lists.
    if (Request.Native)
        return true;
    for (int32 Index = 0; Index < Groups.Num(); ++Index)
    {
        PlacementLists.Add(MakeUnique<FP4PlacementList>());
        FP4PlacementList& Placements = *PlacementLists.Last();
        TArray<AActor*> Placed;
        for (const FLevelEdit& Edit : Edits)
            if (Edit.MapIndex == Index)
                Placed.Append(Edit.Placed);
        if (Placed.Num())
        {
            const FString PlacementRoot = Groups.Num() == 1
                ? Names.PackageRoot
                : Names.PackageRoot / (TEXT("Maps/Map") + FString::FromInt(Index + 1));
            if (!P4BuildPlacementList(Request.Mod.Id, PlacementRoot, Groups[Index].Map, Placed, Placements, Error))
                return Fail(Error);
            Result.Told.Append(Placements.Told);
            if (!PlacedClassesShip(Placements))
                return false;
            Maps[Index].Placements.push_back(TCHAR_TO_UTF8(*Placements.Package));
        }
    }
    return true;
}

bool FP4ExportRun::PlacedClassesShip(const FP4PlacementList& Placements)
{
    // A row names a class of the game's, which the player's game supplies. No class is shipped.
    for (const FP4PlacementRow& Row : Placements.Rows)
    {
        const FString Package = FPackageName::ObjectPathToPackageName(Row.Class);
        if (!Inventory.Contains(FName(*Package)) && !ContentClasses.Contains(Row.Class))
            return Fail(Row.Actor + TEXT(" uses a new class without a treasure or creature declaration in this selection."));
    }
    return true;
}

bool FP4ExportRun::BuildDestinationPlacements(const FString& World, const TArray<FString>& Sublevels,
    const FString& Folder, TMap<FString, int32>& Counts, bool& Any, int32* AtNight)
{
    using ETime = P4MapKit::NewArea::Time;
    Counts.Reset();
    Any = false;
    TArray<AActor*> Both, Day, Night;
    TArray<FString> Levels{World};
    Levels.Append(Sublevels);
    // Non-auto-loaded LevelStreamingDynamic sublevels (Objects, Objects_Night, Teki, NPC, etc.) are never loaded
    // automatically at runtime by the game: their gameplay actors stay in the cooked .umap (matching stock maps)
    // while also going into the AP_* placement list. AlwaysLoaded levels (persistent _P, Ground, legacy AlwaysLoaded
    // Objects) still strip gameplay actors from the cooked .umap to prevent duplicate spawns.
    TSet<FString> DynamicSublevels;
    if (const UWorld* MainWorld = LoadObject<UWorld>(nullptr, *P4ObjectPathOf(World), nullptr, LOAD_NoWarn | LOAD_Quiet))
    {
        for (const ULevelStreaming* Streaming : MainWorld->GetStreamingLevels())
        {
            const ULevelStreamingDynamic* Dynamic = Cast<ULevelStreamingDynamic>(Streaming);
            if (Dynamic && !Dynamic->bInitiallyLoaded && !Dynamic->ShouldBeLoaded())
                DynamicSublevels.Add(Dynamic->GetWorldAssetPackageName());
        }
    }
    for (const FString& Package : Levels)
    {
        const UWorld* Level = LoadObject<UWorld>(nullptr, *P4ObjectPathOf(Package), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (!Level || !Level->PersistentLevel)
            return Fail(Package + TEXT(" could not be loaded."));
        const bool bStripFromCook = !DynamicSublevels.Contains(Package);
        const ETime Time =
            AtNight ? P4MapKit::NewArea::TimeOf(TCHAR_TO_UTF8(*FPackageName::GetShortName(Package))) : ETime::Both;
        TArray<AActor*>& Placed = Time == ETime::Night ? Night : Time == ETime::Day ? Day : Both;
        const auto Places = [](const AActor* Actor) { return P4IsGameplayActor(Actor) && !P4IsCaptain(Actor); };
        for (AActor* Actor : Level->PersistentLevel->Actors)
        {
            if (!IsValid(Actor))
                continue;
            // A child actor is made by its parent's own component. The game makes it again when it places the
            // parent from the list, so one whose parent is placed is neither a row of its own nor in the cooked level
            // (when the level is AlwaysLoaded).
            const AActor* Top = Actor;
            while (const AActor* Parent = Top->GetParentActor())
                Top = Parent;
            if (Top != Actor)
            {
                if (bStripFromCook && Places(Top))
                    LeftOutOfCook.FindOrAdd(Package).Add(Actor);
                continue;
            }
            if (Places(Actor))
            {
                Placed.Add(Actor);
                if (bStripFromCook)
                    LeftOutOfCook.FindOrAdd(Package).Add(Actor);
            }
        }
    }
    if (AtNight)
        *AtNight = Night.Num();
    FDestinationPlacements Lists;
    Lists.World = World;
    bool HasBase = false, HasOwn = false;
    const auto Build = [&](const TArray<AActor*>& Placed, const TCHAR* Part, bool ByDay, bool ByNight) -> bool
    {
        if (!Placed.Num())
            return true;
        PlacementLists.Add(MakeUnique<FP4PlacementList>());
        FP4PlacementList& Placements = *PlacementLists.Last();
        // The objects that are there by day and by night are the level's own list, which the game reads as the
        // world starts. Tsuchi gives a "maps" entry's lists after that, which is too late for the base, where the game
        // places the player, and for what Pikmin build, which then gets no material (docs/internals/game-levels.md).
        const bool Shared = !FCString::Strlen(Part);
        if (!P4BuildPlacementList(Request.Mod.Id, Folder, World, Placed, Placements, Error, ByDay, Part, !ByDay, Shared))
            return Fail(FPackageName::GetShortName(World) + TEXT(": ") + Error);
        Result.Told.Append(Placements.Told);
        if (!PlacedClassesShip(Placements))
            return false;
        if (Placements.bOwn)
        {
            const auto* OwnLists = OwnPlacementLists.Find(World);
            UObject* Holder = OwnLists ? OwnLists->Get() : nullptr;
            FArrayProperty* Assets =
                Holder ? CastField<FArrayProperty>(Holder->GetClass()->FindPropertyByName(TEXT("AssetList"))) : nullptr;
            FObjectPropertyBase* Entry = Assets ? CastField<FObjectPropertyBase>(Assets->Inner) : nullptr;
            if (!Entry)
                return Fail(FPackageName::GetShortName(World) + TEXT(": the level's own list of placement lists was not made."));
            FScriptArrayHelper Held(Assets, Assets->ContainerPtrToValuePtr<void>(Holder));
            Held.Resize(1);
            Entry->SetObjectPropertyValue(Held.GetRawPtr(0), Placements.Asset.Get());
            HasOwn = true;
            HasBase = Placed.ContainsByPredicate([](const AActor* Actor) { return P4IsBaseObject(Actor); });
        }
        else
            for (const AActor* Actor : Placed)
            {
                const bool Base = P4IsBaseObject(Actor);
                // GHikariStation (night glow pile) derives from PieceStationAIComponent for its preview mesh
                // but is a night-only pickup, not a raw-material buildable.
                const bool bNightGlow =
                    Actor && Actor->GetClass()->GetName().StartsWith(TEXT("GHikariStation"));
                if (Base || (!bNightGlow && P4IsPreviewBuildObject(Actor)))
                    Result.Told.AddUnique(FString::Printf(
                        TEXT("%s: %s is in a sublevel for the day or the night only, so the game gets it after the level has started. %s Put it in a sublevel without _Day or _Night in its name."),
                        *FPackageName::GetShortName(World), *Actor->GetName(),
                        Base ? TEXT("The game has placed the player by then, at the map's origin when it found no base.")
                             : TEXT("On the first visit Pikmin then get no material to build it.")));
            }
        if (ByDay)
            for (const TPair<FString, int32>& Count : Placements.Counts)
                Counts.FindOrAdd(Count.Key) += Count.Value;
        if (ByDay && !Placements.bOwn)
            Lists.Day.Add(Placements.Package);
        if (ByNight && !Placements.bOwn)
            Lists.Night.Add(Placements.Package);
        return true;
    };
    if (!Build(Both, TEXT(""), true, AtNight != nullptr) || !Build(Day, TEXT("_Day"), true, false) ||
        !Build(Night, TEXT("_Night"), false, true))
        return false;
    Any = HasOwn || Lists.Day.Num() || Lists.Night.Num();
    if (Lists.Day.Num() || Lists.Night.Num())
        DestinationPlacements.Add(MoveTemp(Lists));
    if (!HasBase)
        Result.Told.AddUnique(FString::Printf(
            TEXT("%s has no base (a ship with its camp) among the objects that are there by day and by night, so the player starts at the map's origin."),
            *FPackageName::GetShortName(World)));
    return true;
}

bool FP4ExportRun::AddDestinationMaps()
{
    const auto Add = [&](const FString& World, const TArray<FString>& Lists, const char* Mode)
    {
        if (!Lists.Num())
            return;
        Maps.emplace_back();
        Maps.back().Package = TCHAR_TO_UTF8(*World);
        Maps.back().Mode = Mode;
        for (const FString& List : Lists)
            Maps.back().Placements.push_back(TCHAR_TO_UTF8(*List));
    };
    for (const FDestinationPlacements& Level : DestinationPlacements)
    {
        Add(Level.World, Level.Day, "");
        Add(Level.World, Level.Night, "night");
    }
    return true;
}

bool FP4ExportRun::PreflightCreatorReferences()
{
    Mod.Format = Request.Mod.Format;
    Mod.Id = TCHAR_TO_UTF8(*Request.Mod.Id);
    Mod.Name = TCHAR_TO_UTF8(*Request.Mod.Name);
    Mod.Version = TCHAR_TO_UTF8(*Request.Mod.Version);
    // Refuse unsupported game-ready conversions before cooking or touching a previous output.
    FP4CreatorReferenceInputs CreatorReferences;
    CreatorReferences.Packages = Preview.CookCandidates;
    for (const FString& Definition : ContentDefinitions)
        CreatorReferences.Packages.Remove(Definition);
    for (const FString& Definition : StageDefinitions)
        CreatorReferences.Packages.Remove(Definition);
    for (const FString& Level : DestinationLevels)
        CreatorReferences.Packages.AddUnique(Level);
    for (const FString& Class : ContentClasses)
        CreatorReferences.Packages.AddUnique(FPackageName::ObjectPathToPackageName(Class));
    for (const FLevelEdit& Edit : Edits)
    {
        CreatorReferences.Packages.Append(Edit.References);
        CreatorReferences.AssetValues.Append(Edit.AssetValues);
        for (const FString& Name : Edit.Added)
        {
            AActor* Actor = FindObject<AActor>(Edit.World->PersistentLevel, *Name);
            if (!Actor)
                return Fail(TEXT("An added actor disappeared before export: ") + Name);
            CreatorReferences.AddedActors.Add(Actor);
        }
    }
    if (!P4PreflightCreatorReferences(
            Request.Mod, CreatorReferences, &Inventory, {}, CustomMaterials, Own, Error))
        return Fail(Error);
    for (const FString& Package : Own)
        if (P4ExportAssetAvailability(LoadObject<UObject>(nullptr, *P4ObjectPathOf(Package)), Request.Mod).Route ==
                EP4ExportAssetRoute::CreatorLevel &&
            !DestinationLevels.Contains(Package) && !Request.PreviewOnly && !Inventory.Contains(FName(*Request.MapPackage)))
            return Fail(FPackageName::GetShortName(Package) +
                TEXT(" is a level of your own, and nothing in the mod tells the game how to open it. For a new area, ")
                TEXT("cave or Dandori stage, add its form (New area, New cave or Dandori stage) to the mod. To have ")
                TEXT("one of the game's maps load it as a sublevel, open that game map and export again."));
    return true;
}

bool FP4ExportRun::TellMaterialsNotDrawn()
{
    // Such a mesh ships as it is: the game leaves those sections out by its own rule, as it would for its own meshes.
    // The list of what ships said what the editor's copy of each material says. This reads the game's own materials
    // from its cooked packages, which is what the game draws.
    FP4KadanImportSettings Containers;
    Containers.GameFolder = Request.ExtractedGameDirectory;
    Containers.GamePaks = Request.GamePaksDirectory;
    Containers.Retoc = Request.Tools.Retoc;
    FP4MaterialNotDrawn NotDrawn(Containers, Inventory);
    TArray<FString> Issues;
    for (const FString& Package : Own)
    {
        UObject* Asset = LoadObject<UObject>(nullptr, *P4ObjectPathOf(Package), nullptr, LOAD_NoWarn | LOAD_Quiet);
        UWorld* World = Cast<UWorld>(Asset);
        UBlueprint* Blueprint = Cast<UBlueprint>(Asset);
        if (!World && !Blueprint)
            continue;
        // Not a preview's copy of a game map, nor an edited game Blueprint, which ships the game's own components.
        const EP4ExportAssetRoute Route = P4ExportAssetAvailability(Asset, Request.Mod).Route;
        if (World && Route == EP4ExportAssetRoute::CreatorLevel)
            NotDrawn.LevelIssues(World, FPackageName::GetShortName(Package), Issues);
        else if (Blueprint && Route == EP4ExportAssetRoute::CreatorBlueprint)
            NotDrawn.BlueprintIssues(Blueprint, FPackageName::GetShortName(Package), Issues);
    }
    for (const FLevelEdit& Edit : Edits)
        for (const FString& Name : Edit.Added)
            if (AActor* Actor = FindObject<AActor>(Edit.World->PersistentLevel, *Name))
                NotDrawn.ActorIssues(Actor, FPackageName::GetShortName(Actor->GetOutermost()->GetName()), Issues);
    Issues.Sort();
    for (const FString& Issue : Issues)
        Result.Told.AddUnique(Issue);
    return true;
}

bool FP4ExportRun::PrepareWorkFolders()
{
    Target = FPaths::ConvertRelativePathToFull(Request.OutputDirectory / Request.Mod.Id);
    Working = P4ExportWorkingDirectory(Request.OutputDirectory, Request.WorkDirectory, Request.Mod.Id,
        {FPaths::ProjectSavedDir(), FPaths::ProjectContentDir()});
    if (Working.IsEmpty())
    {
        return Fail(TEXT("Kadan could not choose a private work folder on the output volume."));
    }
    if (Target.Equals(Working, ESearchCase::IgnoreCase) || FPaths::IsUnderDirectory(Working, Target) ||
        FPaths::IsUnderDirectory(Target, Working))
        return Fail(TEXT("Private export work and published output directories must be independent"));
    // Unreal mounts Saved and Content and scans files that appear there. Cooked and read-back packages in
    // either would be taken for project assets, and a folder name that cannot be a package name stops the editor.
    for (const FString& Mounted : {FPaths::ProjectSavedDir(), FPaths::ProjectContentDir()})
        if (FPaths::IsUnderDirectory(Working, FPaths::ConvertRelativePathToFull(Mounted)))
            return Fail(TEXT("Kadan's export work folder has to be outside the project's Saved and Content folders."));
    if (!NoLinks(Target, Error) || !NoLinks(Working, Error))
        return Fail(Error);
    if (!IFileManager::Get().MakeDirectory(*Request.OutputDirectory, true) ||
        !IFileManager::Get().DirectoryExists(*Request.OutputDirectory) ||
        !IFileManager::Get().MakeDirectory(*Working, true) || !IFileManager::Get().DirectoryExists(*Working))
        return Fail(TEXT("Kadan could not prepare the export work folders."));
    const FString Lock = Target + TEXT(".lock");
    Guard = P4HoldLockFile(Lock);
    if (!Guard)
        return Fail(TEXT("Another export holds this mod's output lock"));
    Release.Emplace(Guard, Lock);
    // Exports of one mod to other destinations, or from another project, can choose the same work folder. Hold it
    // too, so no other export resets the prepared and cooked files this one is using.
    const FString WorkLock = Working + TEXT(".lock");
    WorkGuard = P4HoldLockFile(WorkLock);
    if (!WorkGuard)
        return Fail(
            TEXT("Another export of this mod is using its work folder. Wait for it to finish, then export again."));
    WorkRelease.Emplace(WorkGuard, WorkLock);
    Prepared = Working / TEXT("prepared");
    Stage = Working / TEXT("cooked");
    // A directory marker keeps one mod's reusable work folder from being used by another.
    const FString Marker = Working / TEXT("identity.txt");
    FString Owner;
    if (IFileManager::Get().FileExists(*Marker))
    {
        if (!FFileHelper::LoadFileToString(Owner, *Marker) || !P4ExactNativeString(Owner, Request.Mod.Id))
            return Fail(TEXT("Export work directory belongs to another identity"));
    }
    else
    {
        TArray<FString> Existing;
        IFileManager::Get().FindFiles(Existing, *(Working / TEXT("*")), true, true);
        if (Existing.Num() ||
            !FFileHelper::SaveStringToFile(Request.Mod.Id, *Marker, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
            return Fail(TEXT("Export work directory is not empty or cannot be claimed"));
    }
    for (const FString& Directory : {Prepared, Stage})
    {
        if (!NoLinks(Directory, Error) ||
            (IFileManager::Get().DirectoryExists(*Directory) &&
                !IFileManager::Get().DeleteDirectory(*Directory, false, true)) ||
            !IFileManager::Get().MakeDirectory(*Directory, true))
            return Fail(Error.IsEmpty() ? TEXT("Cannot reset this export's prepared directories") : Error);
    }
    return true;
}

bool FP4ExportRun::StageMaterials()
{
    if (!P4ReportExportStage(EP4ExportStage::Materials, Request.Mod.Id, Error))
        return Fail(Error);
    // Actors added to a game level go into a level of the mod's own. The game level itself is never cooked.
    if (!Request.ExtractedGameDirectory.IsEmpty())
        GameFiles = IFileManager::Get().DirectoryExists(
                        *(Request.ExtractedGameDirectory / TEXT(P4_GAME_CONTENT_FOLDER "/" P4_GAME_PROJECT)))
            ? Request.ExtractedGameDirectory / TEXT(P4_GAME_CONTENT_FOLDER)
            : Request.ExtractedGameDirectory;
    // Through UE's shaders the cook compiles for the game too (GLSL_SWITCH), which UE's workers cannot.
    // Only take the in-process shader scope when the selection actually contains custom materials to stage.
    Materials.Emplace();
    {
        // Maps are compiled for the shader format of the build the mod is exported against.
        FP4GameBuildInfo Build;
        FString BuildError;
        if (!P4ResolveGameBuild(Request.GamePaksDirectory, Build, BuildError))
            return Fail(BuildError);
        Materials->SetShaderFormat(UTF8_TO_TCHAR(Build.Family->ShaderFormat));
    }
    TArray<UObject*> Assets;
    for (const FString& Package : Own)
    {
        UObject* Loaded = LoadObject<UObject>(nullptr, *P4ObjectPathOf(Package));
        Assets.Add(Loaded);
    }
    TArray<UObject*> Consumers;
    for (const FString& Package : WholeLevels)
        if (UWorld* World = LoadObject<UWorld>(nullptr, *P4ObjectPathOf(Package)))
            Consumers.Add(World);
    for (const FLevelEdit& Edit : Edits)
        if (Edit.World && Edit.World->PersistentLevel)
            for (const FString& Name : Edit.Added)
                if (AActor* Actor = FindObject<AActor>(Edit.World->PersistentLevel, *Name))
                    Consumers.Add(Actor);
    if (!Materials->Prepare(Names.PackageRoot, Assets, Error, Consumers))
        return Fail(Error);
    Result.Told.Append(Materials->Told());
    for (UObject* Asset : Assets)
        if (Asset)
            Result.RuntimePaths.Add(Asset->GetPathName(), Materials->RuntimePath(Asset->GetPathName()));
    for (int32 Index = 0; Index < Own.Num(); ++Index)
    {
        UObject* Cooked = Materials->CookAsset(Assets[Index]);
        if (Cooked != Assets[Index])
            Own[Index] = Cooked->GetOutermost()->GetName();
    }
    // Typed actor asset references name the generated runtime material, rather than
    // the editable graph that is intentionally absent from the cooked container.
    for (const FLevelEdit& Edit : Edits)
        for (const FAssetValueReference& Reference : Edit.AssetValues)
        {
            const FString Runtime = Materials->RuntimePath(Reference.Target);
            if (Runtime == Reference.Target)
                continue;
            auto& Values =
                Maps[Edit.MapIndex].Changes.at(TCHAR_TO_UTF8(*Edit.Level)).Set.at(TCHAR_TO_UTF8(*Reference.Actor));
            if (!P4RemapActorAssetValue(Values, Reference, Runtime, Error))
                return Fail(Error);
        }
    for (const FString& Package : Own)
        if (P4ExportAssetAvailability(LoadObject<UObject>(nullptr, *P4ObjectPathOf(Package)), Request.Mod).Route ==
            EP4ExportAssetRoute::CreatorSound)
            SoundSources.Add(Package);
    Known = TSet<FString>(Own);
    for (const auto& Generated : StageAssets)
        Known.Append(Generated->Packages());
    for (const auto& Generated : AreaAssets)
        Known.Append(Generated->Packages());
    for (const auto& Generated : CaveAssets)
        Known.Append(Generated->Packages());
    for (const auto& List : PlacementLists)
        if (List->Asset.IsValid())
        {
            Known.Add(List->Package);
            if (List->ListAsset.IsValid())
                Known.Add(List->ListPackage);
        }
    return true;
}

bool FP4ExportRun::Follow(const FString& From, const FString& Header)
{
    TArray<FString> Named;
    if (!PackagesNamed(Header, Named, Error))
        return false;
    for (const FString& Package : Named)
    {
        if (SoundSources.Contains(Package))
        {
            Error = From + TEXT(" refers to the source sound ") + Package +
                TEXT(". Play your sound bank through Tsuchi instead.");
            return false;
        }
        if (Known.Contains(Package))
            continue;
        // A game asset the creator replaced with their own file is cooked, wherever it is named from (K9).
        const bool Replacement = P4IsGameReplacementPackage(Package);
        if (!Replacement && Inventory.Contains(FName(*Package)))
            continue;
        if (!Replacement && !P4IsContentPackage(Package))
        {
            Error = From + TEXT(" uses ") + Package + TEXT(", which is not a package of the project's Content.");
            return false;
        }
        Known.Add(Package);
        Own.Add(Package);
    }
    return true;
}

bool FP4ExportRun::BuildNavigation()
{
    // An edit that changes where Pikmin can walk gets the map's navigation built again in the editor and
    // converted into the game's navigation file, which the mod names for the map.
    // Each edited map whose walkable ground changed gets its own navigation file.
    Navigations.SetNum(Groups.Num());
    for (const FLevelEdit& Edit : Edits)
    {
        if (!Edit.Navigation)
            continue;
        FMapNavigationEdit& Each = Navigations[Edit.MapIndex];
        if (Each.Why.IsEmpty())
        {
            Each.Why = Edit.NavigationWhy;
            Each.Level = Edit.Level;
        }
    }
    for (int32 Index = 0; Index < Groups.Num(); ++Index)
    {
        FMapNavigationEdit& Each = Navigations[Index];
        if (Each.Why.IsEmpty())
            continue;
        if (!P4ReportExportStage(EP4ExportStage::Navigation, Groups[Index].Map, Error))
        {
            return Fail(Error);
        }
        // A game folder that holds only the game's containers: the map is converted from them, as import does.
        FP4KadanImportSettings Containers;
        Containers.GameFolder = Request.ExtractedGameDirectory;
        Containers.GamePaks = Request.GamePaksDirectory;
        Containers.Retoc = Request.Tools.Retoc;
        if (!P4BuildMapNavigation(Groups[Index].Map, GameFiles, Each.Navigation, Error,
                Containers.GamePaks.IsEmpty() || Containers.Retoc.IsEmpty() ? nullptr : &Containers))
            return Fail(Error);
        Each.Built = true;
        Maps[Index].Navigation = !Each.Navigation.Kept;
    }
    return true;
}

bool FP4ExportRun::ChooseLightingMap()
{
    for (const FLevelEdit& Edit : Edits)
    {
        if (!Edit.RebuildLighting)
            continue;
        if (LightingMap != INDEX_NONE && LightingMap != Edit.MapIndex)
            return Fail(TEXT(
                "Lighting can be rebuilt for one edited map per export. Export the other map's lit changes in another mod."));
        LightingMap = Edit.MapIndex;
        NeedsLighting = true;
    }
    return true;
}

bool FP4ExportRun::ExportAddedLevels()
{
    // Actors added to a game level go into a level of the mod's own. The added static meshes that do not move
    // and are tied to no other actor go into a second level of the mod's own when their map is the one open in
    // the editor. That level is held in the editor only, lit inside the open map by the same lighting build that
    // rebuilds the game's lighting when an edit needs it, cooked with its lighting data and thrown away.
    UWorld* OpenWorld = GEditor->GetEditorWorldContext().World();
    const FString OpenMap = OpenWorld ? OpenWorld->GetOutermost()->GetName() : FString();
    for (FLevelEdit& Edit : Edits)
    {
        if (!Edit.Added.Num())
            continue;
        const FString Base = Names.PackageRoot + TEXT("/Maps/") + P4ContentRelativePath(Edit.Package);
        const FString ModLevel = Base + TEXT("_Added");
        const bool Bakeable = Groups[Edit.MapIndex].Map == OpenMap;
        TArray<FString> Leave;
        for (const AActor* Actor : Edit.Placed)
            Leave.Add(Actor->GetName());
        TFunction<bool(UWorld*, FString&)> PrepareCook;
        if (Materials->HasMaterials())
            PrepareCook = [this](UWorld* World, FString& Problem) { return Materials->Remap(World, Problem, false); };
        if (!P4ReportExportStage(EP4ExportStage::Cooking, Edit.Level, Error))
        {
            return Fail(Error);
        }
        // The game draws a mesh with baked lighting only with a material whose own master allows that, and draws the
        // default material otherwise. Without baked lighting the same mesh draws with its material.
        FP4KadanImportSettings Containers;
        Containers.GameFolder = Request.ExtractedGameDirectory;
        Containers.GamePaks = Request.GamePaksDirectory;
        Containers.Retoc = Request.Tools.Retoc;
        FP4GameMaterialUsage GameUsage(Containers);
        const auto WhyNotBaked = [&](const AActor* Actor) -> FString
        {
            const AStaticMeshActor* Mesh = Cast<AStaticMeshActor>(Actor);
            const UStaticMeshComponent* Part = Mesh ? Mesh->GetStaticMeshComponent() : nullptr;
            for (int32 Slot = 0; Part && Slot < Part->GetNumMaterials(); ++Slot)
            {
                UMaterialInterface* Material = Part->GetMaterial(Slot);
                FString Unread;
                if (Material && !GameUsage.Allows(Material, TEXT("bUsedWithStaticLighting"), Unread))
                    return FString::Printf(TEXT("The game does not draw its material %s with baked lighting."),
                               *Material->GetName()) + (Unread.IsEmpty() ? FString() : TEXT(" ") + Unread);
            }
            return FString();
        };
        const FP4LevelExportResult Exported = P4ExportOriginalLevelActors(Edit.World, ModLevel, Stage, {}, GameFiles,
            Bakeable ? Base + TEXT("_Lit") : FString(), Leave, PrepareCook,
            Containers.GamePaks.IsEmpty() || Containers.Retoc.IsEmpty() ? TFunction<FString(const AActor*)>() : WhyNotBaked);
        if (!Exported.LitLevel.IsEmpty())
        {
            FP4AddedLitLevel Lit;
            if (UPackage* Package = FindPackage(nullptr, *Exported.LitLevel))
                Lit.World = UWorld::FindWorldInPackage(Package);
            for (const FString& Name : Exported.LitActors)
                if (AActor* Source = FindObject<AActor>(Edit.World->PersistentLevel, *Name))
                    Lit.Sources.Add(Source);
            if (Exported.IsValid() && (!Lit.World || Lit.Sources.Num() != Exported.LitActors.Num()))
            {
                LitLevels.Add(Lit);
                return Fail(TEXT("The level of the static meshes added to ") + Edit.Level +
                    TEXT(" to be lit could not be made."));
            }
            LitLevels.Add(Lit);
            LitMaps.Add(Edit.MapIndex);
        }
        if (!Exported.IsValid())
            return Fail(TEXT("The actors added to ") + Edit.Level +
                TEXT(" could not be put into a level of this mod (") + Exported.ErrorDetail + TEXT(")."));
        // A reference between an added actor and one of the game's would take a copy of the game's actor.
        if (Exported.PulledActors.Num())
            return Fail(FString::Printf(
                TEXT(
                    "An actor added to %s refers to %s of the game's level, or is referred to by it, which cannot be exported yet."),
                *Edit.Level, *FString::Join(Exported.PulledActors, TEXT(", "))));
        // Every added actor without baked lighting is named with the reason.
        for (const FP4LevelUnlitActor& Unlit : Exported.UnlitActors)
        {
            Result.UnbakedActors.Add(Unlit.Actor);
            Result.Told.Add(
                FString::Printf(TEXT("%s is exported without baked lighting. %s"), *Unlit.Actor, *Unlit.Reason));
        }
        if (!Bakeable)
        {
            Result.UnbakedActors.Append(Edit.Added);
            Result.Told.Add(FString::Printf(
                TEXT(
                    "The actors added to %s are exported without baked lighting, because %s is not the map open in the editor. Open it and export again to bake them."),
                *Edit.Level, *FPackageName::GetShortName(Groups[Edit.MapIndex].Map)));
        }
        if (!Exported.LevelMade)
            continue;
        Maps[Edit.MapIndex].Levels.push_back(TCHAR_TO_UTF8(*ModLevel));
        Result.Levels.Add(ModLevel);
        if (!Follow(ModLevel, CookedBase(Stage, ModLevel) + TEXT(".umap")))
            return Fail(Error);
    }
    return true;
}

bool FP4ExportRun::BuildLighting()
{
    if (NeedsLighting || LitLevels.Num())
    {
        // One build lights the added levels and, when an edit needs it, the game's levels too.
        FP4RebuiltGameLighting Lighting;
        const int32 MapIndex = NeedsLighting ? LightingMap : LitMaps[0];
        UWorld* Persistent = LoadObject<UWorld>(nullptr, *P4ObjectPathOf(Groups[MapIndex].Map));
        if (!P4ReportExportStage(EP4ExportStage::Lighting, Groups[MapIndex].Map, Error))
        {
            return Fail(Error);
        }
        if (!P4BuildEditedMapLighting(Persistent, Inventory, NeedsLighting, LitLevels, Lighting, Error))
            return Fail(Error);
        Result.Told.Add(Lighting.LightmassSettingsFrom.IsEmpty()
                ? FString(TEXT(
                      "The map's environment has no Lightmass settings, so its lighting was built with the engine's own and the game's ambient occlusion."))
                : TEXT("The lighting was built with the game's own Lightmass settings from ") +
                    FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(Lighting.LightmassSettingsFrom)) +
                    TEXT("."));
        for (UMapBuildDataRegistry* Registry : Lighting.Registries)
        {
            const FString Package = Registry->GetOutermost()->GetName();
            if (!Inventory.Contains(FName(*Package)) || !Package.EndsWith(TEXT("_BuiltData")))
                return Fail(TEXT("The rebuilt lighting does not name a game lighting package."));
            if (!CookObject(Registry, Stage, Error))
                return Fail(Error);
            Result.RebuiltLighting.AddUnique(Package);
            Known.Add(Package);
            if (!Follow(Package, CookedBase(Stage, Package) + TEXT(".uasset")))
                return Fail(Error);
        }
        // Each added level is cooked with its own lighting data, which it names.
        for (int32 Index = 0; Index < LitLevels.Num(); ++Index)
        {
            FP4AddedLitLevel& Lit = LitLevels[Index];
            const FString Level = Lit.World->GetOutermost()->GetName(), Data = Lit.Registry->GetOutermost()->GetName();
            if (Inventory.Contains(FName(*Data)) ||
                !Data.StartsWith(Names.PackageRoot + TEXT("/"), ESearchCase::CaseSensitive))
                return Fail(TEXT("The lighting data of your added meshes is not in this mod's folder."));
            P4PrepareAddedLightingForCook(Lit.Registry);
            if (!CookObject(Lit.Registry, Stage, Error))
                return Fail(Error);
            Known.Add(Data);
            Known.Add(Level);
            if (Materials->HasMaterials() && !Materials->Remap(Lit.World, Error, false))
                return Fail(Error);
            if (!CookObject(Lit.World, Stage, Error))
                return Fail(Error);
            if (!Follow(Data, CookedBase(Stage, Data) + TEXT(".uasset")) ||
                !Follow(Level, CookedBase(Stage, Level) + TEXT(".umap")))
                return Fail(Error);
            Maps[LitMaps[Index]].Levels.push_back(TCHAR_TO_UTF8(*Level));
            Result.Levels.Add(Level);
            Result.BakedLighting.Add(Data);
            Result.BakedActors.Append(Lit.LitActors);
            Result.BakedVolumesTakenOut += Lit.VolumeTakenOut ? 1 : 0;
        }
        for (FP4AddedLitLevel& Lit : LitLevels)
            P4DiscardAddedLitLevel(Lit);
        LitLevels.Reset();
    }
    return true;
}

bool FP4ExportRun::CookPlacementLists()
{
    // The placement list and the list asset holding it, cooked into the mod's container.
    for (const auto& List : PlacementLists)
    {
        const FP4PlacementList& Placements = *List;
        if (!Placements.Asset.IsValid())
            continue;
        for (UObject* Asset : {Placements.Asset.Get(), Placements.ListAsset.Get()})
        {
            if (!Asset)
                continue;
            const FString Package = Asset->GetOutermost()->GetName();
            if (!CookObject(Asset, Stage, Error) || !Follow(Package, CookedBase(Stage, Package) + TEXT(".uasset")))
                return Fail(Error);
        }
        Result.Placements.Add(Placements.Package);
        if (!Result.PlacementMark && !Placements.bOwn)
            Result.PlacementMark = Placements.MarkId;
        Result.PlacementRows.Append(Placements.Rows);
    }
    return true;
}

bool FP4ExportRun::BuildDestinations()
{
    if (!StagePlans.Num() && !AreaPlans.Num() && !CavePlans.Num())
        return true;
    // The format version of the game's placement counts, from the game's own data.
    FP4KadanImportSettings Settings;
    Settings.GameFolder = Request.ExtractedGameDirectory;
    Settings.GamePaks = Request.GamePaksDirectory;
    Settings.Retoc = Request.Tools.Retoc;
    FP4GamePreviewTemplate Template;
    if (!P4ReadGamePreviewTemplate(Settings, Template, Error))
        return Fail(TEXT("The game's placement counts could not be read for the Dandori stages. ") + Error);
    // The creator builds a new level's lighting. Every lightmap of the game has ambient occlusion's material mask, which
    // the game draws its lightmaps with, so a level built without it is told. How such a level looks in the game has
    // not been seen.
    const auto TellLighting = [&](const FString& World, const TArray<FString>& Sublevels)
    {
        TArray<FString> Levels{World};
        Levels.Append(Sublevels);
        int32 Lightmaps = 0, WithoutMask = 0;
        P4CountLightmapsWithoutAOMask(Levels, Lightmaps, WithoutMask);
        if (WithoutMask)
            Result.Told.AddUnique(FString::Printf(
                TEXT("%s: %d of its %d lightmaps were built without the ambient occlusion material mask, which the game's lightmaps all have and its terrain materials read. Open the level and choose its kind under Kadan > Set up level, which turns on Use Ambient Occlusion and Generate Ambient Occlusion Material Mask in its World Settings, then build its lighting again and save."),
                *FPackageName::GetShortName(World), WithoutMask, Lightmaps));
    };
    for (int32 Index = 0; Index < StagePlans.Num(); ++Index)
    {
        const FP4DandoriStagePlan& Plan = StagePlans[Index];
        TellLighting(Plan.World, Plan.Sublevels);
        StageAssets.Add(MakeUnique<FP4DandoriStageAssets>());
        if (!StageAssets.Last()->Create(StageForms[Index], Plan, Template.CountsVersion, Error))
            return Fail(Plan.Id + TEXT(": ") + Error);
        if (AActor* Rule = StageAssets.Last()->GameRule())
            MedalTables.Add(Rule->GetOutermost()->GetName(),
                TPair<TWeakObjectPtr<AActor>, UObject*>(Rule, StageAssets.Last()->MedalTable()));
        // A stage's gameplay objects go into a list its cooked World Settings name, as the game's stages hold
        // theirs. A title battle reads ActorPlacementInfoListAssetForLVS instead when the level names one, which a
        // new level doesn't (docs/internals/game-levels.md).
        OwnPlacementLists.Add(Plan.World, FindObject<UObject>(nullptr, *P4ObjectPathOf(Plan.ListsPackage)));
        TMap<FString, int32> Counts;
        bool Any = false;
        if (!BuildDestinationPlacements(Plan.World, Plan.Sublevels, FPackageName::GetLongPackagePath(Plan.ScenePackage),
                Counts, Any))
            return false;
        if (!Any)
            continue;
        // The stage counts what its list makes, but no creatures: the game's stage and cave counts have none.
        Counts.Remove(TEXT("TekiDay"));
        UObject* Asset = StageAssets.Last()->CountsAsset();
        if (!Asset || !P4WriteCounts(Asset, Template.CountsVersion, Counts, Error))
            return Fail(Plan.Id + TEXT(": ") + (Asset ? Error : Plan.CountsPackage + TEXT(" was not made.")));
        TArray<FString> Parts;
        for (const TPair<FString, int32>& Count : Counts)
            Parts.Add(FString::Printf(TEXT("%d %s"), Count.Value,
                UTF8_TO_TCHAR(P4MapKit::ExploreCounts::Words(TCHAR_TO_UTF8(*Count.Key)).c_str())));
        Parts.Sort();
        Result.Told.Add(FString::Printf(TEXT("%s counts for the stage: %s."), *FPackageName::GetShortName(Plan.World),
            Parts.Num() ? *FString::Join(Parts, TEXT(", ")) : TEXT("nothing")));
    }
    for (const FP4NewAreaPlan& Plan : AreaPlans)
    {
        AreaAssets.Add(MakeUnique<FP4NewAreaAssets>());
        if (!AreaAssets.Last()->Create(Plan, Template.CountsVersion, Error))
            return Fail(Plan.Id + TEXT(": ") + Error);
        for (const FP4NewAreaBuild& Build : Plan.Builds)
        {
            TellLighting(Build.World, Build.Sublevels);
            OwnPlacementLists.Add(Build.World, FindObject<UObject>(nullptr, *P4ObjectPathOf(Build.ListsPackage)));
            TMap<FString, int32> Counts;
            bool Any = false;
            int32 AtNight = 0;
            if (!BuildDestinationPlacements(Build.World, Build.Sublevels, FPackageName::GetLongPackagePath(Build.ScenePackage),
                    Counts, Any, Plan.Nights.Num() ? &AtNight : nullptr))
                return false;
            if (Plan.Nights.Num() && !AtNight)
                Result.Told.Add(FString::Printf(
                    TEXT("%s has Night Expeditions but no night objects. Put its Lumiknolls and the night's other objects in a sublevel with _Night in its name, such as %s_Objects_Night."),
                    *FPackageName::GetShortName(Build.World), *Build.Token));
            if (Plan.Nights.Num() && !P4MapKit::NewArea::NightNumber(Build.Area))
                Result.Told.Add(FString::Printf(
                    TEXT("%s has Night Expeditions, which Tsuchi currently runs only at areas 5, 7, 8 and 9, so it gives the area one of those numbers. If you released this area without nights, it won't load for players whose save has progress in it under a number from 13 to 31."),
                    *FPackageName::GetShortName(Build.World)));
            if (!Any)
                continue;
            // The build's counts: what its placement list makes (core/explore_counts.h), so the area's exploration
            // reaches its end when the player has found it all.
            UObject* Asset = FindObject<UObject>(nullptr, *P4ObjectPathOf(Build.CountsPackage));
            if (!Asset || !P4WriteCounts(Asset, Template.CountsVersion, Counts, Error))
                return Fail(Plan.Id + TEXT(": ") + (Asset ? Error : Build.CountsPackage + TEXT(" was not made.")));
            TArray<FString> Parts;
            for (const TPair<FString, int32>& Count : Counts)
                Parts.Add(FString::Printf(TEXT("%d %s"), Count.Value,
                    UTF8_TO_TCHAR(P4MapKit::ExploreCounts::Words(TCHAR_TO_UTF8(*Count.Key)).c_str())));
            Parts.Sort();
            Result.Told.Add(FString::Printf(TEXT("%s counts for exploration: %s."), *FPackageName::GetShortName(Build.World),
                Parts.Num() ? *FString::Join(Parts, TEXT(", ")) : TEXT("nothing")));
        }
    }
    for (const FP4NewCavePlan& Plan : CavePlans)
    {
        CaveAssets.Add(MakeUnique<FP4NewCaveAssets>());
        if (!CaveAssets.Last()->Create(Plan, Template.CountsVersion, Error))
            return Fail(Plan.Id + TEXT(": ") + Error);
        // The treasures and castaways on each floor, for the cave screen, from what the floor's list counts.
        TArray<int32> Treasures, Castaways;
        Treasures.Init(0, Plan.Floors.Num());
        Castaways.Init(0, Plan.Floors.Num());
        for (int32 Index = 0; Index < Plan.Floors.Num(); ++Index)
        {
            const FP4NewCaveFloor& Floor = Plan.Floors[Index];
            TellLighting(Floor.World, Floor.Sublevels);
            OwnPlacementLists.Add(Floor.World, FindObject<UObject>(nullptr, *P4ObjectPathOf(Floor.ListsPackage)));
            TMap<FString, int32> Counts;
            bool Any = false;
            if (!BuildDestinationPlacements(Floor.World, Floor.Sublevels, Floor.ListFolder, Counts, Any))
                return false;
            if (!Any)
                continue;
            // A floor counts what its placement list makes, but no creatures: the game's caves count none
            // (docs/internals/game-data.md).
            Counts.Remove(TEXT("TekiDay"));
            Treasures[Index] = Counts.FindRef(TEXT("Otakara"));
            Castaways[Index] = Counts.FindRef(TEXT("Survivor")) + Counts.FindRef(TEXT("SurvivorLeaf"));
            UObject* Asset = CaveAssets.Last()->Counts(Index);
            if (!Asset || !P4WriteCounts(Asset, Template.CountsVersion, Counts, Error))
                return Fail(Plan.Id + TEXT(": ") + (Asset ? Error : Floor.CountsPackage + TEXT(" was not made.")));
            TArray<FString> Parts;
            for (const TPair<FString, int32>& Count : Counts)
                Parts.Add(FString::Printf(TEXT("%d %s"), Count.Value,
                    UTF8_TO_TCHAR(P4MapKit::ExploreCounts::Words(TCHAR_TO_UTF8(*Count.Key)).c_str())));
            Parts.Sort();
            Result.Told.Add(FString::Printf(TEXT("%s counts for the cave: %s."), *FPackageName::GetShortName(Floor.World),
                Parts.Num() ? *FString::Join(Parts, TEXT(", ")) : TEXT("nothing")));
        }
        if (!CaveAssets.Last()->WriteScreenEntry(Plan, Treasures, Castaways, Error))
            return Fail(Plan.Id + TEXT(": ") + Error);
    }
    // Keep temporary in-memory generated packages clean so closing Unreal or AutoSave mid-export never writes
    // them into Content/ where a future export would see them as colliding creator assets.
    auto MarkClean = [](const TArray<UObject*>& Objects)
    {
        for (UObject* Object : Objects)
            if (Object && Object->GetOutermost())
                Object->GetOutermost()->SetDirtyFlag(false);
    };
    for (const auto& Assets : StageAssets)
        MarkClean(Assets->Objects());
    for (const auto& Assets : AreaAssets)
        MarkClean(Assets->Objects());
    for (const auto& Assets : CaveAssets)
        MarkClean(Assets->Objects());
    for (const auto& List : PlacementLists)
    {
        if (UObject* Asset = List->Asset.Get())
            if (Asset->GetOutermost())
                Asset->GetOutermost()->SetDirtyFlag(false);
        if (UObject* ListAsset = List->ListAsset.Get())
            if (ListAsset->GetOutermost())
                ListAsset->GetOutermost()->SetDirtyFlag(false);
    }
    return true;
}

bool FP4ExportRun::CookDestinations()
{
    TArray<UObject*> Generated;
    for (const auto& Assets : StageAssets)
        Generated.Append(Assets->Objects());
    for (const auto& Assets : AreaAssets)
        Generated.Append(Assets->Objects());
    for (const auto& Assets : CaveAssets)
        Generated.Append(Assets->Objects());
    for (UObject* Asset : Generated)
    {
        const FString Package = Asset->GetOutermost()->GetName();
        if (!CookObject(Asset, Stage, Error) || !Follow(Package, CookedBase(Stage, Package) + TEXT(".uasset")))
            return Fail(Error);
        DestinationPackages.Add(Package);
    }
    return true;
}

// What the editor draws and the game does not: the editor turns a usage on as soon as a material is put on a mesh, and
// the game checks its own cooked master. Only what the creator added or changed is looked at.
bool FP4ExportRun::TellGameMaterialUsage()
{
    FP4KadanImportSettings Containers;
    Containers.GameFolder = Request.ExtractedGameDirectory;
    Containers.GamePaks = Request.GamePaksDirectory;
    Containers.Retoc = Request.Tools.Retoc;
    if (Containers.GamePaks.IsEmpty() || Containers.Retoc.IsEmpty())
        return true;
    FP4GameMaterialUsage GameUsage(Containers);
    for (const FLevelEdit& Edit : Edits)
    {
        const FP4LevelChangesResult Changes = P4AnalyzeOriginalLevelChanges(Edit.World);
        for (const FString& Name : Changes.Added)
            GameUsage.WhyDefaultMaterial(FindObject<AActor>(Edit.World->PersistentLevel, *Name), false, Result.Told);
        // A game actor's static mesh keeps the lighting the game baked for it.
        for (const FP4LevelActorChanges& Changed : Changes.OtherChanged)
            GameUsage.WhyDefaultMaterial(FindObject<AActor>(Edit.World->PersistentLevel, *Changed.Actor), true, Result.Told);
    }
    return true;
}

bool FP4ExportRun::CookNativeTables()
{
    if (!Request.Native)
        return true;
    TArray<FString> Changed;
    Tables->Values.GetKeys(Changed);
    for (const FString& Path : Changed)
    {
        UObject* Table = LoadObject<UObject>(nullptr, *Path);
        FString Base;
        if (!Table || !P4CookGameAssetWhole(Table, Stage, Base, Error) || !Follow(Table->GetOutermost()->GetName(), Base + TEXT(".uasset")))
            return Fail(Error.IsEmpty() ? TEXT("An edited table could not be cooked whole: ") + Path : Error);
        const FString Package = Table->GetOutermost()->GetName();
        Result.Replacements.Add(Package);
        Result.ReplacementFiles.Add(FString());
        Result.ReplacementKinds.Add(TEXT("edited-game-table"));
        Result.ReplacementClasses.Add(Table->GetClass()->GetPathName());
        Result.ReplacementGeneratedClasses.Add(FString());
        Result.ReplacementNativeParents.Add(FString());
        Result.Told.Add(FString::Printf(
            TEXT("%s is shipped whole at the game's path. Another mod that edits this table replaces it."),
            *FPackageName::GetShortName(Package)));
    }
    Tables->Values.Empty();
    return true;
}

bool FP4ExportRun::CookWholeLevels()
{
    for (const FString& Package : WholeLevels)
    {
        if (!P4ReportExportStage(EP4ExportStage::Cooking, Package, Error))
            return Fail(Error);
        UWorld* World = LoadObject<UWorld>(nullptr, *P4ObjectPathOf(Package));
        // This is the creator's own level, not a copy: the cook sees the runtime copies of the creator's materials,
        // and the release of those copies at the end of the export puts back each reference it changed and the
        // level's unsaved state, before the copies go.
        if (!World || !Materials->Remap(World, Error))
            return Fail(Error.IsEmpty() ? TEXT("Selected original World could not be loaded") : Error);
        const FString Base = CookedBase(Stage, Package);
        TArray<TWeakObjectPtr<AActor>> LeaveActors;
        P4EditorAddedNavigationActors(World, LeaveActors);
        if (const auto* Left = LeftOutOfCook.Find(Package))
            LeaveActors.Append(*Left);
        FP4LeaveOutOfSave LeaveOut(LeaveActors);
        FP4CookMovableRoots Movable(World);
        FP4CookGateWalls Walls(World);
        if (!P4CookWholeOriginalLevel(World, Base, Error) || !Follow(Package, Base + TEXT(".umap")))
            return Fail(Error);
        Result.Replacements.Add(Package);
        Result.ReplacementFiles.Add(FString());
        Result.ReplacementKinds.Add(TEXT("edited-game-level"));
        Result.ReplacementClasses.Add(World->GetClass()->GetPathName());
        Result.ReplacementGeneratedClasses.Add(FString());
        Result.ReplacementNativeParents.Add(FString());
        Result.Told.Add(FString::Printf(
            TEXT("%s is shipped whole at the game's path. Another mod that edits this level replaces it."),
            *FPackageName::GetShortName(Package)));
    }
    return true;
}

bool FP4ExportRun::CookNativePlacements()
{
    if (!Request.Native)
        return true;

    struct FNativeListWork
    {
        FString MapPackage;
        FP4NativePlacementPatch Patch;
        TArray<AActor*> AddedDay;
        TArray<AActor*> AddedNight;
    };
    TMap<FString, FNativeListWork> WorkByList;

    auto ResolveTargetList = [&](const FString& MapPackage, const FString& LevelPackage) -> FString
    {
        const FString MapLeaf = FPackageName::GetLongPackageAssetName(MapPackage);
        FString MapBase = MapLeaf;
        MapBase.RemoveFromEnd(TEXT("_P"));
        const FString LevelLeaf = FPackageName::GetLongPackageAssetName(LevelPackage);
        TArray<FString> Candidates;
        if (LevelLeaf.StartsWith(MapBase + TEXT("_"), ESearchCase::CaseSensitive))
        {
            const FString Part = LevelLeaf.Mid(MapBase.Len());
            Candidates.Add(P4GamePlacementListPackage(LevelPackage, TEXT("AP_") + MapLeaf + Part));
        }
        Candidates.Add(P4GamePlacementListPackage(LevelPackage, TEXT("AP_") + MapLeaf + TEXT("_Objects")));
        Candidates.Add(P4GamePlacementListPackage(LevelPackage, TEXT("AP_") + MapLeaf + TEXT("_Objects_Day")));
        for (const FString& Candidate : Candidates)
            if (Inventory.Contains(FName(*Candidate)))
                return Candidate;
        if (UWorld* MapWorld = LoadObject<UWorld>(nullptr, *P4ObjectPathOf(MapPackage), nullptr, LOAD_NoWarn | LOAD_Quiet))
        {
            AWorldSettings* Settings = MapWorld->PersistentLevel ? MapWorld->PersistentLevel->GetWorldSettings(false) : nullptr;
            FArrayProperty* ListsField = Settings
                ? FindFProperty<FArrayProperty>(Settings->GetClass(), TEXT("ActorPlacementInfoListAssets"))
                : nullptr;
            FObjectPropertyBase* EntryField = ListsField ? CastField<FObjectPropertyBase>(ListsField->Inner) : nullptr;
            if (EntryField)
            {
                FScriptArrayHelper Lists(ListsField, ListsField->ContainerPtrToValuePtr<void>(Settings));
                for (int32 i = 0; i < Lists.Num(); ++i)
                {
                    UObject* Holder = EntryField->GetObjectPropertyValue(Lists.GetRawPtr(i));
                    FArrayProperty* AssetsField =
                        Holder ? CastField<FArrayProperty>(Holder->GetClass()->FindPropertyByName(TEXT("AssetList"))) : nullptr;
                    FObjectPropertyBase* AssetEntry =
                        AssetsField ? CastField<FObjectPropertyBase>(AssetsField->Inner) : nullptr;
                    if (!AssetEntry)
                        continue;
                    FScriptArrayHelper Assets(AssetsField, AssetsField->ContainerPtrToValuePtr<void>(Holder));
                    for (int32 j = 0; j < Assets.Num(); ++j)
                        if (UObject* Info = AssetEntry->GetObjectPropertyValue(Assets.GetRawPtr(j)))
                            return Info->GetOutermost()->GetName();
                }
            }
        }
        return FString();
    };

    // 1. Collect removals, moves, and blob option updates on stock AP_* lists.
    for (int32 Index = 0; Index < Groups.Num(); ++Index)
    {
        for (const auto& Pair : Maps[Index].PlacementChanges)
        {
            const FString ListPackage = UTF8_TO_TCHAR(Pair.first.c_str());
            const P4MapKit::Export::PlacementEdit& Edit = Pair.second;
            if (Edit.Remove.empty() && Edit.Move.empty() && Edit.Set.empty())
                continue;
            FNativeListWork& Work = WorkByList.FindOrAdd(ListPackage);
            Work.MapPackage = Groups[Index].Map;
            for (uint64 Id : Edit.Remove)
                Work.Patch.Remove.AddUnique(Id);
            for (const auto& Move : Edit.Move)
            {
                const auto& T = Move.second;
                const FTransform Place(FRotator(T.Rotation[0], T.Rotation[1], T.Rotation[2]).Quaternion(),
                    FVector(T.Location[0], T.Location[1], T.Location[2]),
                    FVector(T.Scale[0], T.Scale[1], T.Scale[2]));
                Work.Patch.Move.Add(Move.first, Place);
            }
            for (const auto& Set : Edit.Set)
            {
                TMap<FString, TArray<uint8>>& Blobs = Work.Patch.SetBlobs.FindOrAdd(Set.first);
                for (const auto& Blob : Set.second)
                    Blobs.Add(UTF8_TO_TCHAR(Blob.first.c_str()),
                        TArray<uint8>(Blob.second.data(), int32(Blob.second.size())));
            }
        }
    }

    // 2. Collect added gameplay actors and map each to its target stock AP_* list.
    for (const FLevelEdit& Edit : Edits)
    {
        if (!Edit.Placed.Num())
            continue;
        const FString MapPackage = Groups[Edit.MapIndex].Map;
        const FString TargetList = ResolveTargetList(MapPackage, Edit.Package);
        if (TargetList.IsEmpty())
            return Fail(TEXT("No stock placement list (AP_*) was found for ") + FPackageName::GetShortName(MapPackage) +
                TEXT(" to hold added gameplay objects without Tsuchi."));
        FNativeListWork& Work = WorkByList.FindOrAdd(TargetList);
        Work.MapPackage = MapPackage;
        const bool bNight =
            P4MapKit::NewArea::TimeOf(TCHAR_TO_UTF8(*FPackageName::GetLongPackageAssetName(Edit.Package))) ==
            P4MapKit::NewArea::Time::Night;
        TArray<AActor*>& Bucket = bNight ? Work.AddedNight : Work.AddedDay;
        Bucket.Append(Edit.Placed);
    }

    if (!WorkByList.Num())
        return true;

    TArray<FString> ListPackages;
    WorkByList.GetKeys(ListPackages);
    ListPackages.Sort();
    for (const FString& ListPackage : ListPackages)
    {
        FNativeListWork& Work = WorkByList[ListPackage];
        UObject* Asset = LoadObject<UObject>(nullptr, *P4ObjectPathOf(ListPackage));
        if (!Asset)
            return Fail(TEXT("Missing game placement list: ") + ListPackage +
                TEXT(". Import it in Kadan Import and export again."));
        TArray<FP4PlacementList> Built;
        ON_SCOPE_EXIT
        {
            for (FP4PlacementList& One : Built)
                P4ReleasePlacementList(One);
        };
        const FString ListLeaf = FPackageName::GetShortName(ListPackage);
        const auto BuildAdded = [&](const TArray<AActor*>& Actors, bool bNightly, const TCHAR* Suffix) -> bool
        {
            if (!Actors.Num())
                return true;
            FP4PlacementList& Made = Built.Emplace_GetRef();
            if (!P4BuildPlacementList(Request.Mod.Id, Names.PackageRoot, Work.MapPackage, Actors, Made, Error, false,
                    TEXT("_") + ListLeaf + Suffix, bNightly, true))
                return Fail(Error);
            Result.Told.Append(Made.Told);
            if (!PlacedClassesShip(Made))
                return false;
            Result.PlacementRows.Append(Made.Rows);
            Work.Patch.AppendFromAssets.Add(Made.Asset.Get());
            return true;
        };
        if (!BuildAdded(Work.AddedDay, false, TEXT("")) || !BuildAdded(Work.AddedNight, true, TEXT("_Night")))
            return false;

        FP4ScopedPlacementPatch ScopedPatch;
        if (!ScopedPatch.Apply(Asset, Work.Patch, Error))
            return Fail(Error);
        FString Base;
        if (!P4CookGameAssetWhole(Asset, Stage, Base, Error) || !Follow(ListPackage, Base + TEXT(".uasset")))
            return Fail(Error.IsEmpty() ? TEXT("An edited placement list could not be cooked whole: ") + ListPackage : Error);
        Result.Replacements.Add(ListPackage);
        Result.ReplacementFiles.Add(FString());
        Result.ReplacementKinds.Add(TEXT("edited-game-placement-list"));
        Result.ReplacementClasses.Add(Asset->GetClass()->GetPathName());
        Result.ReplacementGeneratedClasses.Add(FString());
        Result.ReplacementNativeParents.Add(FString());
        Result.Told.Add(FString::Printf(
            TEXT("%s is shipped whole at the game's path with your gameplay object changes. Another mod that edits this placement list replaces it."),
            *ListLeaf));
    }
    return true;
}

bool FP4ExportRun::CookOwnPackages()
{
    // The creator's own packages: the selection's and every one a cooked package names, followed until
    // everything named is the game's or cooked here.
    // A level of the creator's own joins the map the export names, or the only edited map.
    auto CreatorLevelMap = [&]() -> P4MapKit::Export::MapEdit&
    {
        const std::string Package = Request.MapPackage.IsEmpty() && Maps.size() == 1
            ? Maps[0].Package
            : std::string(TCHAR_TO_UTF8(*Request.MapPackage));
        for (auto& Each : Maps)
            if (Each.Package == Package)
                return Each;
        Maps.emplace_back();
        Maps.back().Package = Package;
        return Maps.back();
    };
    TArray<FString> CreatorLevels;
    for (int32 Index = 0; Index < Own.Num(); ++Index)
    {
        const FString Package = Own[Index];
        if (!P4ReportExportStage(EP4ExportStage::Cooking,
                FString::Printf(TEXT("(%d / %d) %s"), Index + 1, Own.Num(), *FPackageName::GetShortName(Package)),
                Error))
        {
            return Fail(Error);
        }
        UObject* Asset = LoadObject<UObject>(nullptr, *P4ObjectPathOf(Package));
        FP4ExportAvailability Availability;
        if (Materials->IsRuntimeAsset(Asset))
            Availability.Route = EP4ExportAssetRoute::CreatorMaterialInstance;
        else
            Availability = AssetAvailability(Asset, Request.Mod, CustomMaterials);
        if (!Materials->IsRuntimeAsset(Asset) && !Materials->Remap(Asset, Error))
            return Fail(Error);
        bool Cooked = false;
        switch (Availability.Route)
        {
            case EP4ExportAssetRoute::CreatorSound:
                if (!SoundSources.Contains(Package))
                    return Fail(Package +
                        TEXT(
                            " is a source sound used by a cooked package. Play the sound bank through Tsuchi instead."));
                Sounds.Add(CastChecked<USoundWave>(Asset));
                continue;
            case EP4ExportAssetRoute::CreatorTexture:
                Cooked = CookTexture(CastChecked<UTexture>(Asset), Stage, Error);
                Textures.Add(CastChecked<UTexture>(Asset));
                // CookTexture cooks a volume texture uncompressed, which can make it large: the creator sees its size.
                if (Cooked && Asset->IsA<UVolumeTexture>())
                {
                    const FString Base = CookedBase(Stage, Package);
                    int64 Bytes = 0;
                    for (const TCHAR* Extension : {TEXT(".uasset"), TEXT(".uexp"), TEXT(".ubulk")})
                        Bytes += FMath::Max<int64>(IFileManager::Get().FileSize(*(Base + Extension)), 0);
                    Result.Told.Add(FString::Printf(TEXT("%s is a volume texture, cooked uncompressed (%.1f MB): the ")
                                                    TEXT("game has no compressed volume textures."),
                        *FPackageName::GetShortName(Package), double(Bytes) / (1024.0 * 1024.0)));
                }
                break;
            case EP4ExportAssetRoute::CreatorData:
                Cooked = CookObject(Asset, Stage, Error);
                break;
            case EP4ExportAssetRoute::CreatorStaticMesh:
            case EP4ExportAssetRoute::CreatorBlueprint:
            case EP4ExportAssetRoute::GameActorBlueprint:
            case EP4ExportAssetRoute::CreatorSkinned:
            case EP4ExportAssetRoute::CreatorMaterialInstance:
                // A runtime copy of a creator material is cooked with no shader map of the editor's, then Kadan's own goes in.
                if (Materials->IsRuntimeAsset(Asset))
                    Materials->BeginCook(Asset, CookTarget());
                Cooked = CookObject(Asset, Stage, Error) &&
                    (!Materials->IsRuntimeAsset(Asset) ||
                        Materials->WriteCookedBlock(Asset, CookedBase(Stage, Package), Error));
                break;
            case EP4ExportAssetRoute::CreatorLighting:
                // Save the registry with its native light GUID/channel records and
                // light/shadow textures in the same package, rather than reimporting it.
                Cooked = CookObject(Asset, Stage, Error);
                if (Cooked)
                    Result.BakedLighting.AddUnique(Package);
                break;
            case EP4ExportAssetRoute::PreviewObject:
                // Derived light/shadow textures can be subclasses or share a
                // registry package. Preserve native cooking without claiming the
                // ordinary single-export Texture2D readback contract for them.
                if (P4IsGamePreviewDerivedCopy(Asset) && Asset->IsA<UTexture2D>())
                    Cooked = CookTexture(CastChecked<UTexture2D>(Asset), Stage, Error);
                else
                    Cooked = CookObject(Asset, Stage, Error);
                break;
            case EP4ExportAssetRoute::CreatorLevel:
            {
                // An area's, a cave floor's or a stage's gameplay objects are in its placement list instead
                // (BuildDestinations). A level the game opens as a map brings the navigation Pikmin walk by, built in
                // it for the game's three sizes. It is built again here while its placed objects are still in the
                // scene: a gate marks the ground under it, as it does in the game's own maps.
                if (DestinationWorlds.Contains(Package))
                {
                    FString NavigationTold, NavigationWhy;
                    if (!P4LevelGameNavigation(
                            Cast<UWorld>(Asset), true, NavigationTold, NavigationWhy, OlimarWorlds.Contains(Package)))
                        return Fail(NavigationWhy);
                    Result.Told.AddUnique(NavigationTold);
                }
                FP4CookGameNavigationSettings NavigationSettings(Cast<UWorld>(Asset));
                const auto* Left = LeftOutOfCook.Find(Package);
                FP4LeaveOutOfSave Leave(Left ? *Left : TArray<TWeakObjectPtr<AActor>>());
                // A challenge's game rule names the stage's medal table in the cooked level only.
                const auto* Medal = MedalTables.Find(Package);
                if (Medal && !Medal->Key.IsValid())
                    return Fail(Package + TEXT(" lost the game rule that names its challenge's medals. Export again."));
                FP4PointRuleAtMedals Point(Medal ? Medal->Key.Get() : nullptr, Medal ? Medal->Value : nullptr);
                // An area's, a cave floor's or a stage's level names its own list of placement lists in the cooked
                // level only. Without one the game makes none of the map's placed objects, and Tsuchi gives it no list.
                const auto* Lists = OwnPlacementLists.Find(Package);
                if (Lists && !Lists->IsValid())
                    return Fail(Package + TEXT(" lost its list of placement lists. Export again."));
                FP4NameOwnPlacementLists Named(Cast<UWorld>(Asset), Lists ? Lists->Get() : nullptr);
                if (Lists && !Named.Named())
                    return Fail(Package + TEXT(" has World Settings that are not the game's, so the game would place none of its objects. Set up the project from Kadan's Import page, then open the level and save it."));
                if (Lists && !Named.Added())
                    Result.Told.AddUnique(FString::Printf(
                        TEXT("%s already names a list of placement lists in its World Settings (Actor Placement Info List Assets), so the game makes that list's objects and none of the ones export put in the level's own list. Empty that setting and export again."),
                        *FPackageName::GetShortName(Package)));
                // A placed object that stays in the cooked level, such as a gate made as the child of an actor that is
                // not placed, is as the game's own levels hold it. The ones left out above are left alone.
                FP4CookMovableRoots Movable(Cast<UWorld>(Asset));
                FP4CookGateWalls Walls(Cast<UWorld>(Asset));
                FP4CookEnvSkyLightSource EnvSkyLight(Cast<UWorld>(Asset));
                Cooked = CookObject(Asset, Stage, Error);
                if (Cooked)
                {
                    if (!DestinationLevels.Contains(Package))
                        CreatorLevels.AddUnique(Package);
                    Result.Levels.AddUnique(Package);
                }
                break;
            }
            default:
                return Fail(Package + TEXT(" cannot be exported. ") + Availability.Reason);
        }
        if (!Cooked ||
            !Follow(Package,
                CookedBase(Stage, Package) +
                    (Availability.Route == EP4ExportAssetRoute::CreatorLevel ? TEXT(".umap") : TEXT(".uasset"))))
            return Fail(Error);
        if (Availability.Route == EP4ExportAssetRoute::CreatorStaticMesh)
        {
            const FString Colors = P4IgnoredVertexColorsNote(Cast<UStaticMesh>(Asset));
            if (!Colors.IsEmpty())
                Result.Told.AddUnique(Colors);
        }
        FP4GameReplacement Replaced;
        if (P4IsGameReplacement(Asset, &Replaced) && !Result.Replacements.Contains(Package))
        {
            Result.Replacements.Add(Package);
            Result.ReplacementFiles.Add(FPaths::GetCleanFilename(Replaced.File));
            Result.ReplacementKinds.Add(Replaced.Kind);
            Result.ReplacementClasses.Add(Replaced.Class);
            Result.ReplacementGeneratedClasses.Add(Replaced.GeneratedClass);
            Result.ReplacementNativeParents.Add(Replaced.NativeParent);
            Result.Told.Add(
                FString::Printf(TEXT("%s is shipped whole at the game's path."), *FPackageName::GetShortName(Package)));
        }
    }
    if (Request.PreviewOnly)
        return true;
    TArray<FString> Roots;
    if (!CreatorRootLevels(CreatorLevels, Roots))
        return false;
    for (const FString& Level : Roots)
        CreatorLevelMap().Levels.push_back(TCHAR_TO_UTF8(*Level));
    return true;
}

bool FP4ExportRun::CreatorRootLevels(const TArray<FString>& Levels, TArray<FString>& Roots)
{
    // A level of the creator's that another of them streams is loaded by that level, as the engine does, so
    // only the levels nothing streams are the map's. Tsuchi refuses a level that comes twice.
    TSet<FString> Streamed;
    for (const FString& Package : Levels)
    {
        const UWorld* World = LoadObject<UWorld>(nullptr, *P4ObjectPathOf(Package), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (!World)
            return Fail(Package + TEXT(" could not be loaded again after it was cooked."));
        for (const ULevelStreaming* Streaming : World->GetStreamingLevels())
            if (Streaming)
                Streamed.Add(Streaming->GetWorldAssetPackageName());
    }
    for (const FString& Package : Levels)
        if (!Streamed.Contains(Package))
            Roots.Add(Package);
    if (Levels.Num() && !Roots.Num())
        return Fail(TEXT("Your levels stream each other in a loop, so none of them can be the one the map loads."));
    return true;
}
