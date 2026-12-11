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
// (Lichii, Eden, Ryujinx, Citron, Suyu, Sudachi, Yuzu). When bSwitch2 is true, discovers
// Lichii's Nintendo Switch 2 Edition mod folder (0400B7C00933A000).
KADAN_API TArray<FP4KadanEmulatorOutput> P4KadanFindEmulatorOutputs(
    const FString& RoamingDirectory, bool bSwitch2 = false);
TSharedRef<SWidget> P4KadanEdenOutputSuggestion(const FString& Directory, TFunction<void()> Choose);
