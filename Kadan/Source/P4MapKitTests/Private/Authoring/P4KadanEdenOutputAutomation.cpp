#include "P4KadanEdenOutput.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FKadanEdenOutput, "P4MapKit.Kadan.EdenOutput",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FKadanEdenOutput::RunTest(const FString&)
{
    const FString Parent = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Kadan/EdenOutputTests"));
    const FString Root = Parent / FGuid::NewGuid().ToString(EGuidFormats::Digits);
    if (!TestTrue(TEXT("The filesystem fixture stays inside its owned directory"), FPaths::IsUnderDirectory(Root, Parent)))
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*Root, false, true);
    };
    TestTrue(TEXT("Missing profiles do not produce an output suggestion"), P4KadanFindEdenOutput(Root).IsEmpty());
    TestFalse(TEXT("Discovery never creates a missing profile"), IFileManager::Get().DirectoryExists(*Root));
    TestTrue(TEXT("An absent user directory does not search the process working directory"),
        P4KadanFindEdenOutput(FString()).IsEmpty());
    const FString Default = Root / TEXT("eden/load/0100B7C00933A000");
    TestTrue(TEXT("The default title fixture is created"), IFileManager::Get().MakeDirectory(*Default, true));
    TestEqual(TEXT("The suggestion is the title directory, without adding a mod identity"),
        P4KadanFindEdenOutput(Root), Default);
    const FString CustomLoad = Root / TEXT("custom-load");
    const FString CustomTitle = CustomLoad / TEXT("0100B7C00933A000");
    TestTrue(TEXT("The configured title fixture is created"), IFileManager::Get().MakeDirectory(*CustomTitle, true));
    const FString Config = Root / TEXT("eden/config/qt-config.ini");
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Config), true);
    TestTrue(TEXT("An actual Qt-style configured load directory is written"),
        FFileHelper::SaveStringToFile(TEXT("[Paths]\nload_directory=\"") + CustomLoad + TEXT("\"\nload_directory\\default=false\n"),
            *Config, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
    TestEqual(TEXT("An existing absolute configured load directory takes precedence"),
        P4KadanFindEdenOutput(Root), CustomTitle);
    TestTrue(TEXT("A relative portable path is retained as configuration without assuming its executable directory"),
        FFileHelper::SaveStringToFile(TEXT("[Paths]\nload_directory=user/load\n"), *Config,
            FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
    TestEqual(TEXT("An unresolved relative path falls back to the existing standard profile"),
        P4KadanFindEdenOutput(Root), Default);
    const FString LichiiDir = Root / TEXT("lichii/load/0100B7C00933A000");
    const FString RyujinxDir = Root / TEXT("Ryujinx/mods/contents/0100B7C00933A000");
    TestTrue(TEXT("Lichii fixture created"), IFileManager::Get().MakeDirectory(*LichiiDir, true));
    TestTrue(TEXT("Ryujinx fixture created"), IFileManager::Get().MakeDirectory(*RyujinxDir, true));
    const TArray<FP4KadanEmulatorOutput> Emulators = P4KadanFindEmulatorOutputs(Root);
    TestEqual(TEXT("Detects Lichii, Eden, and Ryujinx"), Emulators.Num(), 3);
    if (Emulators.Num() == 3)
    {
        TestEqual(TEXT("First detected emulator is Lichii"), Emulators[0].Name, FString(TEXT("Lichii")));
        TestEqual(TEXT("Lichii path matches"), Emulators[0].Directory, LichiiDir);
        TestEqual(TEXT("Second detected emulator is Eden"), Emulators[1].Name, FString(TEXT("Eden")));
        TestEqual(TEXT("Eden path matches"), Emulators[1].Directory, Default);
        TestEqual(TEXT("Third detected emulator is Ryujinx"), Emulators[2].Name, FString(TEXT("Ryujinx")));
        TestEqual(TEXT("Ryujinx path matches"), Emulators[2].Directory, RyujinxDir);
    }
    return !HasAnyErrors();
}
#endif
