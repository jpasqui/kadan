#pragma once
#include "P4KadanPanel.h"

// Whether a package path matches the Import page's search: text anywhere in the path, ignoring case. * stands for
// any text and ? for exactly one character, so Cave0*Soil finds the soil of every Cave0 map. It takes time in
// proportion to the path's length times the search's, however many * the search has.
KADAN_API bool P4KadanSearchMatches(const FString& Package, const FString& Search);

namespace P4KadanEditorPrivate
{
// The Import page: the game folder and project setup, the source browser and the import of selected content.
// It reads and writes the panel's saved paths and reports through the panel's notice.
class FKadanImportPage
{
  public:
    explicit FKadanImportPage(SKadanPanel &InHost);

    // Read the project setup state and start with every kind of content.
    void Prepare();

    TSharedRef<SWidget> Build();

    // Read the game folder unless it is already read and current.
    void QueueGameFolder();

    void QueueImport(bool KeepExisting, bool OverwriteSelectedEdits = false);

    // Counts what the selection needs once the boxes stop changing. The panel calls it twice a second.
    void Tick();

    // Show the source rows under a search, as Find map does.
    void ShowSearch(const FString &Value);

    const FString &Details() const;

    void ClearDetails();

  private:
    SKadanPanel &Host;
    FString PreparedGameLocation;
    bool ProjectReady = false, RestartRequired = false;
    FString ProjectSetupReason;
    FString Search, PackageFolder, ImportSummary, ImportDetails;
    bool OnlyImported = false;
    bool InProjectScanned = false;
    // The project's disk was almost full when the selection was last counted, and when that was looked at.
    bool ProjectDiskFull = false;
    double DiskCheckedAt = 0;
    TMap<FString, bool> InProjectCache;
    TArray<TSharedPtr<FP4KadanSourceAsset>> ExtractedAssets;
    TArray<TSharedPtr<FSourceRow>> Assets, Visible;
    TSet<FString> SelectedPackages;
    FP4KadanImportPlan ImportPlan;
    FP4KadanSourceCatalog SourceCatalog;
    TSharedPtr<SListView<TSharedPtr<FSourceRow>>> SourceList;
    TArray<TSharedPtr<FSourceFolder>> FolderRoots;
    TSharedPtr<STreeView<TSharedPtr<FSourceFolder>>> FolderTree;
    TArray<TSharedPtr<FString>> ImportNotes;
    TWeakPtr<SWindow> RepairWindow;

    void RefreshProjectSetup();

    void ChooseTool(bool IsRepak);

    void PrimeInProjectCache();

    bool InProject(const FString &Package);

    // Whether any selected package is already in the project, which makes Import a reimport.
    bool ReimportSelected();

    void UpdateSelectionSummary();

    void SelectAllImported();

    void InvalidateImportReview();

    void PrepareGameFolder();

    // Rewrites the project's collision, navigation, renderer and world settings from the game, keeping a copy of the
    // project's DefaultEngine.ini as it was before the first change. AutoSetUpProject runs it once by itself, the first
    // time the game folder is read in a project that needs it; Set up project runs it on a click.
    void SetUpProject(bool Automatic = false);
    void AutoSetUpProject();

    void FieldChanged(FString &Value);

    static FString KindLabel(const FString &Kind);

    FP4KadanImportSettings EffectiveSettings() const;

    bool ReadSource();

    TSharedRef<SWidget> PathField(const FString &Name, FString &Value, bool Folder);

    TSharedRef<SWidget> ProjectSetupStrip();


    TSharedRef<SWidget> MissingTools();

    TSharedRef<SWidget> FilterRow();

    TSharedRef<SWidget> SourceBrowser();

    TSharedRef<SWidget> ImportActions();

    void RebuildFolders();

    void Filter();

    void RequestReimport();

    bool ReviewImport(bool KeepExisting, bool Quiet = false);

    void ShowImportResult(const FP4KadanImportResult &Result);
};
} // namespace P4KadanEditorPrivate
