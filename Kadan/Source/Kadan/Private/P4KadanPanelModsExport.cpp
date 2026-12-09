#include "P4KadanPanelModsPage.h"
#include "P4KadanImport.h"
#include "AssetRegistryModule.h"
#include "ContentBrowserModule.h"
#include "HAL/FileManager.h"
#include "IContentBrowserSingleton.h"
#include "Materials/MaterialInterface.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"

bool P4KadanExportReviewedMod(FP4ExportModRequest Request, UWorld* OpenMap,
    const FP4KadanModReview* PrecomputedReview, FP4ExportModResult& Out, FString& Error);

namespace P4KadanEditorPrivate
{

void FKadanModsPage::FieldChanged(FString& Value)
{
    if (&Value == &ModId)
    {
        SuggestedModId.Empty();
    }
    if (&Value == &ModName && !ActiveMod && (ModId.IsEmpty() || ModId == SuggestedModId))
    {
        SuggestedModId = P4KadanSuggestedModId(ModName);
        ModId = SuggestedModId;
    }
    SettingsChanged();
}

void FKadanModsPage::SettingsChanged()
{
    ExportReady = false;
    ReviewCurrent = false;
    WantReview();
}

void FKadanModsPage::InvalidateReviewCache()
{
    CleanOriginalCache.Empty();
}

void FKadanModsPage::WantReview()
{
    ReviewWanted = true;
    ChangedAt = FPlatformTime::Seconds();
}

void FKadanModsPage::AssetModified(UObject* Object)
{
    if (!Object || Object->GetOutermost() == GetTransientPackage())
    {
        return;
    }
    if (!Reviewing)
    {
        if (Object->IsA<UMaterialInterface>())
            CleanOriginalCache.Empty();
        else
            CleanOriginalCache.Remove(Object->GetOutermost()->GetFName());
    }
    if (Host.Busy || Reviewing || !HasReview)
    {
        return;
    }
    if (!P4KadanExportPackageIsSelected(Object->GetOutermost()->GetName(), Roots(), CreatorReview.Rows))
    {
        return;
    }
    ExportReady = false;
    ReviewCurrent = false;
    WantReview();
}

bool FKadanModsPage::CreatorPackageRoot(FString& Root, FString& Error) const
{
    if (!ActiveMod)
    {
        Error = TEXT("Select a mod in Kadan Mods first.");
        return false;
    }
    FP4ModNames Names;
    if (!P4ModDerivedNames(*ActiveMod, Names, Error))
        return false;
    Root = Names.PackageRoot;
    return true;
}

bool FKadanModsPage::OpenContentFolder()
{
    FString Root, Error, Directory;
    if (!CreatorPackageRoot(Root, Error))
    {
        Host.Message = Error;
        Host.NoticeError = true;
        return false;
    }
    if (!FPackageName::TryConvertLongPackageNameToFilename(Root + TEXT("/"), Directory) ||
        !IFileManager::Get().MakeDirectory(*Directory, true))
    {
        Host.Message = TEXT("Could not create mod content folder ") + Root + TEXT(".");
        Host.NoticeError = true;
        return false;
    }
    FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().AddPath(Root);
    FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser")).Get().SyncBrowserToFolders({Root});
    Host.NoticeError = false;
    Host.Message = TEXT("Mod content folder: ") + Root;
    return true;
}

FString FKadanModsPage::ExportDisabledReason() const
{
    if (!ActiveMod)
        return TEXT("Create or choose a mod before reviewing its export.");
    if (!SelectionRows.Num())
        return TEXT("Add an asset or folder to this mod before reviewing its export.");
    if (ModName != ActiveMod->Name || ModVersion != ActiveMod->Version)
        return TEXT("Save the mod's name and version before reviewing its export.");
    if (Host.ExportFolder.IsEmpty())
        return TEXT("Choose where to export to first.");
    if (ReviewCurrent && !ExportReady)
        return TEXT("Resolve listed export issues first.");
    return TEXT("Export mod");
}

void FKadanModsPage::LocatePackage(const FString& Package)
{
    TArray<FAssetData> Found;
    FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"))
        .Get()
        .GetAssetsByPackageName(FName(*Package), Found);
    if (Found.Num())
        FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"))
            .Get()
            .SyncBrowserToAssets(Found);
    else
    {
        UE_LOG(LogTemp, Warning, TEXT("Kadan: asset not found in project: %s"), *Package);
        Host.NoticeError = true;
        Host.Message = TEXT("Asset not found in project (see Output Log).");
        ExportDetails = Package;
    }
}

void FKadanModsPage::ResetPackageToGame(const FString& Package)
{
    const FString ShortName = FPackageName::GetShortName(Package);
    const EAppReturnType::Type Choice = FMessageDialog::Open(EAppMsgType::YesNo,
        FText::FromString(FString::Printf(
            TEXT("Reset %s to the stock game asset?\n\nAny local edits to this asset will be replaced by a fresh import "
                 "from your Pikmin 4 game files."),
            *ShortName)));
    if (Choice != EAppReturnType::Yes)
        return;

    Host.WriteSettings();
    Host.QueueOperation(TEXT("Resetting ") + ShortName + TEXT(" to game..."),
        [this, Package, ShortName]()
        {
            FP4KadanImportSettings Settings;
            FString Error;
            if (!P4KadanLoadConfiguredImportSettings(Settings, Error) ||
                !P4KadanResetGameAsset(Settings, Package, Error))
            {
                UE_LOG(LogTemp, Warning, TEXT("Kadan reset to game failed for %s: %s"), *Package, *Error);
                Host.NoticeError = true;
                Host.Message = Error;
                ExportDetails = Error;
                return;
            }
            CleanOriginalCache.Empty();
            ReviewExport(false, true);
            if (ExportReady)
            {
                Host.NoticeError = false;
                Host.Message = ShortName + TEXT(" reset to the stock game asset.");
            }
        },
        true);
}

FString FKadanModsPage::KnownPersistentMap(const FP4ExportSelectionRow& Row)
{
    if (Row.AssetClass != TEXT("World") || !Inventory.IsValid())
        return FString();
    if (const FString* Cached = IssueMapCache.Find(Row.Package))
        return *Cached;
    TArray<FP4ExportMapGroup> Groups;
    FString Why;
    UWorld* Open = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (P4GroupExportMaps({Row.Package}, Inventory, Open ? Open->GetOutermost()->GetName() : FString(), Groups, Why) &&
        Groups.Num() == 1 && FPackageName::DoesPackageExist(Groups[0].Map))
    {
        IssueMapCache.Add(Row.Package, Groups[0].Map);
        return Groups[0].Map;
    }
    IssueMapCache.Add(Row.Package, FString());
    return FString();
}

void FKadanModsPage::FilterShipping()
{
    // What needs fixing first, then creator/modified packages, then auto-generated export outputs.
    // What the game already has is only counted.
    FilteredShippingRows.Empty();
    for (int32 Pass = 0; Pass < 3; ++Pass)
        for (const auto& Row : ShippingRows)
        {
            const bool Ships = Row->Disposition == EP4ExportDisposition::CreatorPackage ||
                Row->Disposition == EP4ExportDisposition::GameEdit;
            const bool UsesGame = Row->Disposition == EP4ExportDisposition::UnchangedGame;
            if (UsesGame)
                continue;
            const bool IsGenerated = Ships && GeneratedExportPackages.Contains(Row->Package);
            const int32 Bucket = !Ships ? 0 : (IsGenerated ? 2 : 1);
            if (Bucket == Pass)
                FilteredShippingRows.Add(Row);
        }
    if (ShippingList)
        ShippingList->RequestListRefresh();
}

void FKadanModsPage::ReloadMods()
{
    TArray<FP4ModDescriptor> Found;
    FString Why;
    Mods.Empty();
    if (!P4ListModDescriptors(FPaths::ProjectDir(), Found, Why))
    {
        if (Host.MessagePage == 1)
        {
            Host.Message = Why;
            Host.NoticeError = true;
        }
        else
        {
            Host.PageMessages[1] = Why;
            Host.PageErrors[1] = true;
        }
    }
    for (const auto& Mod : Found)
        Mods.Add(MakeShared<FP4ModDescriptor>(Mod));
    if (ModPicker)
        ModPicker->RefreshOptions();
}

void FKadanModsPage::ApplyModSelection(TSharedPtr<FP4ModDescriptor> Mod)
{
    ActiveMod = Mod;
    if (Mod)
    {
        P4KadanRememberModId(GEditorPerProjectIni, Mod->Id);
    }
    ExportReceipt->Select(Mod ? Mod->Id : FString());
    SuggestedModId.Empty();
    ExportDetails.Empty();
    ExportIssueNext.Empty();
    IssueMapCache.Empty();
    IdentityIssue = false;
    MapIssue = false;
    ExportReady = false;
    ReviewCurrent = false;
    HasReview = false;
    CleanOriginalCache.Empty();
    ExportSummary.Empty();
    SelectionRows.Empty();
    ShippingRows.Empty();
    FilterShipping();
    if (Mod)
    {
        ModId = Mod->Id;
        ModName = Mod->Name;
        ModVersion = Mod->Version;
        TArray<FP4ExportRoot> Roots;
        FString Why;
        const bool Read = P4ReadExportRoots(FPaths::ProjectDir(), *Mod, Roots, Why);
        Host.NoticeError = !Read;
        if (!Read)
            Host.Message = Why;
        for (const auto& Root : Roots)
            SelectionRows.Add(MakeShared<FP4ExportRoot>(Root));
        FP4ModNames Names;
        if (P4ModDerivedNames(*Mod, Names, Why))
            SelectionFolder = Names.PackageRoot;
        if (Read)
            Host.Message = Mod->Name + TEXT(" is open.");
    }
    LastExportDirectory.Empty();
    RefreshRoots();
}

void FKadanModsPage::RestoreLastModSelection()
{
    const TSharedPtr<FP4ModDescriptor> Mod = P4KadanFindRememberedMod(P4KadanLastModId(GEditorPerProjectIni), Mods);
    if (Mod.IsValid())
    {
        // Restore the Mods state without replacing Import's setup notice.
        TGuardValue<FString> PreserveMessage(Host.Message, Host.Message);
        TGuardValue<bool> PreserveError(Host.NoticeError, Host.NoticeError);
        ApplyModSelection(Mod);
        Host.PageMessages[1] = Host.Message;
        Host.PageErrors[1] = Host.NoticeError;
    }
}

void FKadanModsPage::AddRoot(EP4ExportRootKind Kind, const FString& Path)
{
    Host.NoticeError = false;
    if (!ActiveMod)
    {
        Host.Message = TEXT("Create or choose a mod first.");
        Host.NoticeError = true;
        return;
    }
    for (const auto& Root : SelectionRows)
        if (Root->Kind == Kind && Root->Path == Path)
        {
            Host.Message = Path + TEXT(" is already included.");
            return;
        }
    FP4ExportRoot Value;
    Value.Kind = Kind;
    Value.Path = Path;
    FString Why;
    if (!P4ValidateExportRoots({Value}, Why))
    {
        Host.Message = Why;
        Host.NoticeError = true;
        return;
    }
    SelectionRows.Add(MakeShared<FP4ExportRoot>(Value));
    Host.Message = FPackageName::GetShortName(Path) + TEXT(" is in the mod.");
}

TArray<FP4ExportRoot> FKadanModsPage::Roots() const
{
    TArray<FP4ExportRoot> Out;
    for (const auto& Root : SelectionRows)
        Out.Add(*Root);
    return Out;
}

void FKadanModsPage::RefreshRoots()
{
    ExportReady = false;
    ReviewCurrent = false;
    ExportSummary.Empty();
    if (SelectionList)
        SelectionList->RequestListRefresh();
    FilterShipping();
    WantReview();
}

void FKadanModsPage::SaveRoots()
{
    FString Why;
    if (ActiveMod && !P4WriteExportRoots(FPaths::ProjectDir(), *ActiveMod, Roots(), Why))
    {
        Host.Message = Why;
        Host.NoticeError = true;
    }
    RefreshRoots();
}

FP4ExportModRequest FKadanModsPage::ExportRequest() const
{
    FP4ExportModRequest Request;
    if (ActiveMod)
        Request.Mod = *ActiveMod;
    Request.Roots = Roots();
    Request.Tools.Retoc = Host.Retoc;
    Request.Tools.Repak = Host.Repak;
    Request.ProjectDirectory = FPaths::ProjectDir();
    Request.GamePaksDirectory = Host.GamePaks;
    Request.OutputDirectory = Host.ExportFolder;
    Request.WorkDirectory = FPaths::ProjectIntermediateDir() / TEXT("Kadan/ExportWork");
    Request.ExtractedGameDirectory = Host.Settings.GameFolder;
    Request.Native = Native;
    return Request;
}

void FKadanModsPage::ReviewExport(bool PublishReadyStatus, bool UseCache)
{
    if (Reviewing)
        return;
    TGuardValue<bool> ReviewingGuard(Reviewing, true);
    TGuardValue<bool> BusyGuard(Host.Busy, true);
    ++ReviewGeneration;
    ReviewWanted = false;
    ON_SCOPE_EXIT
    {
        ReviewWanted = false;
    };
    ExportReady = false;
    Host.NoticeError = true;
    ExportDetails.Empty();
    ExportIssueNext.Empty();
    IssueMapCache.Empty();
    IdentityIssue = false;
    MapIssue = false;
    ShippingRows.Empty();
    GeneratedExportPackages.Empty();
    HasReview = true;
    ReviewCurrent = true;
    FilterShipping();
    if (!ActiveMod)
    {
        ExportSummary = TEXT("Choose a mod first.");
        Host.Message = ExportSummary;
        return;
    }
    if (ModName != ActiveMod->Name || ModVersion != ActiveMod->Version)
    {
        ExportSummary = TEXT("Save mod changes before exporting.");
        Host.Message = ExportSummary;
        ExportDetails = TEXT("Unsaved name or version changes.");
        ExportIssueNext = TEXT("Click Edit and save the mod, then try again.");
        IdentityIssue = true;
        return;
    }
    FP4ExportModRequest Request = ExportRequest();
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    FP4KadanModReview Review;
    FString Why;
    if (!P4KadanReviewMod(Request, World, Review, Why, UseCache ? &CleanOriginalCache : nullptr))
    {
        if (P4ExportCancelRequested())
        {
            ReviewCurrent = false;
            HasReview = false;
            ExportSummary.Empty();
            Host.NoticeError = false;
            Host.Message = TEXT("Export canceled.");
            return;
        }
        UE_LOG(LogTemp, Warning, TEXT("Kadan export review: %s"), *Why);
        ExportDetails = Why;
        ExportIssueNext = TEXT("Export review failed (see Output Log). Verify game folder and tools in Kadan Import.");
        ExportSummary = TEXT("Export review failed.");
        Host.Message = ExportSummary;
        return;
    }
    Inventory = MoveTemp(Review.Inventory);
    ExportPreview = MoveTemp(Review.Selection);
    CreatorReview = MoveTemp(Review.Creator);
    ExportSummary = FString::Printf(TEXT("%d included, %d base game, %d to fix"), CreatorReview.Ships,
        CreatorReview.UsesGame, CreatorReview.Blockers.Num());
    for (const auto& Row : CreatorReview.Rows)
        ShippingRows.Add(MakeShared<FP4ExportSelectionRow>(Row));
    MapIssue = CreatorReview.Rows.ContainsByPredicate(
        [](const FP4ExportSelectionRow& Row) { return Row.Issue == EP4ExportIssueKind::PersistentMapRequired; });
    TArray<FString> Details = CreatorReview.Blockers;
    Details.Append(CreatorReview.NeedsTsuchi);
    ExportDetails = FString::Join(Details, TEXT("\n"));
    for (const FString& Blocker : CreatorReview.Blockers)
        UE_LOG(LogTemp, Warning, TEXT("Kadan export: %s"), *Blocker);
    for (const FString& Notice : CreatorReview.NeedsTsuchi)
        UE_LOG(LogTemp, Warning, TEXT("Kadan export without Tsuchi: %s"), *Notice);
    if (CreatorReview.Blockers.Num() &&
        !CreatorReview.Rows.ContainsByPredicate(
            [](const FP4ExportSelectionRow& Row)
            {
                return Row.Disposition == EP4ExportDisposition::Refused ||
                    Row.Disposition == EP4ExportDisposition::NeedsReplacementProof;
            }))
        ExportIssueNext = TEXT("Check the listed assets and Output Log for details.");
    if (MapIssue)
    {
        ExportIssueNext = TEXT(
            "Open an imported persistent game map before exporting this level.");
    }
    if (Host.ExportFolder.IsEmpty())
        ExportSummary += TEXT("\nChoose an output folder.");
    ExportReady = CreatorReview.CanExport() && !Host.ExportFolder.IsEmpty();
    Host.NoticeError = !ExportReady;
    if (!ExportReady)
        Host.Message = TEXT("Export blocked. Resolve the issues listed below.");
    else if (PublishReadyStatus)
        Host.Message = TEXT("Ready to export.");
    FilterShipping();
}

void FKadanModsPage::ShowExportStopped()
{
    const FString Report = MoveTemp(ExportStoppedReport);
    ExportStoppedReport.Empty();
    const FText Title = FText::FromString(TEXT("Export stopped"));
    if (!Report.IsEmpty() && !FApp::IsUnattended())
        FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Report), &Title);
}

void FKadanModsPage::ExportMod()
{
    ExportStoppedReport.Empty();
    if (!ActiveMod)
    {
        Host.Message = TEXT("Choose a mod first.");
        return;
    }
    Host.WriteSettings();
    CleanOriginalCache.Empty();
    // Revalidate normally without replacing the active export's status
    // with the standalone review's success message before publishing.
    ReviewExport(false, false);
    if (!ExportReady)
    {
        if (P4ExportCancelRequested())
        {
            Host.NoticeError = false;
            Host.Message = TEXT("Export canceled.");
            ExportIssueNext.Reset();
        }
        else
        {
            Host.Message = TEXT("Export blocked. Resolve the issues listed below.");
        }
        return;
    }
    FP4ExportModResult Result;
    FString Why;
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    // A changed level of the open map that the mod leaves out ships nothing. Selection stays the creator's.
    const TArray<FString> Left = P4ChangedLevelsOutsideSelection(World, Inventory, CreatorReview);
    if (Left.Num())
    {
        TArray<FString> Names;
        for (const FString& Package : Left)
            Names.Add(FPackageName::GetShortName(Package));
        UE_LOG(LogTemp, Warning, TEXT("Kadan export: changed levels left out of the mod: %s"),
            *FString::Join(Names, TEXT(", ")));
        const FString Question = TEXT("These levels of the open map have changes, but they are not in this mod, so "
                                      "their changes won't ship:\n\n") +
            FString::Join(Names, TEXT("\n")) +
            TEXT("\n\nTo ship a level's changes, select it in the Content Browser and click Add selected. Export "
                 "without them?");
        if (!FApp::IsUnattended() &&
            FMessageDialog::Open(EAppMsgType::YesNo, FText::FromString(Question)) != EAppReturnType::Yes)
        {
            Host.NoticeError = true;
            Host.Message = TEXT("Export stopped. Changed levels are not in the mod: ") +
                FString::Join(Names, TEXT(", ")) + TEXT(".");
            return;
        }
    }
    FP4KadanModReview FreshReview;
    FreshReview.Inventory = Inventory;
    FreshReview.Selection = ExportPreview;
    FreshReview.Creator = CreatorReview;
    const bool Finished = P4KadanExportReviewedMod(ExportRequest(), World, &FreshReview, Result, Why);
    if (Finished && Result.Published)
    {
        ExportReceipt->Published(*ActiveMod, Result);
        LastExportDirectory = Result.Directory;
        LastExportLine = FString::Printf(TEXT("Exported %s to %s"), *FDateTime::Now().ToString(TEXT("%H:%M")),
            *ExportFolderDisplayLabel());
        GeneratedExportPackages.Empty();
        int32 Generated = 0;
        for (const FString& Package : Result.Packages)
        {
            if (ShippingRows.ContainsByPredicate(
                    [&](const TSharedPtr<FP4ExportSelectionRow>& Row) { return Row->Package == Package; }))
                continue;
            auto Row = MakeShared<FP4ExportSelectionRow>();
            Row->Package = Package;
            Row->Disposition = Result.RebuiltLighting.Contains(Package) ? EP4ExportDisposition::GameEdit
                                                                        : EP4ExportDisposition::CreatorPackage;
            Row->Reason = Result.RebuiltLighting.Contains(Package)
                ? TEXT("The map's newly rebuilt lighting is included at the game's lighting path.")
                : TEXT("Auto-generated during export for your cave, area, Dandori stage, or placement lists.");
            GeneratedExportPackages.Add(Package);
            ShippingRows.Add(Row);
            ++Generated;
        }
        ExportSummary = ShippingSummary();
        FilterShipping();
    }
    Host.NoticeError = !Finished || !Result.Published;
    Host.Message = Finished && Result.Published ? TEXT("Exported ") + ActiveMod->Name + TEXT(".")
                                                : TEXT("Export stopped. ") +
            (Why.IsEmpty() ? TEXT("Check the export setup and unavailable assets.") : Why.Left(800));
    if (!Finished || !Result.Published)
    {
        ExportReady = false;
        ExportDetails = P4KadanExportDetails(Why, Result.Refused);
        MapIssue = !World ||
            CreatorReview.Rows.ContainsByPredicate([](const FP4ExportSelectionRow& Row)
                { return Row.Issue == EP4ExportIssueKind::PersistentMapRequired; });
        // The reason, in the notice and in a window, so a stopped export never looks like a finished one.
        const FString Reason = ExportDetails.IsEmpty() ? TEXT("Export failed (see Output Log).") : ExportDetails;
        FString FirstLine = Reason;
        Reason.Split(TEXT("\n"), &FirstLine, nullptr);
        Host.Message = TEXT("Export stopped: ") + FirstLine.Left(400);
        ExportIssueNext = MapIssue ? TEXT("Open the imported persistent map before exporting this level.")
                                   : TEXT("See Output Log for details.");
        if (P4ExportCancelRequested())
        {
            Host.NoticeError = false;
            Host.Message = TEXT("Export canceled.");
            ExportIssueNext.Reset();
        }
        else
            ExportStoppedReport = TEXT("Export of ") + ActiveMod->Name +
                TEXT(" failed. Nothing was written.\n\n") + Reason.Left(4000) +
                TEXT("\n\nSee Output Log for full details.");
    }
    if (Finished && Result.Published && Result.GameRowEdits.Num())
    {
        // The game's own gameplay objects moved, removed or given other options, each named with the row the mod
        // changes.
        for (const FP4GameRowEdit& Row : Result.GameRowEdits)
        {
            const FString Options = TEXT("given your options (") + FString::Join(Row.Options, TEXT(", ")) + TEXT(")");
            const FString Done = Row.Removed                     ? FString(TEXT("removed"))
                : Row.Moved && Row.Options.Num() ? TEXT("moved and ") + Options
                : Row.Moved                      ? FString(TEXT("moved"))
                                                 : Options;
            Host.Message += FString::Printf(TEXT("\n%s is %s through row %llu of the game's placement list %s."),
                *Row.Actor, *Done, Row.Id, *FPackageName::GetShortName(Row.List));
        }
    }
    TSet<FString> LoggedRefusals;
    if (!Why.IsEmpty())
    {
        UE_LOG(LogTemp, Warning, TEXT("Kadan export: %s"), *Why);
        LoggedRefusals.Add(Why);
    }
    for (const FString& Refusal : Result.Refused)
    {
        if (LoggedRefusals.Contains(Refusal))
        {
            continue;
        }
        UE_LOG(LogTemp, Warning, TEXT("Kadan export: %s"), *Refusal);
        LoggedRefusals.Add(Refusal);
    }
    for (const FString& Note : Result.Told)
        UE_LOG(LogTemp, Display, TEXT("Kadan export: %s"), *Note);
}
} // namespace P4KadanEditorPrivate
