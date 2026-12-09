#pragma once
#include "CoreMinimal.h"
class AActor;
namespace P4Kadan
{
KADAN_API void TrackAssetSource(UObject* Asset);
void InitializeMutationGuards();
void ShutdownMutationGuards();
void InitializeAssetActions();
void ShutdownAssetActions();

// The game's actor that Object is, or that Object is part of, in a level imported from the game. Null
// for an actor a creator added and for anything outside an imported level.
KADAN_API AActor* GameActorOf(const UObject* Object);

// Suppresses automatic Blueprint edit tracking while Kadan performs internal operations
// (level creation/setup, cooking/exporting, preview refreshes).
struct KADAN_API FSuppressBlueprintEditTracking
{
    FSuppressBlueprintEditTracking();
    ~FSuppressBlueprintEditTracking();
    FSuppressBlueprintEditTracking(const FSuppressBlueprintEditTracking&) = delete;
    FSuppressBlueprintEditTracking& operator=(const FSuppressBlueprintEditTracking&) = delete;
};

// What Kadan told the person since the last call, in the order it was told.
KADAN_API TArray<FString> TakeReadOnlyMessages();
// Tells the person once, in the editor's notifications and the log.
void Tell(const FString& Message);
}
