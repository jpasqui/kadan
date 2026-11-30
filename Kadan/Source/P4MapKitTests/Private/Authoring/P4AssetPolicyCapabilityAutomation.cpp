#include "P4KadanAssetPolicy.h"
#include "P4KadanReadOnly.h"
#include "P4OriginalRecord.h"
#include "P4ExportDriver.h"
#include "P4GameReplacement.h"
#include "P4TextureContent.h"
#include "Curves/CurveFloat.h"
#include "Engine/DataTable.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS && defined(P4_MAPKIT_TESTS) && P4_MAPKIT_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4AssetPolicyCapabilityReasonsTest, "P4MapKit.Kadan.CapabilityPolicyReasons",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4AssetPolicyCapabilityReasonsTest::RunTest(const FString&)
{
    const FString Root = TEXT("/Game/__P4CapabilityPolicy_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    FP4ModDescriptor Mod;
    Mod.Id = TEXT("capability.audit");
    Mod.Name = TEXT("Capability audit");
    Mod.Version = TEXT("1.0.0");
    const auto MarkOriginal = [&](UObject* Asset, bool ReferenceOnly)
    {
        FP4OriginalRecord Record;
        Record.Package = Asset->GetOutermost()->GetName();
        Record.Class = Asset->GetClass()->GetPathName();
        Record.Kind = TEXT("policy-fixture");
        Record.SourceDigestKind = TEXT("fixture");
        Record.ComparisonSchema = TEXT("fixture");
        Record.SourceDigest = FString::ChrN(64, TEXT('a'));
        Record.ComparisonDigest = FString::ChrN(64, TEXT('b'));
        Record.ReferenceOnly = ReferenceOnly;
        Record.ReadOnly = true; // Legacy import metadata alone does not determine editability.
        FString Error;
        const bool Marked = P4MarkOriginalAsset(Asset, Record, Error);
        return TestTrue(*FString::Printf(TEXT("Policy fixture provenance is readable: %s"), *Error), Marked);
    };
    TStrongObjectPtr<UPackage> Package(CreatePackage(*(Root / TEXT("Curve"))));
    TStrongObjectPtr<UCurveFloat> Curve(NewObject<UCurveFloat>(
        Package.Get(), TEXT("Curve"), RF_Public | RF_Standalone | RF_Transactional));
    ON_SCOPE_EXIT
    {
        MarkOriginal(Curve.Get(), false);
        Curve->ClearFlags(RF_Public | RF_Standalone);
        Package->SetDirtyFlag(false);
    };
    TestTrue(TEXT("Creator content keeps its ordinary editor"), P4Kadan::GetAssetPolicy(Curve.Get()).AllowEdit);
    for (bool ReferenceOnly : {false, true})
    {
        if (!MarkOriginal(Curve.Get(), ReferenceOnly))
            return false;
        TArray<uint8> Before;
        {
            FObjectWriter Writer(Curve.Get(), Before, false, false, false);
        }
        TMap<FProperty*, EPropertyFlags> Flags;
        for (TFieldIterator<FProperty> It(Curve->GetClass()); It; ++It)
            Flags.Add(*It, It->GetPropertyFlags());
        const bool Dirty = Package->IsDirty();
        const uint32 PackageFlags = Package->GetPackageFlags();
        const auto Policy = P4Kadan::GetAssetPolicy(Curve.Get());
        TestTrue(
            TEXT("Recovered original provenance is distinguished from stand-ins"), Policy.Original && !Policy.StandIn);
        TestEqual(TEXT("Reference-only status comes from its actual record"), Policy.ReferenceOnly, ReferenceOnly);
        TestTrue(TEXT("Complete and incomplete originals can both be edited"), Policy.AllowEdit);
        TestFalse(TEXT("A recovered original is not described as unrecovered"),
            Policy.Reason.Contains(TEXT("not recovered")));
        const FP4ExportAvailability Export = P4ExportAssetAvailability(Curve.Get(), Mod);
        TestFalse(TEXT("The exporter independently refuses the original curve"), Export.IsAvailable());
        if (ReferenceOnly)
            TestEqual(TEXT("Export refuses the incomplete original for the policy's reason"), Export.Reason,
                Policy.Reason);
        TArray<uint8> After;
        {
            FObjectWriter Writer(Curve.Get(), After, false, false, false);
        }
        TestTrue(TEXT("Capability readback changes no native asset values"), Before == After);
        TestEqual(TEXT("Capability readback preserves dirty state"), Package->IsDirty(), Dirty);
        TestEqual(TEXT("Capability readback preserves package flags"), Package->GetPackageFlags(), PackageFlags);
        for (const auto& Field : Flags)
            TestTrue(TEXT("Original engine property flags remain exact"), Field.Key->GetPropertyFlags() == Field.Value);
        TestFalse(TEXT("No original package has an editor lock"), P4Kadan::IsLockedPackage(Package.Get()));
        const float PreviousValue = Curve->GetFloatValue(0.f);
        FCoreUObjectDelegates::ObjectsModifiedThisFrame.Reset();
        Curve->Modify();
        Curve->FloatCurve.UpdateOrAddKey(0.f, PreviousValue + 1.f);
        P4Kadan::FlushReadOnlyGuards();
        TestEqual(TEXT("Script edits survive on complete and incomplete assets"), Curve->GetFloatValue(0.f),
            PreviousValue + 1.f);
    }
    TStrongObjectPtr<UPackage> WorldPackage(CreatePackage(*(Root / TEXT("World"))));
    TStrongObjectPtr<UWorld> World(NewObject<UWorld>(WorldPackage.Get(), TEXT("World"), RF_Transient));
    TStrongObjectPtr<UPackage> TablePackage(CreatePackage(*(Root / TEXT("Table"))));
    TStrongObjectPtr<UDataTable> Table(NewObject<UDataTable>(TablePackage.Get(), TEXT("Table"), RF_Transient));
    if (!MarkOriginal(World.Get(), false) || !MarkOriginal(Table.Get(), false))
        return false;
    TestTrue(TEXT("Original map overlay editing stays admitted"), P4Kadan::GetAssetPolicy(World.Get()).AllowEdit);
    TestTrue(TEXT("Supported original table editing stays admitted"), P4Kadan::GetAssetPolicy(Table.Get()).AllowEdit);
    TestTrue(TEXT("Map edits keep their dedicated export route"),
        P4ExportAssetAvailability(World.Get(), Mod).Route == EP4ExportAssetRoute::OriginalLevelChanges);
    TestTrue(TEXT("Table edits keep their dedicated export route"),
        P4ExportAssetAvailability(Table.Get(), Mod).Route == EP4ExportAssetRoute::OriginalTableFields);
    return !HasAnyErrors();
}

// One of the game's textures the editor holds whole (a texture-state-v1 record). It is not a game replacement until it is
// edited; edited so that it differs from its import, it ships whole at its game path. (Undo is RecoveredSkeletonSocketExport's:
// a texture's pixels written back through LockMip get a new source ID, which an undo does not.)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4EditedHeldGameTextureTest, "P4MapKit.Kadan.EditedHeldGameTextureShips",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4EditedHeldGameTextureTest::RunTest(const FString&)
{
    const FString Name = TEXT("KadanHeldTexture_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString GamePath = TEXT("/Game/Carrot4/") + Name;
    UPackage* Package = CreatePackage(*GamePath);
    TStrongObjectPtr<UTexture2D> Texture(
        NewObject<UTexture2D>(Package, FName(*Name), RF_Public | RF_Standalone | RF_Transactional));
    ON_SCOPE_EXIT
    {
        Texture->ClearFlags(RF_Public | RF_Standalone);
        Texture->MarkPendingKill();
        Package->SetDirtyFlag(false);
    };
    TArray<uint8> Pixels;
    Pixels.Init(0x80, 4 * 4 * 4);
    Texture->Source.Init(4, 4, 1, 1, TSF_BGRA8, Pixels.GetData());
    FP4OriginalRecord Record;
    Record.Package = GamePath;
    Record.Class = Texture->GetClass()->GetPathName();
    Record.Kind = TEXT("texture");
    Record.ReadOnly = true; // Older imports recorded this even for complete assets.
    Record.SourceDigest = FString::ChrN(64, TEXT('a'));
    Record.SourceDigestKind = TEXT("texture-source-v1");
    Record.ComparisonSchema = TEXT("texture-state-v1");
    FString Problem;
    // Marked once to give it its game origin, then with the baseline of the texture as marked.
    if (!TestTrue(TEXT("The fixture has original provenance"), P4MarkOriginalAsset(Texture.Get(), Record, Problem)))
    {
        AddError(Problem);
        return false;
    }
    Record.ComparisonDigest = P4TextureState(Texture.Get());
    if (!TestFalse(TEXT("The unedited texture can be compared"), Record.ComparisonDigest.IsEmpty()) ||
        !TestTrue(TEXT("The fixture has its baseline"), P4MarkOriginalAsset(Texture.Get(), Record, Problem)))
    {
        AddError(Problem);
        return false;
    }
    Package->SetDirtyFlag(false);

    const P4Kadan::FAssetPolicy Policy = P4Kadan::GetAssetPolicy(Texture.Get());
    TestTrue(TEXT("The game texture can be edited"), Policy.AllowEdit);
    TestFalse(TEXT("The editor holds all of it"), Policy.ReferenceOnly);
    TestTrue(TEXT("Its record says the editor holds it whole"), P4Kadan::HoldsWholeGameAsset(Record));
    TestTrue(TEXT("Export has a route for it"), P4Kadan::HasWholeGameAssetRoute(Texture.Get()));
    TestTrue(TEXT("The unedited texture equals its import"),
        P4DiagnoseOriginalAsset(Texture.Get()).Comparison == EP4OriginalComparison::Equal);
    TestFalse(TEXT("An unedited game texture is not a game replacement"), P4IsGameReplacement(Texture.Get()));
    TestFalse(TEXT("An unedited game texture does not ship"), P4GameReplacementShips(Texture.Get()));
    FP4ModDescriptor Mod;
    Mod.Id = TEXT("test.held.texture");
    Mod.Name = TEXT("Held texture");
    Mod.Version = TEXT("1.0.0");
    TestFalse(TEXT("Export leaves the unedited game texture to the game"),
        P4ExportAssetAvailability(Texture.Get(), Mod).IsAvailable());

    // An edit as the editor makes it: the modify notification records it (once per object a frame, and this test runs
    // within one frame), then a pixel changes.
    FCoreUObjectDelegates::ObjectsModifiedThisFrame.Reset();
    Texture->Modify();
    uint8* Mip = Texture->Source.LockMip(0);
    if (!TestNotNull(TEXT("The texture's pixels can be changed"), Mip))
        return false;
    Mip[0] ^= 0x3F;
    Texture->Source.UnlockMip(0);
    TestTrue(TEXT("The edited texture differs from its import"),
        P4DiagnoseOriginalAsset(Texture.Get()).Comparison == EP4OriginalComparison::Different);
    FP4GameReplacement Replacement;
    TestTrue(TEXT("The edited game texture ships"), P4GameReplacementShips(Texture.Get(), &Replacement));
    TestEqual(TEXT("It ships whole as an edited game asset"), Replacement.Kind, FString(TEXT("edited-game-asset")));
    TestEqual(TEXT("It ships at its game path"), Replacement.Package, GamePath);
    const FP4ExportAvailability Edited = P4ExportAssetAvailability(Texture.Get(), Mod);
    TestTrue(TEXT("Export cooks the edited game texture: ") + Edited.Reason,
        Edited.Route == EP4ExportAssetRoute::CreatorTexture);
    TestTrue(TEXT("Export says it is cooked whole at its game path"),
        Edited.Reason.Contains(TEXT("edited game asset is cooked whole at its game path")));

    return !HasAnyErrors();
}
#endif
