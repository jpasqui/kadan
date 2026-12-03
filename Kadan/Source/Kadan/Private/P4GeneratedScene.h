#pragma once
#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

// Game assets that export makes for a destination the creator declared (a Dandori stage, an area) and the creator
// never saves: scenes, placement counts and tables. They exist only in memory, in packages of the mod's own, until
// export cooks them, and go when this object goes. A game scene they name is the game's at its own path; when the
// project has not imported it, a stand-in there makes the reference, and is never cooked.
class KADAN_API FP4GeneratedPackages
{
public:
    FP4GeneratedPackages() = default;
    FP4GeneratedPackages(const FP4GeneratedPackages&) = delete;
    FP4GeneratedPackages& operator=(const FP4GeneratedPackages&) = delete;
    ~FP4GeneratedPackages() { Release(); }

    // A new object of Class in a new package. Null, with Error, when the path is taken.
    UObject* Make(const FString& Package, UClass* Class, FString& Error);
    // A new table of the row type, which it has from the start: Unreal reports an error when it destroys a table
    // without one, and a refused export drops the tables it has not filled.
    class UDataTable* MakeTable(const FString& Package, UScriptStruct* Row, FString& Error);
    // The game's object at ObjectPath, of Class: the project's, or a stand-in.
    UObject* Game(const FString& ObjectPath, UClass* Class, FString& Error);
    void Release();
    bool IsEmpty() const { return Made.Num() == 0; }

    // The objects made, in the order made, and their packages: the ones export cooks.
    TArray<UObject*> Objects() const;
    TArray<FString> Packages() const;

private:
    TArray<TStrongObjectPtr<UPackage>> Owned;
    TArray<TStrongObjectPtr<UObject>> Made;
    TArray<TStrongObjectPtr<UPackage>> StandInPackages;
    TArray<TStrongObjectPtr<UObject>> StandIns;
};

// Names a list of placement lists in a level's World Settings while it lives (ActorPlacementInfoListAssets), so a
// save made inside the scope writes it and the creator's level keeps its own. The game makes a map's placed objects
// only when its World Settings name at least one such list, and Tsuchi gives a mod's lists only to a map whose
// objects the game has made (docs/internals/game-levels.md). A level that names a list already keeps it.
class KADAN_API FP4NameOwnPlacementLists
{
public:
    FP4NameOwnPlacementLists(class UWorld* World, UObject* Lists);
    ~FP4NameOwnPlacementLists();
    FP4NameOwnPlacementLists(const FP4NameOwnPlacementLists&) = delete;
    FP4NameOwnPlacementLists& operator=(const FP4NameOwnPlacementLists&) = delete;
    // False when the level's World Settings are not the game's, which have nowhere to name a list.
    bool Named() const { return bNamed; }
    // False when the level already named a list, which it keeps in place of this one.
    bool Added() const { return bAdded; }

private:
    TWeakObjectPtr<UObject> Settings;
    bool bNamed = false, bAdded = false;
};

// The game's types a generated scene uses, by name. Null when the project lacks the game's types.
KADAN_API UClass* P4GameClassNamed(const TCHAR* Name);
KADAN_API UScriptStruct* P4GameStructNamed(const TCHAR* Name);

// Writes a game scene: its parent, the game's SPDefault procedure, and for a floor or an area its fixed level and
// counts. WorldPackage and Counts are empty and null for a parent scene. docs/internals/game-levels.md says what the game's
// own scenes hold.
KADAN_API bool P4WriteGameScene(
    UObject* Scene, UObject* Parent, const FString& WorldPackage, UObject* Counts, FString& Error);
// Writes placement counts with every explore category at zero, as the game's counts assets hold them; the game
// indexes each category without checking it. Version is the game's counts format version.
KADAN_API bool P4WriteEmptyCounts(UObject* Counts, uint64 Version, FString& Error);
// The same with how many of each category a level holds, by the category's name (Otakara, TekiDay); a category it
// does not name is 0, and a name the game does not have is refused. core/explore_counts.h says what counts.
KADAN_API bool P4WriteCounts(UObject* Counts, uint64 Version, const TMap<FString, int32>& Of, FString& Error);
