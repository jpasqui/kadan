#include "P4KadanSaveMod.h"
#include "P4ExportProgress.h"
#include "Engine/World.h"
#include "Misc/Paths.h"
#include "Misc/ScopedSlowTask.h"
#include "UObject/Package.h"

bool P4ExportModWithReview(const FP4ExportModRequest& Request, const FP4ExportGameInventory* ReviewedInventory,
    const FP4ExportSelectionPreview* ReviewedSelection, FP4ExportModResult& Out, FString& Error);

namespace
{
bool ResolveExportMapPackage(
    FP4ExportModRequest& Request, UWorld* OpenMap, const FP4KadanModReview& Review, FString& Error)
{
    const bool CreatorLevel = Review.Creator.Rows.ContainsByPredicate([](const FP4ExportSelectionRow& Row)
        { return Row.Disposition == EP4ExportDisposition::CreatorPackage && Row.AssetClass == TEXT("World"); });
    if (Review.Selection.GameEditCandidates.Num() || Review.Creator.ManifestOnly || CreatorLevel)
    {
        // Edited levels resolve to their own maps through streaming references, so the open map is
        // only a hint for them. Creator levels and manifest-only exports name the open game map.
        const bool OpenGameMap = OpenMap && Review.Inventory.Contains(FName(*OpenMap->GetOutermost()->GetName()));
        if (!OpenGameMap && !Review.Creator.ManifestOnly)
        {
            Error.Reset();
            return true;
        }
        if (!OpenGameMap)
        {
            Error = TEXT("Open the original game's persistent map before exporting its changes.");
            return false;
        }
        const FString Package = OpenMap->GetOutermost()->GetName();
        if (!Request.MapPackage.IsEmpty() && Request.MapPackage != Package)
        {
            Error = TEXT("Open the selected game's persistent map before exporting its changes.");
            return false;
        }
        Request.MapPackage = Package;
    }
    Error.Reset();
    return true;
}
} // namespace

bool P4KadanReviewMod(FP4ExportModRequest& Request, UWorld* OpenMap, FP4KadanModReview& Out, FString& Error,
    FP4CleanOriginalCache* CleanOriginalCache)
{
    Out = FP4KadanModReview();
    if (!P4ReportExportStage(EP4ExportStage::Review, Request.Mod.Id, Error))
        return false;
    // Standalone UI review (outside ExportMod's progress window) shows a delayed native progress bar so
    // tiny mods remain instant while large mods stay responsive instead of freezing the editor.
    FScopedSlowTask ReviewTask(100.f, FText::FromString(TEXT("Checking mod contents...")));
    if (!P4HasExportProgressObserver())
        ReviewTask.MakeDialogDelayed(0.5f, false);
    ReviewTask.EnterProgressFrame(10.f, FText::FromString(TEXT("Reading game asset inventory...")));
    const FString Check = FPaths::ProjectSavedDir() / TEXT("Kadan/ExportCheck");
    if (!P4ReadExportGameInventory(Request.Tools, Request.GamePaksDirectory, Check, Out.Inventory, Error))
        return false;
    ReviewTask.EnterProgressFrame(70.f, FText::FromString(TEXT("Checking mod assets...")));
    if (!P4PreviewExportSelection(
            Request.Mod, Request.Roots, Out.Inventory, {}, Out.Selection, Error, CleanOriginalCache))
        return false;
    ReviewTask.EnterProgressFrame(20.f, FText::FromString(TEXT("Checking creator assets...")));
    Out.Creator = P4ReviewCreatorSelection(
        Request.Mod, Out.Selection, OpenMap, &Out.Inventory, nullptr, Request.ExtractedGameDirectory);
    // What only Tsuchi does, told when the mod is cooked for the game without it. Without Tsuchi the mod is plain
    // game files: everything ships as the engine cooks it, and nothing here stops the export.
    if (Request.Native)
        for (const FP4ExportSelectionRow& Row : Out.Creator.Rows)
        {
            if (Row.AssetClass == TEXT("P4AddedContent"))
                Out.Creator.NeedsTsuchi.Add(Row.Package + TEXT(": new actor classes require Tsuchi to register in-game."));
            else if (Row.AssetClass == TEXT("SoundWave"))
                Out.Creator.NeedsTsuchi.Add(Row.Package + TEXT(": custom audio requires Tsuchi's sound bank loader."));
            // The game's list of areas is fixed in its code, so only Tsuchi adds one (docs/internals/game-levels.md).
            else if (Row.AssetClass == TEXT("P4NewArea"))
                Out.Creator.NeedsTsuchi.Add(Row.Package + TEXT(": new areas require Tsuchi to appear in-game (to replace a stock area, edit its imported map)."));
            // The game finds scenes only through its asset registry, which a mod's container is not in
            // (docs/internals/game-levels.md).
            else if (Row.AssetClass == TEXT("P4NewCave"))
                Out.Creator.NeedsTsuchi.Add(Row.Package + TEXT(": new caves require Tsuchi to appear in-game."));
            else if (Row.AssetClass == TEXT("P4DandoriStage"))
                Out.Creator.NeedsTsuchi.Add(Row.Package + TEXT(": new stages require Tsuchi to appear in-game (to replace a stock stage, edit its imported map)."));
        }
    return ResolveExportMapPackage(Request, OpenMap, Out, Error);
}

bool P4KadanExportReviewedMod(FP4ExportModRequest Request, UWorld* OpenMap,
    const FP4KadanModReview* PrecomputedReview, FP4ExportModResult& Out, FString& Error)
{
    Out = FP4ExportModResult();
    FP4KadanModReview LocalReview;
    const FP4KadanModReview* ActiveReview = PrecomputedReview;
    if (ActiveReview)
    {
        if (!ResolveExportMapPackage(Request, OpenMap, *ActiveReview, Error))
            return false;
    }
    else
    {
        if (!P4KadanReviewMod(Request, OpenMap, LocalReview, Error))
            return false;
        ActiveReview = &LocalReview;
    }
    if (!ActiveReview->Creator.CanExport())
    {
        Out.Refused = ActiveReview->Creator.Blockers;
        Error = ActiveReview->Creator.Blockers.Num() ? ActiveReview->Creator.Blockers[0]
                                                     : TEXT("Resolve the export review before continuing.");
        return false;
    }
    const bool Exported =
        P4ExportModWithReview(Request, &ActiveReview->Inventory, &ActiveReview->Selection, Out, Error);
    Out.Told.Insert(ActiveReview->Creator.NeedsTsuchi, 0);
    return Exported;
}

bool P4KadanExportMod(FP4ExportModRequest Request, UWorld* OpenMap, FP4ExportModResult& Out, FString& Error)
{
    return P4KadanExportReviewedMod(MoveTemp(Request), OpenMap, nullptr, Out, Error);
}
