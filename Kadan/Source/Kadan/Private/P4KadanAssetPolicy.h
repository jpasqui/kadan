#pragma once
#include "CoreMinimal.h"
#include "P4GameAssetFamilies.h"

class UObject;
struct FP4OriginalRecord;

namespace P4Kadan
{
struct FAssetPolicyIssue
{
    FString Code, Reason, Subject;
};

struct FAssetPolicy
{
    bool AllowEdit = true;
    bool AllowPreview = true;
    bool Original = false;
    bool ReferenceOnly = false;
    bool StandIn = false;
    // A material whose graph, or whose parent's graph, has Kadan game nodes: the editor draws it with
    // stand-in values where the game reads the scene.
    bool PreviewDiffers = false;
    FString Reason, PreviewNotice;
    TArray<FAssetPolicyIssue> Issues;
};

// Editor-thread snapshot. Reads provenance and the live material preview graph; never saves,
// cooks, diagnoses content or hashes package files. Every asset opens in its ordinary editor and saves:
// ReferenceOnly says the editor holds only part of a game asset, which export refuses to ship.
KADAN_API FAssetPolicy GetAssetPolicy(UObject* Asset);
// A game master material whose graph Kadan rebuilt from the game's shaders. Its record keeps the
// reference-only mark the material-instance checks read, but the editor holds the whole graph.
KADAN_API bool IsRecoveredGameMaster(const FP4OriginalRecord& Record);
// Whether the import holds the whole game asset: nothing of the game's data was kept only for reference,
// and there is a baseline to tell an edit from the import.
KADAN_API bool HoldsWholeGameAsset(const FP4OriginalRecord& Record);
// Whether export has a route that cooks an edited game asset of this class whole at its game path:
// skeletal meshes, skeletons and animations, textures and static meshes. Actor Blueprints and material
// instances have routes of their own; levels and tables ship as changes. Master materials have none yet.
KADAN_API bool HasWholeGameAssetRoute(const UObject* Asset);
// Classification is used by the original-asset export routes.
KADAN_API EGameAssetFamily GameAssetFamily(const UObject* Asset);
KADAN_API bool IsRecoveredGameActorBlueprint(const UObject* Asset);
KADAN_API bool IsRecoveredGameMaterialInstance(const UObject* Asset);
// True for a material or material instance whose base material has a Kadan game node.
KADAN_API bool PreviewDiffersFromGame(UObject* Asset);
KADAN_API const TCHAR* PreviewNoticeText();
// The Content Browser's description of an asset with the line that says its preview differs.
KADAN_API FText PreviewDescription(UObject* Asset, const FText& Description);
void InitializeAssetPolicy();
void ShutdownAssetPolicy();
}
