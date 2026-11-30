#include "P4KadanAssetPolicy.h"
#include "P4KadanEditor.h"
#include "P4KadanReadOnly.h"
#include "P4OriginalRecord.h"
#include "Editor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFilemanager.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PackageTools.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

// Kadan locks no game asset, not even one it holds only for reference: export refuses that one instead. Such an
// asset's package has no lock, its file stays writable on disk, and a save of it is not refused: Unreal's save and the
// editor's own save write its file, and Kadan says nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4KadanGameAssetFileTest, "P4MapKit.Kadan.GameAssetFileStaysWritable",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4KadanGameAssetFileTest::RunTest(const FString&)
{
    if (!GEditor)
    {
        AddWarning(TEXT("P4MapKit test not run. It saves packages through the editor, and there is no editor."));
        return true;
    }
    P4RegisterKadanEditor();
    IPlatformFile& Disk = FPlatformFileManager::Get().GetPlatformFile();
    const FString Root = TEXT("/Game/__KadanGameAssetFile_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString PackageName = Root + TEXT("/Reference");
    const FString File = FPaths::ConvertRelativePathToFull(
        FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension()));
    TStrongObjectPtr<UMaterial> Asset;
    ON_SCOPE_EXIT
    {
        // Only this run's package, under a folder named for this run, is removed.
        if (UMaterial* Held = Asset.Get())
        {
            UPackage* Package = Held->GetOutermost();
            Package->GetMetaData()->RemoveValue(Held, TEXT("P4OriginalRecord"));
            P4Kadan::TrackAssetSource(Held);
            Package->SetDirtyFlag(false);
            Asset.Reset();
            UPackageTools::UnloadPackages({Package});
        }
        if (IFileManager::Get().FileExists(*File) && !IFileManager::Get().Delete(*File, false, true, true))
            AddWarning(TEXT("Could not remove this run's package file ") + File);
    };

    UPackage* Package = CreatePackage(*PackageName);
    Asset.Reset(NewObject<UMaterial>(Package, TEXT("Reference"), RF_Public | RF_Standalone | RF_Transactional));
    const bool Written = UPackage::SavePackage(Package, Asset.Get(), RF_Public | RF_Standalone, *File, GWarn, nullptr,
        false, true, SAVE_NoError);
    if (!TestTrue(TEXT("The package is written before it is the game's: ") + PackageName,
            Written && IFileManager::Get().FileExists(*File)))
        return false;

    FP4OriginalRecord Record;
    Record.Package = PackageName;
    Record.Class = Asset->GetClass()->GetPathName();
    Record.Kind = TEXT("test-game-asset");
    // The editor cannot hold all of this game asset's data.
    Record.ReferenceOnly = true;
    Record.SourceDigest = FString::ChrN(64, TEXT('a'));
    Record.ComparisonDigest = FString::ChrN(64, TEXT('b'));
    Record.SourceDigestKind = TEXT("fixture");
    Record.ComparisonSchema = TEXT("fixture");
    FString Why;
    if (!TestTrue(TEXT("The reference-only game asset is marked: ") + Why,
            P4MarkOriginalAsset(Asset.Get(), Record, Why)))
        return false;
    const P4Kadan::FAssetPolicy Policy = P4Kadan::GetAssetPolicy(Asset.Get());
    TestTrue(TEXT("The reference-only game asset can be edited"), Policy.AllowEdit);
    TestTrue(TEXT("It is still held only in part, which export refuses"), Policy.ReferenceOnly);
    TestFalse(TEXT("Its package has no lock"), P4Kadan::IsLockedPackage(Package));
    TestFalse(TEXT("Its file is writable"), Disk.IsReadOnly(*File));

    P4Kadan::TakeReadOnlyMessages();
    Package->SetDirtyFlag(true);
    // A plugin or a script that calls Unreal's save, and the editor's own save.
    TestTrue(TEXT("Unreal's save of the game reference writes it"),
        UPackage::SavePackage(Package, Asset.Get(), RF_Public | RF_Standalone, *File, GWarn, nullptr, false, true,
            SAVE_NoError));
    Package->SetDirtyFlag(true);
    TestTrue(TEXT("The editor's save of the game reference writes it"),
        GEditor->SavePackage(Package, Asset.Get(), RF_Public | RF_Standalone, *File, GWarn, nullptr, false, false,
            SAVE_NoError));
    const TArray<FString> Told = P4Kadan::TakeReadOnlyMessages();
    TestFalse(TEXT("Kadan does not refuse the save: ") + FString::Join(Told, TEXT(" / ")),
        Told.ContainsByPredicate([](const FString& Message) { return Message.Contains(TEXT("did not save")); }));
    TestTrue(TEXT("The saved file is there"), IFileManager::Get().FileExists(*File));
    TestFalse(TEXT("The file is still writable after the save"), Disk.IsReadOnly(*File));
    TestFalse(TEXT("The package still has no lock after the save"), P4Kadan::IsLockedPackage(Package));
    Package->SetDirtyFlag(false);
    return !HasAnyErrors();
}
