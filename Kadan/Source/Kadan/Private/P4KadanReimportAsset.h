#pragma once
#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class UWorld;
struct FP4KadanImportSettings;
struct FP4KadanImportPlan;
struct FP4KadanImportResult;

// A normal native importer may construct at a saved path only while this scope owns the
// previously imported package. Creator content is preserved, and failed imports restore identity.
bool P4KadanOwnsReimportSlot(const FString& Package);
bool P4KadanIsForceResetPackage(const FString& Package);
// Explicitly allows one target game package to be overwritten by a fresh import even when
// dirty, edited, or replaced, while keeping preservation intact for every other package.
class FP4KadanForceResetPackageScope
{
public:
    explicit FP4KadanForceResetPackageScope(const FString& InPackage);
    ~FP4KadanForceResetPackageScope();
private:
    FString Package;
    bool Added = false;
};
// Runs an already-planned import while forcing the given non-level game packages to overwrite
// local edits (including full Blueprint resets), leaving edits in all other packages preserved.
KADAN_API FP4KadanImportResult P4KadanRunImportResettingPackages(
    const FP4KadanImportSettings& Settings, const FP4KadanImportPlan& Plan, const TSet<FString>& Packages);
// Plans and resets one or more non-level game packages fresh from the game files in a single run.
KADAN_API bool P4KadanResetGameAssets(
    const FP4KadanImportSettings& Settings, const TArray<FString>& Packages, FString& Error);
class FP4KadanReimportAsset
{
public:
    explicit FP4KadanReimportAsset(const FString& Package);
    ~FP4KadanReimportAsset();
    bool IsReady() const { return Error.IsEmpty(); }
    bool Preserved() const { return KeepExisting; }
    const FString& GetError() const { return Error; }
    bool Finish(FString& Why);
private:
    bool Restore();
    FString Name, Path, Retired, Stage, Error;
    TStrongObjectPtr<UObject> Original;
    TStrongObjectPtr<UPackage> PreviousPackage;
    uint32 OriginalFlags = 0;
    bool Active = false, KeepExisting = false;
};

// Check pending level work before any import can update references/reinstance actors. Dirtiness
// created by those native operations is then safe to replay against the captured creator content.
class FP4KadanReimportScope
{
public:
    explicit FP4KadanReimportScope(bool Enabled, const TSet<FString>& Worlds = TSet<FString>());
    ~FP4KadanReimportScope();
    FString Error;
private:
    bool Active = false;
};
bool P4KadanHasSavedLevelReimportScope();
// Capture selected saved levels before a dependency can reinstance their actors. A nested import
// cannot begin a new capture after the outer import has already changed dependencies.
bool P4CaptureSavedLevelReimport(UWorld* World, FString& Error);
void P4ClearSavedLevelReimports();
