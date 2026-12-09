// Helpers for Pikmin 4 environment DataAssets (EnvParamScene and child EnvParam* assets)
// and unbaked reflection capture export preflight checks.
#pragma once
#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "P4EnvParamTools.generated.h"

class AActor;
class UWorld;

// Content Browser factory for creating a new Pikmin 4 EnvParamScene DataAsset.
UCLASS()
class KADAN_API UP4EnvParamSceneFactory : public UFactory
{
    GENERATED_BODY()
public:
    UP4EnvParamSceneFactory();
    virtual UClass* ResolveSupportedClass() override;
    virtual FText GetDisplayName() const override;
    virtual uint32 GetMenuCategories() const override;
    virtual UObject* FactoryCreateNew(UClass* Class, UObject* Parent, FName Name, EObjectFlags Flags, UObject* Context,
        FFeedbackContext* Warn) override;
};

// True when Class is a concrete or abstract /Script/Carrot4 UDataAsset whose name starts with "EnvParam".
KADAN_API bool P4IsEnvParamAssetClass(const UClass* Class);

// True when Asset is a valid instance of an EnvParam* DataAsset class.
KADAN_API bool P4IsEnvParamAsset(const UObject* Asset);

// Returns a non-empty actionable refusal message if any ReflectionCaptureComponent in World->PersistentLevel
// lacks baked MapBuildData (which causes white exposure blowup in-game). Returns empty if valid or none present.
KADAN_API FString P4UnbakedReflectionCaptureIssue(UWorld* World);

// Gathers live UObject* / TSoftObjectPtr references held on an EnvController or EnvParam* asset
// so creator export preflight discovers unsaved references to custom EnvParam* assets and their textures/curves/materials.
KADAN_API void P4GatherEnvParamReferences(UObject* Root, TArray<UObject*>& OutReferenced);

// Deep-duplicates SourceAsset (an EnvParamScene or any child EnvParam* DataAsset) and every referenced
// child EnvParam* DataAsset into TargetFolder, rewiring internal EnvParam* pointers to the new copies
// while keeping non-EnvParam references (materials, cubemaps, curves, particles) intact.
KADAN_API bool P4DuplicateEnvParamTree(UObject* SourceAsset, const FString& TargetFolder, const FString& RootAssetName,
    UObject*& OutRootCopy, TArray<UObject*>& OutCreatedAssets, FString& Error, bool bSavePackages = true);

// Creates a blank EnvParamScene DataAsset in TargetFolder/RootAssetName.
KADAN_API bool P4CreateBlankEnvParamScene(const FString& TargetFolder, const FString& RootAssetName, UObject*& OutScene,
    FString& Error, bool bSavePackages = true);

// Makes EnvParamSceneDay (bNight=false) or EnvParamSceneNight (bNight=true) on EnvController an editable
// custom copy (cloning its child EnvParam* DataAssets into the active mod or level Environment folder),
// assigns it to EnvController inside an undo transaction, and refreshes native viewport previews.
KADAN_API bool P4MakeControllerEnvironmentEditable(AActor* EnvController, bool bNight,
    const FString& TargetFolderOverride, UObject*& OutScene, TArray<UObject*>& OutCreatedAssets, FString& Error,
    bool bSavePackages = true);

// For an existing custom EnvParamScene, clones any child EnvParam* references that still point to stock
// game assets into TargetFolderOverride (or the scene's own folder) and rewires the scene to them.
KADAN_API bool P4CopyStockEnvParamSections(UObject* SceneAsset, const FString& TargetFolderOverride,
    TArray<UObject*>& OutCreatedAssets, FString& Error, bool bSavePackages = true);

// Counts how many direct/transitive child EnvParam* references under SceneAsset still point to stock game assets.
KADAN_API int32 P4CountStockEnvParamSections(UObject* SceneAsset);

UCLASS()
class KADAN_API UP4EnvParamLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintCallable, Category = "Kadan|Environment")
    static bool MakeControllerEnvironmentEditable(AActor* EnvController, bool bNight,
        const FString& TargetFolderOverride, UObject*& OutScene, TArray<UObject*>& OutCreatedAssets, FString& Error,
        bool bSavePackages = true);

    UFUNCTION(BlueprintCallable, Category = "Kadan|Environment")
    static FString UnbakedReflectionCaptureIssue(UWorld* World);

    UFUNCTION(BlueprintCallable, Category = "Kadan|Environment")
    static bool BakeLightingAndReflections(FString& Error);
};
