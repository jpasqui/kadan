#pragma once
#include "CoreMinimal.h"

class UWorld;
struct FP4ModDescriptor;

// The kinds of level New level makes and Set up checks (core/new_level.h has each one's recipe).
enum class EP4LevelKind : uint8
{
    Area,
    Challenge,
    HubBattle,
    TitleBattle,
    // An area with a Night Expedition.
    NightArea,
    // New level makes all of a cave's floors. Set up level sets up one that has a hole to the next.
    Cave,
    // Set up level only: a cave's last floor, which has the way out.
    CaveLastFloor,
};

// The kind's name in Kadan's menus, and one line on what it is: a stage's says whose list in the game it joins.
KADAN_API FText P4LevelKindName(EP4LevelKind Kind);
KADAN_API FText P4LevelKindTip(EP4LevelKind Kind);

struct FP4NewLevelResult
{
    // Package paths of what was made: the persistent level (a cave's first floor), the sublevels of every level made,
    // and the form. Floors holds a cave's floors in order.
    FString World, Form;
    TArray<FString> Sublevels, Floors;
    // What New level or Set up put in, in words ("the game rule"), and what it could not do.
    TArray<FString> Added, Problems;
};

struct FP4NewLevelOptions
{
    // Open the level in the editor and build its navigation there (the menu does; tests do not).
    bool Open = true;
    // Import what the level needs of the game's and the project lacks from the game's files: the classes it places
    // and the objects its values name (the menu does; tests place their own).
    bool ImportClasses = true;
    // Ask about unsaved changes first, and stop when the creator cancels (the menu does). A test that other tests
    // ran before does not: an editor without anyone at it answers as if they cancelled.
    bool AskToSave = true;
    // How many floors a new cave has, 1 to 16.
    int32 Floors = 2;
    // Area play modes (applied to UP4NewArea when creating an Area or NightArea).
    bool bExplore = true;
    bool bOlimar = false;
    // Optional stock persistent map package (e.g. /Game/Carrot4/Maps/Main/Area/Area002/Area002_P) to copy
    // lighting, sky and theme settings from. Empty uses the kind's built-in default recipe.
    FString BaseLevel;
};

struct FP4SetUpLevelOptions
{
    bool BuildNavigation = true;
    // Optional stock persistent map package to base lighting, sky and theme settings on. Empty uses the kind's default.
    FString BaseLevel;
    // When true, updates an existing BP_EnvController, BP_CarrotSkySphere and Lightmass settings in the open level
    // to match the chosen base level (or kind's default), instead of only placing missing actors.
    bool UpdateExistingEnvironment = false;
};

struct FP4BaseLevelEntry
{
    // Empty package represents the kind's built-in default recipe.
    FString Package, Label;
    bool MatchesKind = true;
};

// Lists stock persistent maps available to base lighting and settings on. Always begins with the kind's built-in
// default entry, even when no game containers or extracted folder are configured (Error then gives a hint).
KADAN_API bool P4ListBaseLevels(EP4LevelKind Kind, bool IncludeAll, TArray<FP4BaseLevelEntry>& Out, FString& Error);

// Makes a level of the kind in the mod's content: its persistent level and sublevels, the game's actors with the
// values the game's own levels give them, a starter floor, the world settings, and the matching form (New area,
// Dandori stage or New cave) pointing at it. A cave gets such a level for each floor, and its first one is left open. Id is the level's short ID, which names the form and, for a stage, the level.
// Everything made is saved. Error says what to change when nothing could be made, as when the project lacks one of
// the game's classes or one of the objects the level's values name (its environment, its sky's material).
KADAN_API bool P4MakeNewLevel(EP4LevelKind Kind, const FP4ModDescriptor& Mod, const FString& Id,
    const FP4NewLevelOptions& Options, FP4NewLevelResult& Out, FString& Error);
// Whether New level could start on the ID: the checks P4MakeNewLevel makes before it imports or makes anything (the
// ID's form, the number of floors, and that none of the level's packages is there already). Error says what to change.
KADAN_API bool P4CheckNewLevel(EP4LevelKind Kind, const FP4ModDescriptor& Mod, const FString& Id,
    const FP4NewLevelOptions& Options, FString& Error);

// Puts into a level what its kind needs and it lacks: the game's actors (counted by class), the navigation bounds
// and the world settings it has not set, then builds its navigation. Sublevels named so the game hides them are
// told, and so is a value whose object the project still lacks after the import. The level is left unsaved for the
// creator to look at.
KADAN_API bool P4SetUpLevel(UWorld* World, EP4LevelKind Kind, bool BuildNavigation, FP4NewLevelResult& Out, FString& Error);
KADAN_API bool P4SetUpLevel(UWorld* World, EP4LevelKind Kind, const FP4SetUpLevelOptions& Options,
    FP4NewLevelResult& Out, FString& Error);

// Places an actor of Class in the open level's sublevel named <base>_<Part> (the level itself for an empty Part) and
// saves that level. Null when the class or the sublevel is not there.
KADAN_API AActor* P4PlaceInLevel(UWorld* World, const FString& ClassPath, const FString& Part, const FVector& Location, float Yaw);

// Places navigation bounds of Size (in cm) around the level's origin, with the brush the editor's own volume tools
// make. Null when the level is not in a world.
KADAN_API AActor* P4PlaceNavigationBounds(ULevel* Level, const FVector& Size);

// The Kadan menu's New level and Set up level entries.
class FMenuBuilder;
void P4NewLevelMenu(FMenuBuilder& Menu);

class UP4NewCave;
// Adds one new floor level (with sublevels) to an existing cave form, appending it to Cave->Floors and saving.
KADAN_API bool P4AddFloorToCave(UP4NewCave* Cave, FP4NewLevelResult& Out, FString& Error);

// The New level and Set up level dialogs for a kind, in windows that are not shown yet. The menu shows them modal.
class SWindow;
KADAN_API TSharedRef<SWindow> P4NewLevelWindow(EP4LevelKind Kind = EP4LevelKind::Area);
KADAN_API TSharedRef<SWindow> P4SetUpLevelWindow(EP4LevelKind Kind = EP4LevelKind::Area);
