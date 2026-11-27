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
};

KADAN_API FText P4LevelKindName(EP4LevelKind Kind);

struct FP4NewLevelResult
{
    // Package paths of what was made: the persistent level, its sublevels and the form.
    FString World, Form;
    TArray<FString> Sublevels;
    // What New level or Set up put in, in words ("the game rule"), and what it could not do.
    TArray<FString> Added, Problems;
};

struct FP4NewLevelOptions
{
    // Open the level in the editor and build its navigation there (the menu does; tests do not).
    bool Open = true;
    // Import the game classes the project lacks from the game's files (the menu does; tests place their own).
    bool ImportClasses = true;
};

// Makes a level of the kind in the mod's content: its persistent level and sublevels, the game's actors with the
// values the game's own levels give them, a starter floor, the world settings, and the matching form (New area or
// Dandori stage) pointing at it. Id is the level's short ID, which names the form and, for a stage, the level.
// Everything made is saved. Error says what to change when nothing could be made.
KADAN_API bool P4MakeNewLevel(EP4LevelKind Kind, const FP4ModDescriptor& Mod, const FString& Id,
    const FP4NewLevelOptions& Options, FP4NewLevelResult& Out, FString& Error);

// Puts into a level what its kind needs and it lacks: the game's actors (counted by class), the navigation bounds
// and the world settings it has not set, then builds its navigation. Sublevels named so the game hides them are
// told. The level is left unsaved for the creator to look at.
KADAN_API bool P4SetUpLevel(UWorld* World, EP4LevelKind Kind, bool BuildNavigation, FP4NewLevelResult& Out, FString& Error);

// Places an actor of Class in the open level's sublevel named <base>_<Part> (the level itself for an empty Part) and
// saves that level. Null when the class or the sublevel is not there.
KADAN_API AActor* P4PlaceInLevel(UWorld* World, const FString& ClassPath, const FString& Part, const FVector& Location, float Yaw);

// The Kadan menu's New level and Set up level entries.
class FMenuBuilder;
void P4NewLevelMenu(FMenuBuilder& Menu);
