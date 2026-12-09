#include "P4ExportSelection.h"
#include "P4LevelForms.h"
#include "P4Common.h"
#include "P4GamePaths.h"
#include "P4ExportContainer.h"
#include "P4ExportProgress.h"
#include "P4GameReplacement.h"
#include "P4KadanAssetPolicy.h"
#include "P4OriginalRecord.h"
#include "P4AuthoringRows.h"
#include "P4LevelChanges.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "Materials/MaterialInstance.h"
#include "AssetRegistryModule.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopedSlowTask.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

namespace
{
bool Package(const FString& Path)
{
    for (TCHAR C : Path)
        if (C == 0)
            return false;
    return P4IsValidContentPackage(Path);
}
FString SelectionFile(const FString& Directory, const FString& Id)
{
    return FPaths::Combine(Directory, TEXT("Config/KadanSelections"), Id + TEXT(".json"));
}
// Why an edited game asset that is not shipped whole cannot ship, in a sentence for the person.
FString EditRefusal(UObject* Object)
{
    const auto Policy = P4Kadan::GetAssetPolicy(Object);
    if (Policy.ReferenceOnly)
        return Policy.Reason;
    // Actor Blueprints and material instances ship whole by routes of their own, with their own checks.
    if (Object->IsA<UBlueprint>() || Object->IsA<UMaterialInstance>())
        return TEXT("Kadan cannot export these edits at the game's path.");
    if (!P4Kadan::HasWholeGameAssetRoute(Object))
        return Policy.Reason.IsEmpty()
            ? FString(TEXT("Export has no route for this kind of game asset yet, so it cannot ship your edits."))
            : Policy.Reason;
    return TEXT("Kadan cannot compare this game asset with its import, so it cannot tell your edits apart. Reimport "
                "it from the game, then edit it again.");
}
} //namespace

bool P4ValidateExportRoots(const TArray<FP4ExportRoot>& Roots, FString& Error)
{
    if (!Roots.Num() || Roots.Num() > 256)
    {
        Error = TEXT("Choose between one and 256 package or folder roots");
        return false;
    }
    TSet<FString> Seen;
    for (const FP4ExportRoot& Root : Roots)
    {
        if ((Root.Kind != EP4ExportRootKind::Package && Root.Kind != EP4ExportRootKind::Folder) || !Package(Root.Path))
        {
            Error = TEXT("Selection roots must be canonical /Game package or folder paths");
            return false;
        }
        const FString Key = FString::FromInt(int32(Root.Kind)) + TEXT(":") + Root.Path.ToLower();
        if (Seen.Contains(Key))
        {
            Error = Root.Path + TEXT(" is selected twice.");
            return false;
        }
        Seen.Add(Key);
    }
    Error.Reset();
    return true;
}

bool P4ReadExportRoots(
    const FString& Directory, const FP4ModDescriptor& Mod, TArray<FP4ExportRoot>& Out, FString& Error)
{
    if (Directory.IsEmpty() || !P4ValidateModDescriptor(Mod, Error))
    {
        if (Error.IsEmpty())
            Error = TEXT("A project directory is required");
        return false;
    }
    const FString File = SelectionFile(Directory, Mod.Id);
    FString Text;
    const int64 Size = IFileManager::Get().FileSize(*File);
    if (Size < 0)
    {
        Out.Reset();
        Error.Reset();
        return true;
    } // A newly created mod has no roots yet.
    if (Size > 65536 || !FFileHelper::LoadFileToString(Text, *File))
    {
        Error = TEXT("Saved selection is missing, unreadable or exceeds 64 KiB");
        return false;
    }
    TSharedPtr<FJsonObject> Json;
    double Format = 0;
    FString Id;
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (!P4ParseJson(Text, Json) || Json->Values.Num() != 3 || !Json->HasTypedField<EJson::Number>(TEXT("format")) ||
        !Json->TryGetNumberField(TEXT("format"), Format) || Format != 1 || !Json->TryGetStringField(TEXT("id"), Id) ||
        !Id.Equals(Mod.Id, ESearchCase::CaseSensitive) || !Json->TryGetArrayField(TEXT("roots"), Rows))
    {
        Error = TEXT("Invalid saved selection document");
        return false;
    }
    TArray<FP4ExportRoot> Candidate;
    for (const TSharedPtr<FJsonValue>& Value : *Rows)
    {
        const TSharedPtr<FJsonObject>* Object = nullptr;
        FString Kind;
        FP4ExportRoot Root;
        if (!Value.IsValid() || !Value->TryGetObject(Object) || !Object->IsValid() || (*Object)->Values.Num() != 2 ||
            !(*Object)->TryGetStringField(TEXT("kind"), Kind) ||
            !(*Object)->TryGetStringField(TEXT("path"), Root.Path) ||
            (Kind != TEXT("package") && Kind != TEXT("folder")))
        {
            Error = TEXT("Invalid selection root document");
            return false;
        }
        Root.Kind = Kind == TEXT("package") ? EP4ExportRootKind::Package : EP4ExportRootKind::Folder;
        Candidate.Add(MoveTemp(Root));
    }
    if (Candidate.Num() && !P4ValidateExportRoots(Candidate, Error))
        return false;
    Out = MoveTemp(Candidate);
    return true;
}

bool P4WriteExportRoots(
    const FString& Directory, const FP4ModDescriptor& Mod, const TArray<FP4ExportRoot>& Roots, FString& Error)
{
    if (Directory.IsEmpty() || !P4ValidateModDescriptor(Mod, Error) ||
        (Roots.Num() && !P4ValidateExportRoots(Roots, Error)))
    {
        if (Error.IsEmpty())
            Error = TEXT("A project directory is required");
        return false;
    }
    auto Json = MakeShared<FJsonObject>();
    Json->SetNumberField(TEXT("format"), 1);
    Json->SetStringField(TEXT("id"), Mod.Id);
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const FP4ExportRoot& Root : Roots)
    {
        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("kind"), Root.Kind == EP4ExportRootKind::Package ? TEXT("package") : TEXT("folder"));
        Row->SetStringField(TEXT("path"), Root.Path);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Json->SetArrayField(TEXT("roots"), Rows);
    FString Text;
    FJsonSerializer::Serialize(Json, TJsonWriterFactory<>::Create(&Text));
    const FTCHARToUTF8 Encoded(*Text);
    if (Encoded.Length() > 65536)
    {
        Error = TEXT("Serialized selection exceeds 64 KiB");
        return false;
    }
    const FString File = SelectionFile(Directory, Mod.Id);
    const FString Temporary = File + TEXT(".tmp.") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true) ||
        !FFileHelper::SaveStringToFile(Text, *Temporary, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
        !IFileManager::Get().Move(*File, *Temporary, true, false, false, false))
    {
        IFileManager::Get().Delete(*Temporary);
        Error = TEXT("Cannot publish saved selection");
        return false;
    }
    Error.Reset();
    return true;
}

bool P4PreviewExportSelection(const FP4ModDescriptor& Mod, const TArray<FP4ExportRoot>& Roots,
    const FP4ExportGameInventory& Inventory, const TMap<FName, FString>& Claims, FP4ExportSelectionPreview& Out,
    FString& Error, FP4CleanOriginalCache* CleanOriginalCache)
{
    if (!IsInGameThread())
    {
        Error = TEXT("Selection inspection requires the editor thread");
        return false;
    }
    FP4ModNames Names;
    if (!P4ModDerivedNames(Mod, Names, Error) || !P4ValidateExportRoots(Roots, Error))
        return false;
    if (!Inventory.IsValid())
    {
        Error = TEXT("Read the actual game package inventory before inspecting selection");
        return false;
    }
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    auto AssetsForPackage = [&](const FName PackageName, TArray<FAssetData>& OutAssets)
    {
        Registry.GetAssetsByPackageName(PackageName, OutAssets);
        if (!OutAssets.Num())
        {
            FString Filename;
            if (FPackageName::DoesPackageExist(PackageName.ToString(), nullptr, &Filename))
            {
                Registry.ScanFilesSynchronous({Filename}, false);
                Registry.GetAssetsByPackageName(PackageName, OutAssets);
            }
        }
    };
    TSet<FName> Explicit, Seen;
    TArray<FName> Pending;
    TMap<FName, FName> UsedBy; // The first package that brought each dependency in.
    TMap<FName, FString> SelectingRoots;
    for (const FP4ExportRoot& Root : Roots)
    {
        TArray<FAssetData> Assets;
        if (Root.Kind == EP4ExportRootKind::Folder)
        {
            Registry.ScanPathsSynchronous({Root.Path}, false);
            Registry.GetAssetsByPath(FName(*Root.Path), Assets, true);
        }
        else
            AssetsForPackage(FName(*Root.Path), Assets);
        if (!Assets.Num())
        {
            Error = Root.Path + TEXT(" holds no project assets.");
            return false;
        }
        for (const FAssetData& Asset : Assets)
        {
            Explicit.Add(Asset.PackageName);
            Pending.AddUnique(Asset.PackageName);
            if (!SelectingRoots.Contains(Asset.PackageName))
            {
                SelectingRoots.Add(Asset.PackageName, Root.Path);
            }
        }
    }
    FP4ExportSelectionPreview Result;
    FScopedSlowTask SelectionTask(
        FMath::Max<float>(1.f, float(Pending.Num())), FText::FromString(TEXT("Checking mod assets...")));
    double LastProgressAt = 0.0;
    for (int32 Index = 0; Index < Pending.Num(); ++Index)
    {
        if (Pending.Num() > 100000)
        {
            Error = TEXT("Selected dependency closure exceeds 100000 packages");
            return false;
        }
        const FName Identity = Pending[Index];
        SelectionTask.TotalAmountOfWork = FMath::Max<float>(1.f, float(Pending.Num()));
        const double Now = FPlatformTime::Seconds();
        const bool UpdateProgress = Index == 0 || Now - LastProgressAt >= 0.05;
        if (UpdateProgress)
        {
            LastProgressAt = Now;
            if (!P4ContinueExport(Error))
                return false;
        }
        SelectionTask.EnterProgressFrame(1.f,
            UpdateProgress
                ? FText::FromString(FString::Printf(TEXT("Checking mod assets (%d / %d): %s"), Index + 1,
                      Pending.Num(), *FPackageName::GetShortName(Identity.ToString())))
                : FText::GetEmpty());
        if (Seen.Contains(Identity))
            continue;
        Seen.Add(Identity);
        const FString Name = Identity.ToString();
        if (!P4IsContentPackage(Name))
            continue;
        FP4ExportSelectionRow Row;
        Row.Package = Name;
        Row.Explicit = Explicit.Contains(Identity);
        Row.SelectingRoot = SelectingRoots.FindRef(Identity);
        TArray<FAssetData> Assets;
        AssetsForPackage(Identity, Assets);
        const bool Game = Inventory.Contains(Identity);
        auto Refuse = [&](const FString& Why)
        {
            Row.Disposition = EP4ExportDisposition::Refused;
            Row.Reason = Why;
            Result.Refused.Add(Name + TEXT(" cannot be shipped. ") + Why);
        };
        // Several mods of one project can ship the same asset, from any folder: each ships its own copy.
        if (Row.Reason.IsEmpty() && !Assets.Num())
        {
            if (Game && !Row.Explicit)
            {
                Row.Disposition = EP4ExportDisposition::UnchangedGame;
                Row.Reason = TEXT("This is a game asset, so it is not cooked.");
            }
            else if (const FName* User = UsedBy.Find(Identity))
                Refuse(FString::Printf(
                    TEXT(
                        "There is no asset at this path, but %s still uses it. Open %s and replace what it uses, or put the missing asset back."),
                    *User->ToString(), *FPackageName::GetShortName(*User)));
            else
                Refuse(TEXT("There is no asset at this path."));
        }
        bool Original = false, AllUnchanged = true, Level = false, Table = false, Changed = false, Replacement = false,
             NotCompared = false;
        FString IncompleteLevelOrTable, NotShipped;
        for (const FAssetData& Asset : Assets)
        {
            Row.AssetClass = Asset.AssetClass.ToString();
            Level |= Asset.AssetClass == FName(TEXT("World"));
            Table |= Asset.AssetClass == FName(TEXT("DataTable"));
            UObject* Object = Asset.GetAsset();
            if (!IsValid(Object))
            {
                if (Row.Reason.IsEmpty())
                    Refuse(TEXT("Project asset could not be loaded"));
                continue;
            }
            const FP4OriginalStatus Status = P4QueryOriginalAsset(Object);
            TOptional<FP4OriginalDiagnostic> Compared;
            if (Status.IsOriginal())
            {
                UPackage* Pkg = Object->GetOutermost();
                const bool CacheEligible = CleanOriginalCache && Pkg && !Pkg->IsDirty() && !Level && !Table &&
                    !Status.Record.ComparisonDigest.IsEmpty();
                if (CacheEligible)
                {
                    if (const FP4CleanOriginalCacheEntry* Cached = CleanOriginalCache->Find(Pkg->GetFName()))
                    {
                        if (Cached->Object.Get() == Object && Cached->PackageGuid == Pkg->GetGuid() &&
                            Cached->ComparisonSchema == Status.Record.ComparisonSchema &&
                            Cached->ComparisonDigest == Status.Record.ComparisonDigest &&
                            Cached->Diagnostic.Comparison == EP4OriginalComparison::Equal)
                        {
                            Compared = Cached->Diagnostic;
                        }
                    }
                }
                if (!Compared.IsSet())
                {
                    Compared = P4DiagnoseOriginalAsset(Object);
                    if (CacheEligible && !Pkg->IsDirty() && Compared->Comparison == EP4OriginalComparison::Equal)
                    {
                        FP4CleanOriginalCacheEntry Entry;
                        Entry.Object = Object;
                        Entry.PackageGuid = Pkg->GetGuid();
                        Entry.ComparisonSchema = Status.Record.ComparisonSchema;
                        Entry.ComparisonDigest = Status.Record.ComparisonDigest;
                        Entry.Diagnostic = Compared.GetValue();
                        CleanOriginalCache->Add(Pkg->GetFName(), MoveTemp(Entry));
                    }
                }
            }
            const FP4OriginalDiagnostic* ComparedPtr = Compared.IsSet() ? &Compared.GetValue() : nullptr;
            // An edited game asset that is the same as its import again (after an undo) is unchanged.
            const bool WholeReplacement = P4GameReplacementShips(Object, ComparedPtr);
            if (WholeReplacement && CleanOriginalCache)
                CleanOriginalCache->Remove(Object->GetOutermost()->GetFName());
            Replacement |= WholeReplacement;
            if (P4IsVerifiedStandIn(Object))
            {
                if (Row.Reason.IsEmpty())
                    Refuse(TEXT("Blueprint stand-in cannot ship"));
            }
            if (Status.IsOriginal())
            {
                Original = true;
                if (Status.Record.ReferenceOnly && (Row.AssetClass == TEXT("World") || Row.AssetClass == TEXT("DataTable")))
                {
                    const auto Policy = P4Kadan::GetAssetPolicy(Object);
                    if (Policy.ReferenceOnly)
                        IncompleteLevelOrTable = Policy.Reason;
                }
                if (WholeReplacement)
                {
                    AllUnchanged = false;
                    Changed = true;
                }
                else
                {
                    const EP4OriginalComparison Cmp = Compared->Comparison;
                    const bool Equal = Cmp == EP4OriginalComparison::Equal;
                    // Any non-level game asset whose live content comparison already matches its import
                    // baseline is unchanged even if the editor left its package dirty (e.g. an undone edit,
                    // Lightmass/shader cache, Cascade preview, or asset-editor bookkeeping).
                    const bool Dirty = Object->GetOutermost()->IsDirty() && !(Equal && !Level);
                    AllUnchanged &= !Dirty && Equal;
                    Changed |= Dirty || Cmp == EP4OriginalComparison::Different;
                    NotCompared |= Cmp == EP4OriginalComparison::NotCompared;
                    if (P4Kadan::IsRecoveredGameMaterialInstance(Object) &&
                        (Cmp == EP4OriginalComparison::NotCompared || Cmp == EP4OriginalComparison::Unreadable) &&
                        Row.Reason.IsEmpty())
                    {
                        Refuse(TEXT(
                            "This game material instance's import baseline cannot be compared. Reimport it before exporting."));
                    }
                    if (!Replacement && (Dirty || !Equal) && NotShipped.IsEmpty())
                        NotShipped = EditRefusal(Object);
                }
            }
            if ((Status.State == EP4OriginalState::NeedsMigration || Status.State == EP4OriginalState::Unreadable ||
                    Status.State == EP4OriginalState::UnsupportedRecord) &&
                Row.Reason.IsEmpty())
                Refuse(
                    Status.Error.IsEmpty() ? TEXT("Original provenance requires repair or migration") : Status.Error);
        }
        if (Row.Reason.IsEmpty())
        {
            if (Replacement)
            {
                // The creator's file in place of the game's asset, cooked at the game's path (K9).
                Row.Disposition = EP4ExportDisposition::CreatorPackage;
                Row.Reason = TEXT("This replacement is cooked whole into the mod at the game's path.");
                Result.CookCandidates.Add(Name);
            }
            else if (Game || Original)
            {
                if (Original && AllUnchanged)
                {
                    Row.Disposition = EP4ExportDisposition::UnchangedGame;
                    Row.Reason = TEXT("This game asset is unchanged, so it is not cooked.");
                    if (Game && Level && Row.Explicit)
                        Result.UnchangedLevelCandidates.Add(Name);
                }
                else if (Original && Game && !Row.Explicit && !Changed && NotCompared && !Level && !Table)
                {
                    // A dependency without a comparison baseline uses the game's package at runtime.
                    Row.Disposition = EP4ExportDisposition::UnchangedGame;
                    Row.Reason = TEXT("This is a game asset your content uses, so it is not cooked.");
                }
                else if (!IncompleteLevelOrTable.IsEmpty())
                {
                    if (Row.Explicit || Changed)
                        Refuse(IncompleteLevelOrTable);
                    else
                    {
                        Row.Disposition = EP4ExportDisposition::UnchangedGame;
                        Row.Reason = IncompleteLevelOrTable;
                    }
                }
                else if (Level && Original)
                {
                    Row.Disposition = EP4ExportDisposition::GameEdit;
                    Row.Reason = TEXT(
                        "Your changes to this game level are exported, as a list of changes or whole, as you choose below. The game's own level stays in the game.");
                    Result.GameEditCandidates.Add(Name);
                }
                else if (Table && Original)
                {
                    Row.Disposition = EP4ExportDisposition::GameEdit;
                    Row.Reason = TEXT("Your table changes are written in the mod's manifest.");
                    Result.TableEditCandidates.Add(Name);
                }
                else
                {
                    Row.Disposition = EP4ExportDisposition::NeedsReplacementProof;
                    Row.Reason = Changed
                        ? (NotShipped.IsEmpty() ? FString(TEXT("Kadan cannot export these edits at the game's path."))
                                                : NotShipped)
                        : (Row.AssetClass == TEXT("Texture2D") || Row.AssetClass == TEXT("StaticMesh"))
                        ? TEXT(
                              "Game data cannot be cooked. To ship your own in its place, right-click it and choose Replace with my own file.")
                        : TEXT("Game data cannot be cooked. Import your own source file to ship this asset.");
                    Result.Refused.Add(Name + TEXT(" cannot be shipped. ") + Row.Reason);
                }
            }
            else
            {
                Row.Disposition = EP4ExportDisposition::CreatorPackage;
                Row.Reason = Row.AssetClass == TEXT("SoundWave")
                    ? TEXT("This is your source sound, and it becomes part of the mod's sound bank.")
                    : TEXT("This is your own content, and it is cooked into the mod.");
                Result.CookCandidates.Add(Name);
                // A level of the creator's own brings the form that declares it (New area, New cave or Dandori
                // stage): the form tells the game how to open the level, and export reads the forms from the
                // selection. Without this a level selected by itself looked ready and then could not be exported.
                if (Level)
                    for (const FString& Form : P4FormsOfLevel(Name, Names.PackageRoot))
                    {
                        const FName FormName(*Form);
                        if (Seen.Contains(FormName))
                            continue;
                        Pending.AddUnique(FormName);
                        if (!UsedBy.Contains(FormName))
                            UsedBy.Add(FormName, Identity);
                        if (!SelectingRoots.Contains(FormName))
                            SelectingRoots.Add(FormName, SelectingRoots.FindRef(Identity));
                    }
            }
        }
        Result.Rows.Add(MoveTemp(Row));
        // Omitted originals use their game's dependency closure at runtime, so that graph is not cooked.
        // An edited game level is never cooked either. What its added actors use is read from the
        // mod's own level when the export makes it.
        if (Result.Rows.Last().Disposition == EP4ExportDisposition::UnchangedGame ||
            Result.Rows.Last().Disposition == EP4ExportDisposition::GameEdit)
            continue;
        TArray<FName> Dependencies;
        Registry.GetDependencies(Identity, Dependencies, UE::AssetRegistry::EDependencyCategory::Package);
        for (FName Dependency : Dependencies)
            if (!Seen.Contains(Dependency))
            {
                Pending.AddUnique(Dependency);
                if (!UsedBy.Contains(Dependency))
                {
                    UsedBy.Add(Dependency, Identity);
                }
                if (!SelectingRoots.Contains(Dependency))
                {
                    SelectingRoots.Add(Dependency, SelectingRoots.FindRef(Identity));
                }
            }
    }
    Result.Rows.Sort(
        [](const FP4ExportSelectionRow& A, const FP4ExportSelectionRow& B) { return A.Package < B.Package; });
    Result.CookCandidates.Sort();
    Result.GameEditCandidates.Sort();
    Result.TableEditCandidates.Sort();
    Result.UnchangedLevelCandidates.Sort();
    Result.Refused.Sort();
    Out = MoveTemp(Result);
    Error.Reset();
    return true;
}

bool P4ValidateUnchangedMapSelection(
    const FP4ModDescriptor& Mod, const FP4ExportSelectionPreview& Preview, UWorld* OpenMap, FString& Error)
{
    if (!IsInGameThread() || !IsValid(OpenMap) || !OpenMap->PersistentLevel ||
        !P4QueryOriginalAsset(OpenMap).IsOriginal())
    {
        Error = TEXT("Open the selected levels' original persistent map before exporting.");
        return false;
    }
    if (Preview.Refused.Num() || !Preview.UnchangedLevelCandidates.Num() || Preview.CookCandidates.Num() ||
        Preview.GameEditCandidates.Num() || Preview.TableEditCandidates.Num())
    {
        Error = TEXT("Select unchanged original map levels, your own content or supported game edits.");
        return false;
    }
    FP4ModNames Names;
    if (!P4ModDerivedNames(Mod, Names, Error))
        return false;
    TSharedPtr<FJsonObject> GraphReply;
    const TSharedPtr<FJsonObject>* Graph = nullptr;
    bool Ok = false;
    if (!P4ParseJson(
            UP4AuthoringTools::NativeWorldStreamingGraph(OpenMap, Names.PackageRoot + TEXT("/ExportValidation")),
            GraphReply) ||
        !GraphReply->TryGetBoolField(TEXT("valid"), Ok) || !Ok || !GraphReply->TryGetObjectField(TEXT("graph"), Graph))
    {
        Error = TEXT("Original map streaming graph could not be inspected.");
        return false;
    }
    for (const FString& Package : Preview.UnchangedLevelCandidates)
    {
        if (!(*Graph)->HasField(Package))
        {
            Error = Package + TEXT(" is outside the selected original map.");
            return false;
        }
        const FP4ExportSelectionRow* Row = Preview.Rows.FindByPredicate(
            [&](const FP4ExportSelectionRow& Candidate) { return Candidate.Package == Package; });
        if (!Row || !Row->Explicit || Row->Disposition != EP4ExportDisposition::UnchangedGame ||
            Row->AssetClass != TEXT("World"))
        {
            Error = Package + TEXT(" is not a selected unchanged original level.");
            return false;
        }
        UWorld* World = LoadObject<UWorld>(nullptr, *P4ObjectPathOf(Package));
        if (!World || !P4QueryOriginalAsset(World).IsOriginal())
        {
            Error = Package + TEXT(" has no original level provenance.");
            return false;
        }
        const FP4LevelChangesResult Changes = P4AnalyzeOriginalLevelChanges(World);
        if (!Changes.IsValid() || !Changes.Unchanged)
        {
            Error = Package + TEXT(" is no longer unchanged. ") + P4LevelChangesErrorText(Changes);
            return false;
        }
    }
    Error.Reset();
    return true;
}
