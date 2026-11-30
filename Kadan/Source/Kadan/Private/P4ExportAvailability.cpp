// Whether and how each asset of a selection can be exported.

#include "P4ExportInternal.h"
#include "Engine/Texture2DArray.h"
#include "Engine/TextureCube.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/VolumeTexture.h"
#include "Materials/MaterialParameterCollection.h"
#include "Animation/AnimComposite.h"
#include "Animation/AnimMontage.h"
#include "Animation/BlendSpaceBase.h"
#include "P4KadanAssetPolicy.h"
#include "P4DandoriStage.h"
#include "P4NewArea.h"
#include "P4NewCave.h"

namespace P4Export
{
namespace
{
FP4ExportAvailability RouteOf(UObject* Asset, const FP4ModDescriptor& Mod, bool CustomMaterials, bool CompareWithGame)
{
    FP4ExportAvailability Result;
    if (!IsInGameThread() || !IsValid(Asset))
    {
        Result.Reason = TEXT("An editor asset is required");
        return Result;
    }
    FP4ModNames Names;
    if (!P4ModDerivedNames(Mod, Names, Result.Reason))
        return Result;
    const FP4OriginalStatus Original = P4QueryOriginalAsset(Asset);
    FP4GameReplacement GameReplacement;
    if (P4GameMaterialInstanceAvailability(Asset, Names.PackageRoot, CustomMaterials, Result))
    {
        return Result;
    }
    if (Original.Record.ReferenceOnly || Asset->IsA<UBlueprint>() || P4IsVerifiedStandIn(Asset))
    {
        // Every asset can be edited, but one the editor holds only part of would reach the game without the rest.
        const auto Policy = P4Kadan::GetAssetPolicy(Asset);
        if (Policy.ReferenceOnly)
        {
            Result.Reason = Policy.Reason;
            return Result;
        }
    }
    // An edited game asset the editor holds whole is cooked by its class's own route, at its game path.
    const bool EditedGameAsset = Original.IsOriginal() && P4IsGameReplacement(Asset, &GameReplacement) &&
        GameReplacement.Kind == TEXT("edited-game-asset");
    if (Original.IsOriginal() && P4IsGameReplacement(Asset, &GameReplacement) &&
        GameReplacement.Kind == TEXT("edited-game-actor-blueprint"))
    {
        const UBlueprint* Blueprint = CastChecked<UBlueprint>(Asset);
        if (Blueprint->Status == BS_Error)
        {
            Result.Reason = TEXT("Compile this Blueprint and fix its errors before exporting.");
            return Result;
        }
        Result.Route = EP4ExportAssetRoute::GameActorBlueprint;
        Result.Reason = TEXT(
            "This edited game Blueprint is cooked whole at its original path, including defaults, components and graphs.");
        return Result;
    }
    if (Original.IsOriginal() && !EditedGameAsset)
    {
        if (Asset->IsA<UWorld>())
        {
            Result.Route = EP4ExportAssetRoute::OriginalLevelChanges;
            Result.Reason = TEXT(
                "Added actors, moves and removals can be exported, and gameplay objects you place go into the map's placement list. Replace changed game assets with your own content.");
        }
        else if (Asset->IsA<UDataTable>())
        {
            Result.Route = EP4ExportAssetRoute::OriginalTableFields;
            Result.Reason = TEXT("Your table changes are written in the mod's manifest.");
        }
        else if (Asset->GetClass() == UTexture2D::StaticClass() || Asset->GetClass() == UStaticMesh::StaticClass())
            Result.Reason = TEXT(
                "This game asset is unchanged. Edit it to ship your version, or right-click it in the Content Browser and choose Replace with my own file.");
        else if (P4Kadan::HasWholeGameAssetRoute(Asset))
            Result.Reason = TEXT("This game asset is unchanged, so the game's own is used.");
        else
            Result.Reason = TEXT("Export has no route for this kind of game asset yet.");
        return Result;
    }
    if (!EditedGameAsset && Original.State != EP4OriginalState::NotImported)
    {
        Result.Reason = TEXT("Original asset state must be resolved before export");
        return Result;
    }
    // A Dandori stage's or a new area's level may hold gameplay objects. An area's go into the level's own placement
    // list, which a "maps" entry gives the level, and out of the cooked level. A stage's stay in its level, as Tsuchi
    // gives placement lists only under the story's game rules.
    const UWorld* StageWorld = Cast<UWorld>(Asset);
    const bool StageLevel = StageWorld && P4IsDandoriStageLevel(StageWorld, Names.PackageRoot);
    const bool AreaLevel = StageWorld && !StageLevel && P4IsNewAreaLevel(StageWorld, Names.PackageRoot);
    const bool CaveLevel = StageWorld && !StageLevel && !AreaLevel && P4IsNewCaveLevel(StageWorld, Names.PackageRoot);
    if (const UWorld* World = Cast<UWorld>(Asset))
        if (World->PersistentLevel && !StageLevel && !AreaLevel && !CaveLevel)
            for (const AActor* Actor : World->PersistentLevel->Actors)
                if (P4IsGameplayActor(Actor))
                {
                    Result.Reason = FString::Printf(
                        TEXT(
                            "%s is a gameplay object in a level of your own, where the game would keep nothing of it in a save. Place it in the game's map instead, and export puts it in the map's placement list."),
                        *Actor->GetName());
                    return Result;
                }
    if (StageWorld && StageWorld->PersistentLevel && (StageLevel || AreaLevel || CaveLevel))
        for (const AActor* Actor : StageWorld->PersistentLevel->Actors)
            if (P4IsGameplayActor(Actor))
            {
                const FString Issue = P4PlacementIssue(Actor);
                if (!Issue.IsEmpty())
                {
                    Result.Reason = Issue;
                    return Result;
                }
            }
    // The creator's file in place of the game's asset stays at the game's path (K9). Every other asset of the
    // creator's ships at the path it has, in any folder.
    const bool Replacement = P4IsGameReplacement(Asset);
    if (P4IsGamePreviewSceneAsset(Asset))
    {
        Result.Route = EP4ExportAssetRoute::PreviewObject;
        Result.Reason = TEXT("Private preview scene scaffold.");
        return Result;
    }
    if (P4IsGamePreviewDerivedCopy(Asset))
    {
        Result.Route = EP4ExportAssetRoute::PreviewObject;
        Result.Reason = TEXT("Private copy of the authored level's actual built lighting data.");
        return Result;
    }
    if (Asset->GetClass() == UCurveLinearColor::StaticClass() && P4IsTrustedGamePreviewEngineCopy(Asset))
    {
        Result.Route = EP4ExportAssetRoute::PreviewObject;
        Result.Reason = TEXT("Private copy of an installed engine sky color curve.");
        return Result;
    }
    if (const UMapBuildDataRegistry* Registry = Cast<UMapBuildDataRegistry>(Asset))
    {
        // Lightmass creates this asset without a creator factory/source record.
        // Its name alone is insufficient: the authored level must actually use it.
        const FString Package = Registry->GetOutermost()->GetName();
        const FString Suffix(TEXT("_BuiltData"));
        const FString WorldPackage = Package.EndsWith(Suffix) ? Package.LeftChop(Suffix.Len()) : FString();
        UWorld* World = WorldPackage.IsEmpty()
            ? nullptr
            : LoadObject<UWorld>(nullptr, *P4ObjectPathOf(WorldPackage), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (!World || !World->PersistentLevel || World->PersistentLevel->MapBuildData != Registry ||
            P4IsGamePreviewGameSource(World) || !P4IsContentPackage(WorldPackage))
        {
            Result.Reason = TEXT("Built lighting must be the lighting data actually used by a level of your own.");
            return Result;
        }
        Result.Route = EP4ExportAssetRoute::CreatorLighting;
        Result.Reason = TEXT("Your level's baked lighting and stationary light shadow channels are included.");
        return Result;
    }
    if (const UP4AddedContent* Definition = Cast<UP4AddedContent>(Asset))
    {
        TSharedPtr<FJsonObject> Declaration;
        if (P4AddedContentDeclaration(Definition, Names.PackageRoot, Declaration, Result.Reason))
        {
            Result.Route = EP4ExportAssetRoute::CreatorContent;
            Result.Reason = TEXT("The new treasure or creature is declared in the manifest.");
        }
        return Result;
    }
    if (const UP4DandoriStage* Stage = Cast<UP4DandoriStage>(Asset))
    {
        FP4DandoriStagePlan Plan;
        if (P4PlanDandoriStage(Stage, Mod, Plan, Result.Reason))
        {
            Result.Route = EP4ExportAssetRoute::CreatorContent;
            Result.Reason = TEXT(
                "The Dandori stage is declared in the manifest. Export makes its scenes, starting Pikmin and menu entry.");
        }
        return Result;
    }
    if (const UP4NewCave* NewCave = Cast<UP4NewCave>(Asset))
    {
        FP4NewCavePlan Plan;
        if (P4PlanNewCave(NewCave, Mod, Plan, Result.Reason))
        {
            Result.Route = EP4ExportAssetRoute::CreatorContent;
            Result.Reason = TEXT("The cave is declared in the manifest. Export makes its scenes, each floor's counts and its screen entry.");
        }
        return Result;
    }
    if (const UP4NewArea* NewArea = Cast<UP4NewArea>(Asset))
    {
        FP4NewAreaPlan Plan;
        if (P4PlanNewArea(NewArea, Mod, Plan, Result.Reason))
        {
            Result.Route = EP4ExportAssetRoute::CreatorContent;
            Result.Reason = TEXT(
                "The area is declared in the manifest. Export makes its scene and placement counts, and the quest that opens it, on game version 1.1.1.");
        }
        return Result;
    }
    if (const UBlueprint* Blueprint = Cast<UBlueprint>(Asset))
    {
        Result.Reason = P4CreatorBlueprintIssue(Blueprint, Names.PackageRoot);
        if (Result.Reason.IsEmpty())
        {
            Result.Route = EP4ExportAssetRoute::CreatorBlueprint;
            Result.Reason = TEXT("Your new Blueprint child class is included.");
        }
        return Result;
    }
    if (UWorld* World = Cast<UWorld>(Asset))
    {
        if (!World->PersistentLevel)
        {
            Result.Reason = TEXT("Your level has no persistent level.");
            return Result;
        }
        if (const ULevelScriptBlueprint* Script = World->PersistentLevel->GetLevelScriptBlueprint(true))
            if (Script->Status == BS_Error)
            {
                Result.Reason = TEXT("Compile your level script and fix its errors before saving the mod.");
                return Result;
            }
        Result.Route = EP4ExportAssetRoute::CreatorLevel;
        Result.Reason = StageLevel
            ? TEXT("Your Dandori stage's level ships whole, with its gameplay objects.")
            : AreaLevel
            ? TEXT("Your area's level ships whole. Its gameplay objects go into the level's placement list, and the game saves what becomes of them.")
            : CaveLevel
            ? TEXT("Your cave's floor ships whole. Its gameplay objects go into the floor's placement list, and the game saves what becomes of them.")
            : TEXT("Your level and its level script can be loaded by the selected game map.");
        return Result;
    }
    if (const USoundWave* Sound = Cast<USoundWave>(Asset))
    {
        if (Sound->RawData.GetBulkDataSize() <= 0)
        {
            Result.Reason = TEXT("Import your PCM16 WAV before exporting this sound.");
            return Result;
        }
        if (!P4IsCreatorAsset(Sound, &Result.Reason))
            return Result;
        FString SameAsGame;
        if (CompareWithGame && P4FindGameContentMatch(Asset, SameAsGame))
        {
            Result.Reason = TEXT("This holds exactly the sound of the game's ") + SameAsGame +
                TEXT(", which the game already has. Use the game's sound, or change yours.");
            return Result;
        }
        Result.Route = EP4ExportAssetRoute::CreatorSound;
        Result.Reason = TEXT("Your sound is exported into this mod's sound bank for Tsuchi playback.");
        return Result;
    }
    if (!EditedGameAsset && !P4IsCreatorAsset(Asset, &Result.Reason) && !P4IsTrustedGamePreviewEngineCopy(Asset))
        return Result;
    Result.Reason.Reset();
    FString SameAsGame;
    // A copied MIC has a separate closed meaningful-content contract. Unreadable
    // is a refusal, never an absent game-content match that permits export.
    const bool CopiedMIC = Asset->IsA<UMaterialInstanceConstant>() && P4HasCopiedGameData(Asset) &&
        !P4HasCreatorSource(Asset);
    if (CompareWithGame && CopiedMIC)
    {
        Result.Reason = P4MaterialInstanceExportIssue(
            CastChecked<UMaterialInstanceConstant>(Asset), Names.PackageRoot, CustomMaterials);
        if (!Result.Reason.IsEmpty())
            return Result;
        const FP4CopiedMICContent Compared = P4CompareCopiedMaterialInstanceContent(Asset);
        if (Compared.State == EP4CopiedMICContent::Unreadable || Compared.State == EP4CopiedMICContent::NotCopied)
        {
            Result.Reason = TEXT(
                "This copied material instance contains content that cannot yet be verified for export. Use the game's instance, or make a new instance with supported parameters.");
            return Result;
        }
        if (Compared.State == EP4CopiedMICContent::Equal)
        {
            Result.Reason = TEXT("This holds exactly the content of the game's ") + Compared.OriginalPackage +
                TEXT(", which the game already has. Use the game's asset, or change yours.");
            return Result;
        }
    }
    // An edited game asset is at the game's own path: whether it differs from the game's is its comparison with its
    // import (P4GameReplacementShips), not a content match.
    if (CompareWithGame && !CopiedMIC && !EditedGameAsset && !P4IsTrustedGamePreviewEngineCopy(Asset) &&
        P4FindGameContentMatch(Asset, SameAsGame))
    {
        Result.Reason = TEXT("This holds exactly the content of the game's ") + SameAsGame +
            TEXT(", which the game already has. Use the game's asset, or change yours.");
        return Result;
    }
    // Montages, composites and blend spaces are made of the creator's clips, as the game's are of its own.
    if (Asset->IsA<USkeletalMesh>() || Asset->IsA<USkeleton>() || Asset->IsA<UAnimSequence>() ||
        Asset->IsA<UAnimMontage>() || Asset->IsA<UAnimComposite>() || Asset->IsA<UBlendSpaceBase>())
    {
        if (const USkeletalMesh* Skinned = Cast<USkeletalMesh>(Asset))
            if (!Skinned->Skeleton || !Skinned->GetImportedModel() || !Skinned->GetImportedModel()->LODModels.Num())
            {
                Result.Reason = TEXT(
                    "This skeletal mesh has no geometry or no skeleton. Import it from your file before exporting it.");
                return Result;
            }
        Result.Route = EP4ExportAssetRoute::CreatorSkinned;
        Result.Reason =
            TEXT("Your skeletal mesh, skeleton, clips, montages and blend spaces can be exported with this mod.");
        return Result;
    }
    // Textures with pixels of their own, cooked as the game's are: 2D, cube, 2D array and volume.
    const UTexture* Texture = Cast<UTexture>(Asset);
    if (Texture && (Texture->IsA<UTexture2D>() || Texture->IsA<UTextureCube>() || Texture->IsA<UTexture2DArray>() ||
                       Texture->IsA<UVolumeTexture>()))
    {
        if (!Texture->Source.IsValid())
            Result.Reason = TEXT("Your texture has no pixels yet. Import an image into it before exporting it.");
        else
        {
            Result.Route = EP4ExportAssetRoute::CreatorTexture;
            Result.Reason = Replacement
                ? TEXT("Your texture replaces the game's at its path, everywhere the game uses it.")
                : TEXT("Your texture can be exported with this mod.");
        }
    }
    // Saved as they are: a render target's pixels are made by the game when it loads it (cleared to its clear colour,
    // as in the editor until something draws into it); a parameter collection holds its parameters' defaults.
    else if (Asset->IsA<UTextureRenderTarget2D>() || Asset->IsA<UMaterialParameterCollection>())
    {
        Result.Route = EP4ExportAssetRoute::CreatorData;
        Result.Reason = Asset->IsA<UMaterialParameterCollection>()
            ? TEXT("Your material parameter collection can be exported with this mod.")
            : TEXT("Your render target can be exported with this mod. The game clears it to its clear colour.");
    }
    else if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
    {
        Result.Reason = MeshIssue(Mesh);
        if (Result.Reason.IsEmpty())
        {
            Result.Route = EP4ExportAssetRoute::CreatorStaticMesh;
            Result.Reason = Replacement
                ? TEXT("Your mesh and its collision replace the game's at its path, everywhere the game uses it.")
                : TEXT("Your mesh and its collision can be exported with this mod.");
        }
    }
    else if (UMaterialInstanceConstant* Instance = Cast<UMaterialInstanceConstant>(Asset))
    {
        Result.Reason = P4MaterialInstanceExportIssue(Instance, Names.PackageRoot, CustomMaterials);
        if (Result.Reason.IsEmpty())
        {
            Result.Route = EP4ExportAssetRoute::CreatorMaterialInstance;
            Result.Reason = TEXT("Your material instance can be exported with this mod.");
        }
    }
    else if (UMaterial* Graph = Cast<UMaterial>(Asset))
    {
        Result.Reason = P4CreatorMaterialGraphIssue(Graph);
        if (Result.Reason.IsEmpty())
        {
            Result.Route = EP4ExportAssetRoute::CreatorMaterial;
            Result.Reason = TEXT("Your material and its shader archive can be exported.");
        }
    }
    else
        Result.Reason = TEXT("Export is not available for this asset type yet.");
    return Result;
}
} // namespace

FP4ExportAvailability AssetAvailability(
    UObject* Asset, const FP4ModDescriptor& Mod, bool CustomMaterials, bool CompareWithGame)
{
    FP4ExportAvailability Result = RouteOf(Asset, Mod, CustomMaterials, CompareWithGame);
    // Whichever class route cooks an edited game asset the editor holds whole, it ships at its game path.
    FP4GameReplacement Replacement;
    if (Result.IsAvailable() && IsValid(Asset) && P4IsGameReplacement(Asset, &Replacement) &&
        Replacement.Kind == TEXT("edited-game-asset"))
        Result.Reason = TEXT("Your edited game asset is cooked whole at its game path, so everything in the game "
                             "that uses it gets your version.");
    return Result;
}
} // namespace P4Export

using P4Export::AssetAvailability;

FP4ExportAvailability P4ExportAssetAvailability(UObject* Asset, const FP4ModDescriptor& Mod)
{
    return AssetAvailability(Asset, Mod, true);
}

FP4ExportAvailability P4ExportAssetAvailabilityAtAGlance(UObject* Asset, const FP4ModDescriptor& Mod)
{
    return AssetAvailability(Asset, Mod, true, false);
}

FP4ExportAvailability P4CreatorPreflightAvailability(UObject* Asset, const FP4ModDescriptor& Mod, bool CustomMaterials)
{
    return AssetAvailability(Asset, Mod, CustomMaterials);
}
