#pragma once
#include "CoreMinimal.h"
#include "P4MapKitCore/navigation_map_export.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class ULevel;
class UWorld;
struct FP4LevelChangesResult;
struct FP4KadanImportSettings;

// An actor whose only part in the map is what it does to the navigation: a link, a modifier volume or
// the bounds the navigation is built in. Export builds what it does into the map's navigation file
// and does not put the actor into a level of the mod's own.
KADAN_API bool P4IsNavigationOnlyActor(const AActor* Actor);

// Whether an edit of one of the game's levels changes where Pikmin can walk: an actor of the game's
// taken out, or an actor added, moved or changed that the navigation build takes into account.
// Why names the first such actor, for the message export gives.
KADAN_API bool P4EditChangesNavigation(const FP4LevelChangesResult& Changes, FString& Why);

struct FP4MapNavigation
{
    // The mod's .nav file for the map (P4MNAVM1).
    TArray<uint8> Bytes;
    // What was done, in sentences for the creator: which of the game's navigation meshes were
    // built again and from which of the editor's.
    TArray<FString> Told;
    // The project cannot build the game's navigation (it has none of the game's agents), so no file was
    // made and the game's navigation stays. Told says so.
    bool Kept = false;
};

// Loads the selected game map for navigation without replacing the creator's open map, with every sublevel the game
// loads for it shown and its Olimar-mode sublevels only in the Olimar-mode build, and converts the
// result into the game's navigation file for that map. The map's own navigation is read from the
// game's cooked map in GameFiles (the extracted Carrot4/Content folder), or converted from the containers
// Containers names when GameFiles does not hold it. The levels shown and hidden for the build are put back as they were.
KADAN_API bool P4BuildMapNavigation(const FString& MapPackage, const FString& GameFiles, FP4MapNavigation& Out, FString& Error,
    const FP4KadanImportSettings* Containers = nullptr);

// The same for any world and the game's navigation given as Stock (ReadStockMap). The world's package
// is left as dirty or clean as it was.
KADAN_API bool P4BakeMapNavigation(UWorld* World, const FString& MapPackage, const std::vector<P4MapKit::NavigationExport::StockActor>& Stock,
    FP4MapNavigation& Out, FString& Error, const TMap<ULevel*, bool>* LevelVariants = nullptr);

// Builds a world's navigation as it is and collects its navigation meshes as the exporter reads them:
// the Olimar-mode ones (Hero in the name) or the others.
KADAN_API bool P4BakeWorldNavigation(UWorld* World, bool Hero, std::vector<P4MapKit::NavigationExport::BakedActor>& Out, FString& Error);

// A creator's own level (an area's, a cave floor's or a stage's) holds its navigation as the game's levels do: its
// World Settings name the game's navigation system, and the level has one navigation mesh of the game's classes for
// each of the game's three sizes (Pikmin, and those carrying small and large loads), built by the editor. The game's
// system discards a navigation mesh of any other class, the engine's own included, and such a level has no
// navigation in the game (docs/internals/navigation.md).
//
// Names the game's system in the level's World Settings, runs it for the open level in place of the engine's, takes
// out the navigation meshes it has no agent for, and builds. Built has a few words for each mesh there is now.
// When bIncludeHero is true (or the level's UP4NewArea has bOlimar enabled), also builds the three Olimar Hero meshes.
KADAN_API bool P4BuildGameNavigation(UWorld* World, TArray<FString>& Built, FString& Error, bool bIncludeHero = false);

// Whether the level has a built navigation mesh for each of those sizes. With Rebuild, a level open in the editor with
// the game's system running is built again first, so the meshes are of the scene as it is. Told has the words for the
// creator, and Why what to do when one is missing.
KADAN_API bool P4LevelGameNavigation(
    UWorld* World, bool Rebuild, FString& Told, FString& Why, bool bIncludeHero = false);

// While it lives, the level's navigation settings read as those of the game's levels: a static navigation system, for
// every agent of the game's. The editor's copy is not static, so the editor builds the meshes as the level changes,
// and has the three sizes only.
class KADAN_API FP4CookGameNavigationSettings
{
public:
    explicit FP4CookGameNavigationSettings(UWorld* World);
    ~FP4CookGameNavigationSettings();
    FP4CookGameNavigationSettings(const FP4CookGameNavigationSettings&) = delete;
    FP4CookGameNavigationSettings& operator=(const FP4CookGameNavigationSettings&) = delete;

private:
    TWeakObjectPtr<class UNavigationSystemConfig> Config;
    uint32 Mask = 0;
    bool bStrict = false;
};

// A cooked level's navigation meshes of the game's classes get the flags the game's maps give each polygon's area
// (core/navigation_cook.h). The body keeps its size.
bool P4TranslateNavigationCook(const std::vector<uint8>& Header, std::vector<uint8>& Body, FString& Error);

// Whether export can build the navigation of the map open in World, checked without building. Why says
// what the creator does first. The Kadan review shows it before export.
KADAN_API bool P4MapNavigationReady(UWorld* World, const FString& ExtractedGameDirectory, FString& Why);

// Checks the selected map rather than whichever map happens to be open.
KADAN_API bool P4MapNavigationPackageReady(const FString& Package, const FString& ExtractedGameDirectory, FString& Why);

// The path the manifest (mod.json text) names in the "navigation" key of the map's entry, relative to the
// mod folder: maps/<map>.nav for a mod of one map, maps/<N>_<map>.nav for the Nth of several.
KADAN_API bool P4MapNavigationPath(const FString& Manifest, const FString& MapPackage, FString& Relative);

// Writes the navigation file beside a mod's manifest, at the path the manifest names (P4MapNavigationPath).
KADAN_API bool P4WriteMapNavigation(const FString& ModFolder, const FString& Relative, const TArray<uint8>& Bytes, FString& Error);
