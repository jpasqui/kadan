#pragma once

#include "CoreMinimal.h"

class SWidget;

struct FP4KadanEmulatorOutput
{
    FString Name;
    FString Directory;
};

// Read-only discovery of an existing title load folder in an Eden user profile.
KADAN_API FString P4KadanFindEdenOutput(const FString& RoamingDirectory);
// Read-only discovery of existing Pikmin 4 mod folders across common Switch emulators
// (Lichii, Eden, Ryujinx, Citron, Suyu, Sudachi, Yuzu).
KADAN_API TArray<FP4KadanEmulatorOutput> P4KadanFindEmulatorOutputs(const FString& RoamingDirectory);
TSharedRef<SWidget> P4KadanEdenOutputSuggestion(const FString& Directory, TFunction<void()> Choose);
