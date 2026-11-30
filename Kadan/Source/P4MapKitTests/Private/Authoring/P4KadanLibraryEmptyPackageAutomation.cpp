#if P4_MAPKIT_TESTS
#include "P4KadanLibrary.h"
#include "P4KadanImport.h"
#include "Curves/CurveFloat.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

// The library takes a game package the project has for done. Unreal leaves an empty package in memory when something
// asks for an object whose package is not there, as New level does to learn what it has to import. The library must
// not take that for the asset, or the import that follows brings nothing. An unsaved asset in memory still counts.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4KadanLibraryEmptyPackageTest, "P4MapKit.Kadan.LibraryEmptyPackage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4KadanLibraryEmptyPackageTest::RunTest(const FString&)
{
    // Tests run without the library unless they ask for it, and this one's is a folder of its own that stays empty.
    const TCHAR* const Use = TEXT("P4_KADAN_LIBRARY");
    const TCHAR* const Where = TEXT("P4_KADAN_LIBRARY_FOLDER");
    const FString UseWas = FPlatformMisc::GetEnvironmentVariable(Use);
    const FString WhereWas = FPlatformMisc::GetEnvironmentVariable(Where);
    FPlatformMisc::SetEnvironmentVar(Use, TEXT("1"));
    FPlatformMisc::SetEnvironmentVar(Where,
        *FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("P4LibraryEmptyPackage")));
    ON_SCOPE_EXIT
    {
        FPlatformMisc::SetEnvironmentVar(Use, *UseWas);
        FPlatformMisc::SetEnvironmentVar(Where, *WhereWas);
    };

    const FString Package = TEXT("/Game/P4LibraryEmptyPackage_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Leaf = FPackageName::GetShortName(Package);
    TestNull(TEXT("The project has no such asset"),
        LoadObject<UObject>(nullptr, *(Package + TEXT(".") + Leaf), nullptr, LOAD_NoWarn | LOAD_Quiet));
    UPackage* Left = FindPackage(nullptr, *Package);
    if (!TestNotNull(TEXT("Asking for it left an empty package in memory"), Left))
        return false;
    {
        FP4KadanLibrary Library{FP4KadanImportSettings()};
        if (!TestTrue(TEXT("The library is on for this test"), Library.Enabled()))
            return false;
        TestFalse(TEXT("An empty package in memory is not an asset the project has"), Library.Seed(Package));
    }
    UObject* Asset = NewObject<UCurveFloat>(Left, *Leaf, RF_Public | RF_Standalone);
    {
        FP4KadanLibrary Library{FP4KadanImportSettings()};
        TestTrue(TEXT("An unsaved asset in memory is one the project has"), Library.Seed(Package));
    }
    Asset->ClearFlags(RF_Public | RF_Standalone);
    Asset->MarkPendingKill();
    Left->SetDirtyFlag(false);
    return !HasAnyErrors();
}
#endif
