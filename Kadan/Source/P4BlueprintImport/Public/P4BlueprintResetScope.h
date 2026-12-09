#pragma once
#include "CoreMinimal.h"

// Scopes a full stock reset of a single Blueprint package (wiping creator-added variables,
// components, graphs, nodes, and non-stock default overrides in addition to stock members).
class P4BLUEPRINTIMPORT_API FP4BlueprintFullResetScope
{
public:
    explicit FP4BlueprintFullResetScope(const FString& InPackage);
    ~FP4BlueprintFullResetScope();
    static bool IsActiveFor(const FString& Package);

private:
    FString Package;
    bool Added = false;
};
