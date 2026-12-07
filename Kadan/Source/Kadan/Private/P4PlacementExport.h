#pragma once
#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
#include "P4ExportDriver.h"

class AActor;
class USceneComponent;
class UWorld;

// A gameplay object: an actor of one of the game's actor classes (GActor). The game saves what it
// makes of these only when they come from a placement list, so export puts them in one, never in a level.
KADAN_API bool P4IsGameplayActor(const AActor* Actor);
// A player's captain (the game's GAvatar or a class of it). The game's levels place it in their Player sublevel,
// never in a placement list, so a new area keeps it in its level.
KADAN_API bool P4IsCaptain(const AActor* Actor);
// One of a base's objects: the ship, a camp or an Onion (an actor with the game's PodAIComponent,
// AreaBaseCampComponent or OnyonAIComponent). The game places the player at the base when a world starts, so these
// have to be among the generators it makes then: in the level's own list (docs/internals/game-levels.md).
KADAN_API bool P4IsBaseObject(const AActor* Actor);
// Why a placed gameplay object cannot be a row of a placement list. Empty when it can.
KADAN_API FString P4PlacementIssue(const AActor* Actor);

// The placement list of one map: an ActorPlacementInfoAsset whose first row is the mark row, and an
// ActorPlacementInfoListAsset that holds it. Both live in packages of the mod's own that exist only in
// memory until they are cooked; P4ReleasePlacementList takes them out again.
// A level's own list (bOwn) is the ActorPlacementInfoAsset alone, with no mark row: the level's own list of
// placement lists names it, the game makes its generators as the world starts, and Tsuchi gives it nothing.
struct FP4PlacementList
{
    FString Package, ListPackage;
    TStrongObjectPtr<UObject> Asset, ListAsset;
    bool bOwn = false;
    uint64 MarkId = 0;
    TArray<FP4PlacementRow> Rows;
    // What the creator set that the rows do not hold, one line each, for the export's notices.
    TArray<FString> Told;
    // How many of each exploration category the placed objects make, as core/explore_counts.h counts them: the
    // rows' kinds, the creatures (TekiDay) and what the objects drop for sure. Only categories with some are named.
    TMap<FString, int32> Counts;
};

// Builds the list for the gameplay objects placed in the edits of MapPackage. Each row names its class by
// path, takes the actor's place, team and generator settings, what it counts for in exploration, and gets a
// placement number of the mod's own.
// A blob is written only when the creator changed one of its options, in full, from the actor's values.
// Explore is for a map whose counts export writes from the list (a new area): the rows then name what they count
// for. A game map's rows count for nothing, as its counts asset is the game's and holds the game's totals.
// A map can have several lists, each with a Part of its own ("_Night"), which goes into the list's name and its
// numbers, so no two lists of the map share a number. Nightly is for a Night Expedition's objects, which come back
// every night, as the game's do, unless the creator changed an object's RebirthInfo.
// Own makes a level's own list. Its rows have the numbers they would have in a list with a mark row, so a save
// that got these objects from a list Tsuchi gave has their generators under the same numbers.
KADAN_API bool P4BuildPlacementList(const FString& ModId, const FString& PackageRoot, const FString& MapPackage,
    const TArray<AActor*>& Actors, FP4PlacementList& Out, FString& Error, bool Explore = false,
    const FString& Part = FString(), bool Nightly = false, bool Own = false);
KADAN_API void P4ReleasePlacementList(FP4PlacementList& List);

// While it lives, the actors' components stand where the editor puts them in the map MapPackage, or with no map, where
// the numbers of their own level put them. UE 4.26 does not save a component's world transform but works it out when
// it registers the component. The editor does not register the components of a sublevel it hides, and it registers
// those of a level loaded without its map in a world of the level's own, without the transform the map streams it
// with. Components that are not registered, and those of a level the map moves that the editor has not moved, get the
// transform registering them in the map would give. Registered ones get theirs back when it ends. Nothing is
// registered, marked dirty or saved.
class KADAN_API FP4PlaceInMap
{
public:
    FP4PlaceInMap(const TArray<AActor*>& Actors, const FString& MapPackage);
    ~FP4PlaceInMap();
    FP4PlaceInMap(const FP4PlaceInMap&) = delete;
    FP4PlaceInMap& operator=(const FP4PlaceInMap&) = delete;

private:
    TArray<TPair<TWeakObjectPtr<USceneComponent>, FTransform>> Kept;
};

// Leaves actors out of the packages saved while it lives: each actor and every object inside it is transient for the
// length of the scope, so a save writes neither them nor a reference to them, and the saved level the creator has
// keeps them. An object that was transient before stays so. Export uses it to cook an area's level without the
// gameplay objects its placement list holds.
class KADAN_API FP4LeaveOutOfSave
{
public:
    explicit FP4LeaveOutOfSave(const TArray<TWeakObjectPtr<AActor>>& Actors);
    ~FP4LeaveOutOfSave();
    FP4LeaveOutOfSave(const FP4LeaveOutOfSave&) = delete;
    FP4LeaveOutOfSave& operator=(const FP4LeaveOutOfSave&) = delete;

private:
    TArray<TWeakObjectPtr<UObject>> Marked;
};

// A row of one of the game's placement lists, as the game's file has it: its number, its class, its versions
// and every blob that is not empty, by the row's name and half ("AI.Static").
struct FP4GamePlacementRow
{
    uint64 Id = 0;
    FString List, Class;
    uint64 AssetVersion = 0, GeneratorVersion = 0;
    TMap<FString, TArray<uint8>> Blobs;
};
// Reads the rows of every placement list (AP_*) in a folder of the game's files.
KADAN_API bool P4ReadGamePlacementLists(const FString& Folder, TArray<FP4GamePlacementRow>& Rows, FString& Error);
// The folder of the game's files that holds the placement lists of the map a level belongs to, or empty.
KADAN_API FString P4GamePlacementFolder(const FString& GameRoot, const FString& LevelPackage);
// The same in the game folder of the import settings, or else in the copy the import converted from the game's
// containers into this project, as export reads them. Empty when neither has them.
KADAN_API FString P4MapPlacementFolder(const FString& GameFolder, const FString& LevelPackage);

// The fields of the actor's row that the game takes from the actor's components, each compared with what Kadan's
// filler takes from the actor (P4PlacementFillers.h): how many were compared; a line in Differences for each that
// differs or could not be filled.
KADAN_API int32 P4PlacementFilledFields(AActor* Actor, const FP4GamePlacementRow& Row, TArray<FString>& Differences);

// What a level's gameplay objects took from the game's placement lists.
struct FP4PlacementOptionsReport
{
    // The gameplay objects that have a row, and the values set from the rows' blobs.
    int32 Rows = 0, Values = 0;
    TArray<AActor*> Changed;
    // Gameplay objects without a row, by name.
    TArray<FString> WithoutRow;
    // Blobs whose layout is not read yet, by class and blob ("GDemoAreaBox_C DemoTrigger.Static"), with how many.
    TMap<FString, int32> NotRead;
    // Values that could not be set or that the actor does not hold as the game has them, one line each.
    TArray<FString> NotHeld;
};
// Gives the gameplay objects of an imported level the values the game's placement lists hold for them.
KADAN_API FP4PlacementOptionsReport P4ApplyGamePlacementOptions(UWorld* World, const TArray<FP4GamePlacementRow>& Rows);
// The row of the game's placement lists for a gameplay object, by its placement number. Null when it has none.
KADAN_API const FP4GamePlacementRow* P4GamePlacementRowOf(const AActor* Actor, const TArray<FP4GamePlacementRow>& Rows, FString* Why = nullptr);
// The same by what the actor was: its placement number, the name of its level and its class path.
KADAN_API const FP4GamePlacementRow* P4GamePlacementRowFor(uint64 Id, const FString& Level, const FString& Class,
    const TArray<FP4GamePlacementRow>& Rows, FString* Why = nullptr);
// The package of one of the game's placement lists (List is its asset name, AP_...) of the map a level belongs to.
KADAN_API FString P4GamePlacementListPackage(const FString& LevelPackage, const FString& List);

struct FP4LevelChangesResult;
// The game rows behind the gameplay objects a level edit moves, changes or removes, by actor name. Rows are the
// game's rows of the level's map (P4ReadGamePlacementLists); null when they could not be found, which refuses an
// edit of a gameplay object that has a placement number.
KADAN_API bool P4GameRowsOfLevelEdit(UWorld* World, const FP4LevelChangesResult& Changes, const TArray<FP4GamePlacementRow>* Rows,
    TMap<FString, FP4GameRowEdit>& Out, FString& Error);
// A property the creator changed on an actor or on one of its parts, as the level's changes name it.
struct FP4ChangedProperty
{
    UObject* Object = nullptr;
    const FProperty* Property = nullptr;
};
// The blobs of one of the game's rows that a changed gameplay object gives anew. A blob of the row is read as the
// game has it, and each of its fields that a changed property holds takes the actor's value; a blob the row does not
// have is made whole from the actor, as for a placed object. Out: the blobs that differ from the row's, by name
// ("AI.Static"), written at the row's versions. Left: the changed properties that do not reach the game, each with
// why, as "Component.Property: why". False only when the actor cannot be read.
KADAN_API bool P4GameRowBlobChanges(AActor* Actor, const FP4GamePlacementRow& Row,
    const TArray<FP4ChangedProperty>& Changed, TMap<FString, TArray<uint8>>& Out, TArray<FString>& Left,
    FString& Error);
// Where a gameplay object's values differ from what its row's decoded blobs say, one line each. Fields that the
// stream counts or that no property holds are left out; blobs that are not read are told as such.
KADAN_API TArray<FString> P4PlacementOptionDifferences(AActor* Actor, const FP4GamePlacementRow& Row);

// Edits to apply temporarily to one of the game's ActorPlacementInfoAsset packages when cooking a stock
// placement list whole (Without Tsuchi): removed row IDs, moved row transforms, updated serialized option blobs,
// and newly built ActorPlacementInfoAssets whose rows are appended.
struct FP4NativePlacementPatch
{
    TArray<uint64> Remove;
    TMap<uint64, FTransform> Move;
    TMap<uint64, TMap<FString, TArray<uint8>>> SetBlobs;
    TArray<UObject*> AppendFromAssets;
};

// Temporarily applies an FP4NativePlacementPatch to a loaded ActorPlacementInfoAsset's ActorGeneratorList
// in memory for cooking, restoring the exact original rows on destruction without dirtying the package.
class KADAN_API FP4ScopedPlacementPatch
{
public:
    FP4ScopedPlacementPatch() = default;
    ~FP4ScopedPlacementPatch();
    FP4ScopedPlacementPatch(const FP4ScopedPlacementPatch&) = delete;
    FP4ScopedPlacementPatch& operator=(const FP4ScopedPlacementPatch&) = delete;
    bool Apply(UObject* Asset, const FP4NativePlacementPatch& Patch, FString& Error);

private:
    TWeakObjectPtr<UObject> Target;
    FArrayProperty* RowsProp = nullptr;
    TArray<uint8> BackupStorage;
    int32 BackupCount = 0;
    bool bApplied = false;
};
