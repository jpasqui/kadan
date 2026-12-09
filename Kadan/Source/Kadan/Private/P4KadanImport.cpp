// One run of an import plan (P4KadanRunImport): the order of its steps.

#include "P4KadanImportInternal.h"
#include "P4BlueprintResetScope.h"
#include "P4GameBuild.h"
#include "P4GamePaths.h"
#include "P4ExportContainer.h"
#include "P4ExportProgress.h"
#include "P4KadanPathDefaults.h"
#include "P4KadanSettings.h"
#include "P4KadanSourceCatalog.h"
#include "Engine/Blueprint.h"
#include "Interfaces/IPluginManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "MaterialShared.h"
#include "Misc/FeedbackContext.h"
#include "Misc/ScopeExit.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/MetaData.h"
#include "UObject/UObjectGlobals.h"

using namespace P4KadanImport;

namespace
{
TSet<TWeakObjectPtr<UMaterialInterface>>* ActiveDeferredMaterials = nullptr;

// The levels of the plan, whose saved state a reimport captures before a dependency changes them. None
// when the run resumes.
TSet<FString> WorldsToSave(const FP4KadanImportPlan& Plan, bool Resume)
{
    TSet<FString> SavedWorlds;
    if (!Resume)
        for (const auto& Asset : Plan.Assets)
            if (Asset.IsValid() && Asset->Kind == TEXT("World"))
                SavedWorlds.Add(Asset->Package);
    return SavedWorlds;
}

} // namespace

bool P4IsDeferringMaterialShaderCompiles()
{
    return IsInGameThread() && ActiveDeferredMaterials != nullptr;
}

void P4NoteDeferredMaterialShaderCompile(UMaterialInterface* Material)
{
    if (IsInGameThread() && ActiveDeferredMaterials && IsValid(Material))
        ActiveDeferredMaterials->Add(Material);
}

FP4KadanImportRun::FP4KadanImportRun(
    const FP4KadanImportSettings& InSettings, const FP4KadanImportPlan& InPlan, bool InResume)
    : Settings(InSettings), Plan(InPlan), Resume(InResume), SavedWorlds(WorldsToSave(InPlan, InResume)),
      ReimportScope(!InResume, SavedWorlds), Folder(FPaths::ProjectSavedDir() / TEXT("Kadan")),
      File(Folder / TEXT("import-result.json")), MissingWarnings(InPlan.MissingWarnings),
      BestEffort(InSettings.AllowGameBackedLevels), ExecutionEdges(InPlan.ExecutionEdges),
      RecoveryArchive(InSettings.ShaderArchive), Sources(InPlan.Scanned.Num() ? InPlan.Scanned : InPlan.Assets),
      CyclicAnimations(InPlan.CyclicAnimations), DeclarationReferences(InPlan.DeclarationReferences),
      DeclarationDeferred(InPlan.DeclarationDeferred), Originals(Folder / TEXT("OriginalPackages")),
      Library(InSettings)
{
    MaterialShouldCancel = [this]() { return Cancelled; };
}

FP4KadanImportResult FP4KadanImportRun::Execute()
{
    if (!ReimportScope.Error.IsEmpty())
    {
        Out.Problems.Add(ReimportScope.Error);
        return Out;
    }

    // Defer/cancel background D3D11 shader compilation while importing so ShaderCompileWorker
    // processes do not saturate CPU/commit, then re-queue rendering shaders for every material
    // that is still loaded once the import finishes.
    TSet<TWeakObjectPtr<UMaterialInterface>> DeferredMaterials;
    TSet<TWeakObjectPtr<UMaterialInterface>>* const PreviousDeferredMaterials = ActiveDeferredMaterials;
    FDelegateHandle CancelLoadedMaterialShaders;
    if (!GUsingNullRHI)
    {
        ActiveDeferredMaterials = &DeferredMaterials;
        CancelLoadedMaterialShaders = FCoreUObjectDelegates::OnAssetLoaded.AddLambda(
            [](UObject* Asset)
            {
                if (UMaterial* Material = Cast<UMaterial>(Asset))
                {
                    Material->CancelOutstandingCompilation();
                    P4NoteDeferredMaterialShaderCompile(Material);
                }
                else if (UMaterialInstance* Instance = Cast<UMaterialInstance>(Asset))
                {
                    for (int32 Quality = 0; Quality < EMaterialQualityLevel::Num; ++Quality)
                        if (FMaterialResource* Resource =
                                Instance->GetMaterialResource(GMaxRHIFeatureLevel, EMaterialQualityLevel::Type(Quality)))
                            Resource->CancelCompilation();
                    P4NoteDeferredMaterialShaderCompile(Instance);
                }
            });
    }
    ON_SCOPE_EXIT
    {
        if (CancelLoadedMaterialShaders.IsValid())
            FCoreUObjectDelegates::OnAssetLoaded.Remove(CancelLoadedMaterialShaders);
        ActiveDeferredMaterials = PreviousDeferredMaterials;
        if (!GUsingNullRHI && DeferredMaterials.Num() > 0)
        {
            if (PreviousDeferredMaterials)
            {
                PreviousDeferredMaterials->Append(DeferredMaterials);
            }
            else
            {
                if (Progress)
                    Progress->EnterProgressFrame(1.f, FText::FromString(TEXT("Updating materials for viewport...")));
                FMaterialUpdateContext UpdateContext;
                for (const TWeakObjectPtr<UMaterialInterface>& Weak : DeferredMaterials)
                {
                    if (UMaterialInterface* Material = Weak.Get())
                    {
                        if (IsValid(Material))
                        {
                            UpdateContext.AddMaterialInterface(Material);
                            Material->ForceRecompileForRendering();
                        }
                    }
                }
            }
        }
    };

    Result->SetObjectField(TEXT("assets"), Replies);
    Result->SetBoolField(TEXT("allow_game_backed_levels"), Settings.AllowGameBackedLevels);
    IFileManager::Get().MakeDirectory(*Folder, true);
    RunStarted = FPlatformTime::Seconds();
    for (TObjectIterator<UPackage> It; It; ++It)
    {
        PackagesBeforeRun.Add(FObjectKey(*It));
        if (It->IsDirty())
            DirtyBeforeRun.Add(FObjectKey(*It));
    }
    CapturedDirtyBeforeRun = true;
    if (!IsInGameThread() || !GEditor)
        Problems.Add(MakeShared<FJsonValueString>(TEXT("Import must run in the editor on its main thread.")));
    const FString Unsupported = P4GameBuildUnsupported(Settings.GamePaks);
    if (!Unsupported.IsEmpty())
        Problems.Add(MakeShared<FJsonValueString>(Unsupported));
    for (const FString& Problem : Plan.Problems)
        Problems.Add(MakeShared<FJsonValueString>(Problem));
    Warnings.Append(Plan.Warnings);
    if (Problems.Num())
        return Finish();
    Checkpoint();
    if (ReportWriteFailed)
        return Finish();
    SetUpMaterialRecovery();
    if (!CheckRequestedSources())
        return Finish();
    // Reading and converting the game's files comes before the import knows how many packages it has, and can take
    // minutes on a first import of a big map, so the progress window opens first and counts the packages after.
    StartProgress();
    if (!ReadGameFiles())
        return Finish();
    DeferTableDependents();
    KeepNamedReady = true;
    CountProgress();
    ImportAssets();
    Progress->EnterProgressFrame(1.f, FText::FromString(TEXT("Scanning imported assets...")));
    ScanSeededAssets();
    Progress->EnterProgressFrame(1.f, FText::FromString(TEXT("Importing remaining dependencies...")));
    ImportRemainingDeclaredDependencies();
    Progress->EnterProgressFrame(1.f, FText::FromString(TEXT("Checking imported levels...")));
    ReimportLevelsChangedWhenOpened();
    Progress->EnterProgressFrame(1.f, FText::FromString(TEXT("Verifying imported classes...")));
    ProveStrictClassDefaults();
    if (FP4MaterialRecovery* Recovery = ActiveMaterialRecovery())
    {
        const FString Preview = Recovery->PreviewNote();
        if (!Preview.IsEmpty())
            Warnings.AddUnique(Preview);
    }
    Progress->EnterProgressFrame(1.f, FText::FromString(TEXT("Finalizing import...")));
    return Finish();
}

bool FP4KadanImportRun::AssetCanRemainInGame(EP4OriginalAssetImportError Error)
{
    switch (Error)
    {
        case EP4OriginalAssetImportError::NativeDataUnsupported:
        case EP4OriginalAssetImportError::ObjectOutsideAsset:
        case EP4OriginalAssetImportError::ClassUnavailable:
        case EP4OriginalAssetImportError::PropertyApplicationFailed:
        case EP4OriginalAssetImportError::NativeFillFailed:
        case EP4OriginalAssetImportError::InvalidRowType:
        case EP4OriginalAssetImportError::RowPropertyUnavailable:
        case EP4OriginalAssetImportError::RowPropertyApplicationFailed:
        case EP4OriginalAssetImportError::CookDiffers:
        case EP4OriginalAssetImportError::NativeComparisonFailed:
            return true;
        default:
            return false; // Source/record/save failures and creator destinations are never hidden.
    }
}

TArray<FString> FP4KadanImportRun::ExecutionDependencies(const FP4KadanSourceAsset& Asset)
{
    TArray<FString> Edges;
    FString Error;
    if (!ExecutionEdges.Dependencies(Asset, Edges, Error))
    {
        Problems.Add(MakeShared<FJsonValueString>(Asset.Package + TEXT(" execution source changed: ") + Error));
        FatalFailure = true;
    }
    return Edges;
}

FString FP4KadanImportRun::NeededAndMissing(const FP4KadanSourceAsset& Asset)
{
    for (const FString& Dependency : ExecutionDependencies(Asset))
        if (NotImported.Contains(FName(*Dependency)) && !StaysTheGames.Contains(FName(*Dependency)) &&
            !SoftDependency(Asset, Dependency))
            return Dependency;
    return FString();
}

void FP4KadanImportRun::SetUpMaterialRecovery()
{
    // A master is merged from every one of its instances in the game folder, not only the ones this
    // import needs, so that its graph is the same whichever map brought it in.
    const double RecoveryStarted = FPlatformTime::Seconds();
    MaterialRecovery = MakeUnique<FP4MaterialRecovery>(
        Settings.GameFolder, Plan.Scanned.Num() ? Plan.Scanned : Plan.Assets, RecoveryArchive);
    Spent(TEXT("material recovery setup"), RecoveryStarted);
    SourceScope = MakeUnique<FP4KadanImportSourceScope>(Sources);
}

bool FP4KadanImportRun::CheckRequestedSources()
{
    if (Plan.bMaterialExecutionDeferred)
    {
        TSet<FName> Identities;
        FString Error;
        if (Settings.GamePaks.IsEmpty() || Plan.RequestedPackages.Num() != Plan.Roots ||
            Plan.RequestedSourceDigests.Num() != Plan.Roots || (Plan.Roots == 0 && Plan.Assets.Num() != 0))
            Problems.Add(MakeShared<FJsonValueString>(
                TEXT("Material execution plan lacks its complete requested-root identity contract.")));
        for (const FString& Package : Plan.RequestedPackages)
        {
            const FName Key(*Package);
            const FString* Expected = Plan.RequestedSourceDigests.Find(Key);
            TSharedPtr<FP4KadanSourceAsset> Found;
            for (const auto& Row : Sources)
                if (Row.IsValid() && FName(*Row->Package) == Key)
                {
                    if (Found.IsValid())
                    {
                        Found.Reset();
                        break;
                    }
                    Found = Row;
                }
            FString Actual;
            if (Identities.Contains(Key) || !Expected || !Found.IsValid() ||
                !Found->Package.Equals(Package, ESearchCase::CaseSensitive) ||
                !P4KadanRequestedSourceDigest(*Found, Actual, Error) || !P4ExactNativeString(Actual, *Expected))
                Problems.Add(MakeShared<FJsonValueString>(
                    Package + TEXT(" requested-root source identity differs before import: ") + Error));
            Identities.Add(Key);
        }
        if (!ExecutionEdges.Current(Error))
            Problems.Add(MakeShared<FJsonValueString>(TEXT("Material execution plan source changed: ") + Error));
        if (Problems.Num())
            return false;
    }
    return true;
}

void FP4KadanImportRun::StartProgress()
{
    Progress = MakeUnique<FScopedSlowTask>(100.f, FText::FromString(TEXT("Preparing game files...")));
    if (!IsRunningCommandlet())
        Progress->MakeDialog(true);
}

// The packages the selection needs, read and converted from the game's files. The container tool repaints the
// progress window while the editor waits on it, and a cancel ends the import after the step it is on, as a cancel
// later in the import does.
bool FP4KadanImportRun::ReadGameFiles()
{
    FP4ExportProgressScope Repaint(nullptr,
        [this]()
        {
            // Only while this import's window is the innermost one: a nested task keeps its own steps.
            const FSlowTaskStack& Stack = GWarn->GetScopeStack();
            if (Stack.Num() && Stack.Last() == Progress.Get())
                Progress->EnterProgressFrame(0.f);
        });
    const auto Stopped = [this]()
    {
        Cancelled |= Progress->ShouldCancel();
        return Cancelled;
    };
    Progress->EnterProgressFrame(10.f, FText::FromString(TEXT("Reading selected game files...")));
    if (!BringInSelected() || Stopped())
        return false;
    Progress->EnterProgressFrame(10.f, FText::FromString(TEXT("Reading required dependencies...")));
    if (!BringInKeptDependencies() || Stopped())
        return false;
    Progress->EnterProgressFrame(5.f, FText::FromString(TEXT("Inspecting data tables...")));
    return DiscoverTableClassDeclarations() && !Stopped();
}

// From here each package of the import is one step of the progress window, plus a fixed tail for post-import steps.
void FP4KadanImportRun::CountProgress()
{
    Progress->TotalAmountOfWork = Progress->CompletedWork + float(FMath::Max(1, AssetsToImport.Num())) + 7.f;
    Progress->DefaultMessage = FText::FromString(TEXT("Importing game content"));
    MaterialShouldCancel = [this]()
    {
        return MaterialCancelPoll.ShouldCancel(
            Cancelled, []() { return FPlatformTime::Seconds(); }, [this]() { return Progress->ShouldCancel(); });
    };
}

void FP4KadanImportRun::ImportAssets()
{
    Progress->EnterProgressFrame(1.f, FText::FromString(TEXT("Preparing material families...")));
    PrestageMaterialFamilies(AssetsToImport);
    int32 BlueprintBatchWeight = 0;
    for (const auto& Asset : AssetsToImport)
        if (BlueprintKind(Asset->Kind) && !DeclarationDeferred.Contains(FName(*Asset->Package)) &&
            !(Resume && ExistingOrFromLibrary(Asset->Package)))
            ++BlueprintBatchWeight;
    const int32 TotalAssets = AssetsToImport.Num();
    for (int32 Index = 0; Index < TotalAssets; ++Index)
    {
        const auto& Asset = AssetsToImport[Index];
        if (BlueprintKind(Asset->Kind) && BlueprintsRun)
            continue;
        if (Progress->ShouldCancel())
        {
            Cancelled = true;
            break;
        }
        if (DeclarationDeferred.Contains(FName(*Asset->Package)))
        {
            Progress->EnterProgressFrame(1.f);
            continue;
        }
        const bool WillRunBlueprintBatch =
            BlueprintKind(Asset->Kind) && !(Resume && ExistingOrFromLibrary(Asset->Package));
        if (WillRunBlueprintBatch)
        {
            const float Weight = float(FMath::Max(1, BlueprintBatchWeight));
            Progress->EnterProgressFrame(Weight, FText::FromString(TEXT("Importing Blueprints...")));
        }
        else
        {
            const FString ShortName = FPackageName::GetShortName(Asset->Package);
            Progress->EnterProgressFrame(1.f,
                FText::FromString(FString::Printf(TEXT("Importing %s (%d / %d)"), *ShortName, Index + 1, TotalAssets)));
        }
        ReleaseFinishedAssets();
        WaitForMemory();
        // Saved assets stay in the project, so the next run picks up from here once there is room.
        const FString DiskFull = P4DiskFullMessage(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
        if (!DiskFull.IsEmpty())
        {
            Problems.Add(MakeShared<FJsonValueString>(DiskFull));
            FatalFailure = true;
            Checkpoint(true);
            break;
        }
        // A warm resume may have no new Blueprint batch at all. Deferred
        // native tables still have to finish before a world consumes them.
        if (Asset->Kind == TEXT("World") && HasDeferredDependencies())
        {
            SnapshotExistingClasses();
            FString Error;
            if (!ImportDeclaredDependencies(TMap<FName, UClass*>(), Error))
            {
                Problems.Add(MakeShared<FJsonValueString>(Error));
                FatalFailure = true;
                Checkpoint(true);
                break;
            }
        }
        if (!BlueprintKind(Asset->Kind))
        {
            if (!ImportOne(Asset))
                break;
            continue;
        }
        if (Resume && ExistingOrFromLibrary(Asset->Package))
        {
            auto Reply = MakeShared<FJsonObject>();
            Reply->SetBoolField(TEXT("valid"), true);
            Reply->SetStringField(TEXT("state"), TEXT("existing asset preserved"));
            Replies->SetObjectField(Asset->Package, Reply);
            // A Blueprint kept from an earlier map or the library still needs the kept game assets it names
            // (an effect its component holds) in this project, or its values lose them.
            TArray<FString> Kept;
            for (const FString& Dependency : Asset->Dependencies)
                if (!SoftDependency(*Asset, Dependency) && KeptSources.Contains(FName(*Dependency)) &&
                    !ExistingReal(Dependency))
                    Kept.Add(Dependency);
            if (Kept.Num() && !KeepReferences(MoveTemp(Kept)))
                break;
            continue;
        }
        if (BlueprintKind(Asset->Kind))
        {
            if (!ImportBlueprintBatch())
                break;
            continue;
        }
    }
}

// An editor keeps every loaded asset while it has RF_Standalone, and nothing collects garbage inside an import, so a
// large map held everything it imported until the end (24 GB for Area006_P). Between assets, each time the editor has
// grown by some gigabytes, the saved packages this run loaded are let go. An asset still needed stays through what
// refers to it, and one needed later loads again from its saved file. Classes and levels stay: other objects are built
// on them. Changed packages and packages loaded before the run are left as they are.
void FP4KadanImportRun::ReleaseFinishedAssets(bool Force)
{
    constexpr double GigaBytes = 1024.0 * 1024.0 * 1024.0;
    // Sooner when the computer is running out.
    const double GrowthBeforeRelease = (double(P4AvailableCommitBytes()) < 8.0 * GigaBytes ? 0.5 : 2.0) * GigaBytes;
    const double Used = double(FPlatformMemory::GetStats().UsedPhysical);
    if ((!Force && Used - MemoryAtLastRelease < GrowthBeforeRelease) || IsGarbageCollecting() || GIsSavingPackage || IsAsyncLoading())
        return;
    const double Started = FPlatformTime::Seconds();
    TArray<TWeakObjectPtr<UObject>> Cleared;
    for (TObjectIterator<UPackage> It; It; ++It)
    {
        UPackage* Package = *It;
        if (PackagesBeforeRun.Contains(FObjectKey(Package)) || Package == GetTransientPackage() || Package->IsDirty() ||
            Package->IsRooted())
            continue;
        bool Stays = false;
        TArray<UObject*> Standalone;
        ForEachObjectWithPackage(Package,
            [&](UObject* Object)
            {
                if (Object->IsA<UClass>() || Object->IsA<UWorld>() || Object->IsA<UBlueprintCore>())
                {
                    Stays = true;
                    return false;
                }
                if (Object->HasAnyFlags(RF_Standalone))
                    Standalone.Add(Object);
                return true;
            });
        if (Stays)
            continue;
        for (UObject* Object : Standalone)
        {
            Object->ClearFlags(RF_Standalone);
            Cleared.Add(Object);
        }
    }
    if (Cleared.Num())
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    for (const TWeakObjectPtr<UObject>& Kept : Cleared)
        if (UObject* Object = Kept.Get())
            Object->SetFlags(RF_Standalone);
    MemoryAtLastRelease = double(FPlatformMemory::GetStats().UsedPhysical);
    Spent(TEXT("letting go of finished assets"), Started);
}

// The levels the run imported are let go when it ends, as the editor lets go of a level it closes. A level the
// import made is its own world in memory, already shown: its map would find it loaded and never add it to the map's
// world when it opens, and the map would then outlive its world. A level something else still holds stays loaded,
// so it is also put back to loaded and not shown, as a level read from disk is. Levels of the map open in the editor
// and changed levels are left as they are.
void FP4KadanImportRun::ReleaseSavedLevels()
{
    if (!GEditor || IsGarbageCollecting() || GIsSavingPackage || IsAsyncLoading())
        return;
    UWorld* Open = GEditor->GetEditorWorldContext().World();
    TArray<UPackage*> Packages;
    for (const auto& Pair : Out.Imported)
    {
        UPackage* Package = Pair.Value == TEXT("World") ? FindPackage(nullptr, *Pair.Key) : nullptr;
        UWorld* World = Package ? UWorld::FindWorldInPackage(Package) : nullptr;
        if (!World || Package->IsDirty() || World == Open ||
            (Open && Open->GetLevels().Contains(World->PersistentLevel)))
            continue;
        if (World->bIsWorldInitialized)
            World->CleanupWorld();
        if (World->PersistentLevel)
            World->PersistentLevel->bIsVisible = false;
        Packages.Add(Package);
    }
    TArray<TWeakObjectPtr<UPackage>> Released(Packages);
    FText Error;
    if (Packages.Num() && !UPackageTools::UnloadPackages(Packages, Error) && !Error.IsEmpty())
        Warnings.AddUnique(TEXT("The imported levels stay loaded until the editor closes: ") + Error.ToString());
    // Only saved levels were released, so a level that stays loaded has nothing unsaved: what cleaning up its world
    // marked is not an edit, and the map would otherwise ask to be saved and export as an empty edit.
    for (const TWeakObjectPtr<UPackage>& Package : Released)
        if (Package.IsValid())
            Package->SetDirtyFlag(false);
}

FP4KadanImportResult P4KadanRunImport(
    const FP4KadanImportSettings& Settings, const FP4KadanImportPlan& Plan, bool Resume)
{
    FP4KadanImportRun Run(Settings, Plan, Resume);
    return Run.Execute();
}

bool P4KadanLoadConfiguredImportSettings(FP4KadanImportSettings& Out, FString& Error)
{
    Out = FP4KadanImportSettings();
    Error.Reset();
    FString GameFolder, GamePaks, Retoc, Repak, ExportFolder, GameLocation, ShaderArchive;
    bool UseExtractedPackages = false;
    P4KadanSettings::Read(P4KadanSettings::GameFolder, GameFolder);
    P4KadanSettings::Read(P4KadanSettings::GamePaks, GamePaks);
    P4KadanSettings::Read(P4KadanSettings::Retoc, Retoc);
    P4KadanSettings::Read(P4KadanSettings::Repak, Repak);
    P4KadanSettings::Read(P4KadanSettings::ExportFolder, ExportFolder);
    P4KadanSettings::Read(P4KadanSettings::GameLocation, GameLocation);
    P4KadanSettings::Read(P4KadanSettings::ShaderArchive, ShaderArchive);
    P4KadanSettings::Read(P4KadanSettings::UseExtractedPackages, UseExtractedPackages);

    FP4KadanPathDefaults Current;
    Current.GameFolder = GameFolder;
    Current.GamePaks = GamePaks;
    Current.Retoc = Retoc;
    Current.Repak = Repak;
    Current.ExportFolder = ExportFolder;
    const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("Kadan"));
    const auto Defaults = P4KadanDiscoverPaths(Current, Plugin ? Plugin->GetBaseDir() : FString(), FPaths::ProjectDir(),
        FPaths::ProjectSavedDir(), FPlatformMisc::GetEnvironmentVariable(TEXT("PATH")));

    Out.Retoc = Defaults.Retoc;
    Out.Repak = Defaults.Repak;
    Out.ShaderArchive = ShaderArchive;
    Out.AllowGameBackedLevels = true;
    if (UseExtractedPackages)
    {
        Out.GameFolder = Defaults.GameFolder;
        Out.GamePaks = Defaults.GamePaks;
        if (Out.GameFolder.IsEmpty())
        {
            Error = TEXT("Set your extracted Pikmin 4 folder in Kadan Import before resetting an asset.");
            return false;
        }
        return true;
    }

    const FString RawLocation = !GameLocation.IsEmpty() ? GameLocation : Defaults.GamePaks;
    if (RawLocation.IsEmpty())
    {
        Error = TEXT("Set your Pikmin 4 game files folder in Kadan Import before resetting an asset.");
        return false;
    }
    FString NormalizedPaks;
    if (!P4KadanNormalizeGamePaks(RawLocation, NormalizedPaks, Error))
        return false;
    if (Out.Retoc.IsEmpty())
    {
        Error = TEXT("retoc.exe is missing. Check your Kadan installation before resetting an asset.");
        return false;
    }
    Out.GamePaks = NormalizedPaks;
    Out.GameFolder = P4KadanCatalogGameFolder();
    return true;
}

FP4KadanImportResult P4KadanRunImportResettingPackages(
    const FP4KadanImportSettings& Settings, const FP4KadanImportPlan& Plan, const TSet<FString>& Packages)
{
    TSet<FName> RequestedNames;
    for (const FString& Candidate : Packages)
        RequestedNames.Add(FName(*Candidate));
    TSet<FName> CanonicalTargets;
    TArray<FString> TargetStrings;
    for (const auto& Asset : Plan.Assets)
    {
        if (!Asset.IsValid() || Asset->Kind == TEXT("World"))
            continue;
        const FName AssetName(*Asset->Package);
        if (RequestedNames.Contains(AssetName) && !CanonicalTargets.Contains(AssetName))
        {
            CanonicalTargets.Add(AssetName);
            TargetStrings.Add(Asset->Package);
        }
    }

    struct FBlueprintBackup
    {
        TWeakObjectPtr<UBlueprint> Blueprint;
        TWeakObjectPtr<UPackage> Package;
        FString PackageName;
        bool WasDirty = false;
        bool HadEditedTag = false;
        FString SavedEditedTag;
    };
    TArray<FBlueprintBackup> BlueprintBackups;
    TArray<TUniquePtr<FP4KadanForceResetPackageScope>> ForceScopes;
    TArray<TUniquePtr<FP4BlueprintFullResetScope>> BlueprintScopes;
    UAssetEditorSubsystem* Editors = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;

    for (const FString& Target : TargetStrings)
    {
        UObject* Existing = FindObject<UObject>(nullptr, *P4ObjectPathOf(Target));
        if (!Existing && FPackageName::DoesPackageExist(Target))
            Existing = LoadObject<UObject>(nullptr, *P4ObjectPathOf(Target), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (Existing && Existing->IsA<UWorld>())
            continue;
        if (Existing && Editors)
            Editors->CloseAllEditorsForAsset(Existing);
        if (UBlueprint* ExistingBlueprint = Cast<UBlueprint>(Existing))
        {
            if (UPackage* BpPkg = ExistingBlueprint->GetOutermost())
            {
                FBlueprintBackup Backup;
                Backup.Blueprint = ExistingBlueprint;
                Backup.Package = BpPkg;
                Backup.PackageName = Target;
                Backup.WasDirty = BpPkg->IsDirty();
                if (UMetaData* Meta = BpPkg->GetMetaData())
                {
                    Backup.HadEditedTag = Meta->HasValue(ExistingBlueprint, TEXT("P4KadanEditedGameBlueprint"));
                    if (Backup.HadEditedTag)
                    {
                        Backup.SavedEditedTag = Meta->GetValue(ExistingBlueprint, TEXT("P4KadanEditedGameBlueprint"));
                        Meta->RemoveValue(ExistingBlueprint, TEXT("P4KadanEditedGameBlueprint"));
                    }
                }
                BpPkg->SetDirtyFlag(false);
                BlueprintBackups.Add(MoveTemp(Backup));
            }
        }
        ForceScopes.Add(MakeUnique<FP4KadanForceResetPackageScope>(Target));
        BlueprintScopes.Add(MakeUnique<FP4BlueprintFullResetScope>(Target));
    }

    const FP4KadanImportResult Imported = P4KadanRunImport(Settings, Plan, false);

    // Restore edited metadata/dirty state for any Blueprint that failed to reset.
    for (const FBlueprintBackup& Backup : BlueprintBackups)
    {
        const bool Succeeded =
            Imported.Imported.Contains(Backup.PackageName) && !Imported.NotImported.Contains(Backup.PackageName);
        if (!Succeeded && Backup.Blueprint.IsValid() && Backup.Package.IsValid())
        {
            if (Backup.HadEditedTag)
            {
                if (UMetaData* Meta = Backup.Package->GetMetaData())
                    Meta->SetValue(Backup.Blueprint.Get(), TEXT("P4KadanEditedGameBlueprint"), *Backup.SavedEditedTag);
            }
            Backup.Package->SetDirtyFlag(Backup.WasDirty);
        }
    }
    return Imported;
}

bool P4KadanResetGameAssets(const FP4KadanImportSettings& Settings, const TArray<FString>& Packages, FString& Error)
{
    Error.Reset();
    if (!IsInGameThread() || !GEditor)
    {
        Error = TEXT("Reset to game must run on the editor main thread.");
        return false;
    }
    if (!Packages.Num())
    {
        Error = TEXT("Choose at least one game package to reset.");
        return false;
    }
    TSet<FString> Roots;
    for (const FString& Package : Packages)
    {
        if (!P4IsContentPackage(Package) || P4IsModFolderPackage(Package))
        {
            Error = TEXT("Only stock game packages can be reset to the game asset.");
            return false;
        }
        UObject* Existing = FindObject<UObject>(nullptr, *P4ObjectPathOf(Package));
        if (!Existing && FPackageName::DoesPackageExist(Package))
            Existing = LoadObject<UObject>(nullptr, *P4ObjectPathOf(Package), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (Existing && Existing->IsA<UWorld>())
        {
            Error = TEXT("Reset to game does not support levels. Reimport the map from Kadan Import instead.");
            return false;
        }
        Roots.Add(Package);
    }

    const FP4KadanImportPlan Plan = P4KadanPlanImport(Settings, Roots, false);
    if (Plan.Problems.Num())
    {
        Error = FString::Join(Plan.Problems, TEXT("\n"));
        return false;
    }
    TArray<FString> CanonicalTargets;
    for (const FString& Package : Roots)
    {
        const TSharedPtr<FP4KadanSourceAsset>* TargetAsset = Plan.Assets.FindByPredicate(
            [&](const TSharedPtr<FP4KadanSourceAsset>& Asset)
            { return Asset.IsValid() && FName(*Asset->Package) == FName(*Package); });
        if (!TargetAsset || !TargetAsset->IsValid())
        {
            Error = Package + TEXT(" was not found in your Pikmin 4 game files.");
            return false;
        }
        if ((*TargetAsset)->Kind == TEXT("World"))
        {
            Error = TEXT("Reset to game does not support levels. Reimport the map from Kadan Import instead.");
            return false;
        }
        CanonicalTargets.Add((*TargetAsset)->Package);
    }

    const FP4KadanImportResult Imported = P4KadanRunImportResettingPackages(Settings, Plan, Roots);
    bool AllImported = Imported.Ok;
    for (const FString& Target : CanonicalTargets)
        if (!Imported.Imported.Contains(Target) || Imported.NotImported.Contains(Target))
            AllImported = false;
    if (!AllImported)
    {
        if (Imported.Problems.Num())
            Error = FString::Join(Imported.Problems, TEXT("\n"));
        else if (Imported.Warnings.Num())
            Error = FString::Join(Imported.Warnings, TEXT("\n"));
        else
            Error = TEXT("Could not reset the selected game assets from the game files.");
        return false;
    }
    return true;
}

bool P4KadanResetGameAsset(const FP4KadanImportSettings& Settings, const FString& Package, FString& Error)
{
    return P4KadanResetGameAssets(Settings, {Package}, Error);
}
