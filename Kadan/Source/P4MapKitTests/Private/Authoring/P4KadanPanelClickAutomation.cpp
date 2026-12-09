// The cut-down Kadan panel driven with real clicks and keys: New mod and its window, Edit, Add selected, What
// ships filling by itself, and Export mod becoming available. P4_KADAN_LOOK_ASSET is the asset Add selected adds
// (a package of the project); P4_KADAN_LOOK_EXPORT is where Export to points. Saves Saved/KadanPanelClick/mods.png.
#include "P4KadanEditor.h"
#include "P4ExportDriverTestShared.h"
#include "P4KadanLastMod.h"
#include "P4LevelContent.h"
#include "P4OriginalRecord.h"
#include "P4RecoveredParticleSystem.h"
#include "AssetRegistryModule.h"
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
TSharedPtr<SWidget> FindIn(const TSharedRef<SWidget>& Root, TFunctionRef<bool(const TSharedRef<SWidget>&)> Match)
{
    if (Match(Root))
        return Root;
    FChildren* Children = Root->GetChildren();
    for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
        if (const TSharedPtr<SWidget> Found = FindIn(Children->GetChildAt(Index), Match))
            return Found;
    return nullptr;
}

FString TextOf(const TSharedRef<SWidget>& Widget)
{
    if (Widget->GetType() == FName(TEXT("STextBlock")))
        return StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString();
    return FString();
}

// The button whose own text is Caption, in Root.
TSharedPtr<SWidget> ButtonIn(const TSharedRef<SWidget>& Root, const FString& Caption)
{
    return FindIn(Root,
        [&](const TSharedRef<SWidget>& Widget)
        {
            return Widget->GetType() == FName(TEXT("SButton")) &&
                FindIn(Widget, [&](const TSharedRef<SWidget>& Inner) { return TextOf(Inner) == Caption; }).IsValid();
        });
}

TSharedPtr<SWidget> Tagged(const TSharedRef<SWidget>& Root, const TCHAR* Tag)
{
    return FindIn(Root, [&](const TSharedRef<SWidget>& Widget) { return Widget->GetTag() == FName(Tag); });
}

bool Click(const TSharedPtr<SWidget>& Widget)
{
    if (!Widget || !Widget->IsEnabled() || Widget->GetCachedGeometry().GetLocalSize().X < 1)
        return false;
    const auto Window = FSlateApplication::Get().FindWidgetWindow(Widget.ToSharedRef());
    if (!Window || !Window->GetNativeWindow())
        return false;
    const FGeometry& Geometry = Widget->GetCachedGeometry();
    const FVector2D Point = Geometry.LocalToAbsolute(Geometry.GetLocalSize() * 0.5f);
    TSet<FKey> Down, Up;
    Down.Add(EKeys::LeftMouseButton);
    auto& Slate = FSlateApplication::Get();
    const FVector2D Previous = Slate.GetCursorPos();
    Slate.SetCursorPos(Point);
    Slate.ProcessMouseMoveEvent(FPointerEvent(0, Point, Previous, Up, EKeys::Invalid, 0, FModifierKeysState()), false);
    Slate.ProcessMouseButtonDownEvent(
        Window->GetNativeWindow(), FPointerEvent(0, Point, Point, Down, EKeys::LeftMouseButton, 0, FModifierKeysState()));
    Slate.ProcessMouseButtonUpEvent(FPointerEvent(0, Point, Point, Up, EKeys::LeftMouseButton, 0, FModifierKeysState()));
    return true;
}

// Clicks the field and types Value in place of what it holds.
bool Type(const TSharedPtr<SWidget>& Field, const FString& Value)
{
    if (!Click(Field))
        return false;
    auto& Slate = FSlateApplication::Get();
    const FModifierKeysState Control(false, false, true, false, false, false, false, false, false);
    const FKeyEvent SelectAll(EKeys::A, Control, 0, false, 0, 0);
    Slate.ProcessKeyDownEvent(SelectAll);
    Slate.ProcessKeyUpEvent(SelectAll);
    const FKeyEvent Backspace(EKeys::BackSpace, FModifierKeysState(), 0, false, 8, 0);
    Slate.ProcessKeyDownEvent(Backspace);
    Slate.ProcessKeyCharEvent(FCharacterEvent(TCHAR(8), FModifierKeysState(), 0, false));
    Slate.ProcessKeyUpEvent(Backspace);
    for (const TCHAR Character : Value)
        Slate.ProcessKeyCharEvent(FCharacterEvent(Character, FModifierKeysState(), 0, false));
    return true;
}

TSharedPtr<SWindow> WindowIn(const TSharedRef<SWindow>& Window, const FString& Title)
{
    if (Window->GetTitle().ToString() == Title)
        return Window;
    for (const TSharedRef<SWindow>& Child : Window->GetChildWindows())
        if (const TSharedPtr<SWindow> Found = WindowIn(Child, Title))
            return Found;
    return nullptr;
}

TSharedPtr<SWindow> WindowTitled(const FString& Title)
{
    TArray<TSharedRef<SWindow>> Windows;
    FSlateApplication::Get().GetAllVisibleWindowsOrdered(Windows);
    for (const TSharedRef<SWindow>& Window : Windows)
        if (const TSharedPtr<SWindow> Found = WindowIn(Window, Title))
            return Found;
    return nullptr;
}

class FKadanPanelClick : public IAutomationLatentCommand
{
  public:
    FKadanPanelClick(FAutomationTestBase* InTest, FString InName, FString InAsset, FString InFolder)
        : Test(InTest), Name(MoveTemp(InName)), Asset(MoveTemp(InAsset)), Folder(MoveTemp(InFolder))
    {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() < NextAt)
            return false;
        NextAt = FPlatformTime::Seconds() + 0.5;
        if (FPlatformTime::Seconds() - StepStarted > 60)
            return Fail(TEXT("Step ") + FString::FromInt(Step) + TEXT(" did not finish within a minute. ") + Last);
        const TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(FName(TEXT("KadanMods"))));
        const TSharedPtr<SWidget> Panel = Tab ? TSharedPtr<SWidget>(Tab->GetContent()) : TSharedPtr<SWidget>();
        if (Step > 0 && !Panel)
            return false;
        switch (Step)
        {
        case 0:
            P4KadanShowPanel(1);
            return Next();
        case 1: // New mod opens its window
            return Panel && Click(ButtonIn(Panel.ToSharedRef(), TEXT("New mod"))) ? Next() : false;
        case 2:
        {
            const auto Window = WindowTitled(TEXT("New mod"));
            if (!Window)
            {
                Last = TEXT("no window titled New mod among ") + FString::FromInt(FSlateApplication::Get().GetInteractiveTopLevelWindows().Num()) + TEXT(" windows");
                return false;
            }
            const auto Field = Tagged(Window.ToSharedRef(), TEXT("KadanField.Name"));
            Last = !Field ? TEXT("the window has no Name field")
                : FString::Printf(TEXT("Name field %.0fx%.0f, enabled %d"), Field->GetCachedGeometry().GetLocalSize().X,
                      Field->GetCachedGeometry().GetLocalSize().Y, Field->IsEnabled() ? 1 : 0);
            return Type(Field, Name) ? Next() : false;
        }
        case 3: // The name suggests an ID, then Save closes the window
        {
            const auto Window = WindowTitled(TEXT("New mod"));
            if (!Window)
                return Fail(TEXT("The New mod window closed before Save."));
            const auto Id = StaticCastSharedPtr<SEditableTextBox>(Tagged(Window.ToSharedRef(), TEXT("KadanField.ID")));
            if (!Id || Id->GetText().IsEmpty())
                return Fail(TEXT("The name did not suggest an ID."));
            SuggestedId = Id->GetText().ToString();
            return Click(ButtonIn(Window.ToSharedRef(), TEXT("Save"))) ? Next() : false;
        }
        case 4:
            if (WindowTitled(TEXT("New mod")))
                return false;
            return Panel && FindIn(Panel.ToSharedRef(), [&](const TSharedRef<SWidget>& W) { return TextOf(W) == Name + TEXT("  1.0.0"); })
                ? Next()
                : false;
        case 5: // Edit changes the version
            return Click(ButtonIn(Panel.ToSharedRef(), TEXT("Edit"))) ? Next() : false;
        case 6:
        {
            const auto Window = WindowTitled(TEXT("Edit mod"));
            if (!Window)
                return false;
            const auto Id = Tagged(Window.ToSharedRef(), TEXT("KadanModIdLock"));
            if (!Id || Id->IsEnabled())
                return Fail(TEXT("A saved mod's ID can be changed in Edit."));
            return Type(Tagged(Window.ToSharedRef(), TEXT("KadanField.Version")), TEXT("1.0.1")) ? Next() : false;
        }
        case 7:
        {
            const auto Window = WindowTitled(TEXT("Edit mod"));
            return Window && Click(ButtonIn(Window.ToSharedRef(), TEXT("Save"))) ? Next() : false;
        }
        case 8:
            if (WindowTitled(TEXT("Edit mod")))
                return false;
            if (!FindIn(Panel.ToSharedRef(), [&](const TSharedRef<SWidget>& W) { return TextOf(W) == Name + TEXT("  1.0.1"); }))
                return false;
            if (Asset.IsEmpty())
                return Finish();
            {
                TArray<FAssetData> Found;
                FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get().GetAssetsByPackageName(FName(*Asset), Found);
                if (!Found.Num())
                    return Fail(TEXT("The asset to add is not in the project: ") + Asset);
                FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().SyncBrowserToAssets(Found);
            }
            return Next();
        case 9: // Add selected puts the Content Browser's selection in the mod
            return Click(ButtonIn(Panel.ToSharedRef(), TEXT("Add selected"))) ? Next() : false;
        case 10:
            return FindIn(Panel.ToSharedRef(),
                       [&](const TSharedRef<SWidget>& W) { return TextOf(W) == FPackageName::GetShortName(Asset); })
                ? Next()
                : false;
        case 11: // What ships fills by itself
        {
            const auto Summary = Tagged(Panel.ToSharedRef(), TEXT("KadanExportReview"));
            const FString Text = Summary ? TextOf(Summary.ToSharedRef()) : FString();
            if (Text.IsEmpty() || Text.StartsWith(TEXT("Checking")) || Text.StartsWith(TEXT("Add content")))
                return false;
            Test->AddInfo(TEXT("What ships: ") + Text);
            return Next();
        }
        case 12:
        {
            const auto Export = Tagged(Panel.ToSharedRef(), TEXT("KadanExport"));
            if (!Export || !Export->IsEnabled())
                return Fail(TEXT("Export mod is not available for a mod with content and a folder to export to."));
            return Finish();
        }
        }
        return true;
    }

  private:
    bool Next()
    {
        ++Step;
        StepStarted = FPlatformTime::Seconds();
        return false;
    }

    bool Fail(const FString& Why)
    {
        Picture();
        Test->AddError(Why);
        return true;
    }

    bool Finish()
    {
        Picture();
        Test->AddInfo(TEXT("Suggested ID: ") + SuggestedId);
        return true;
    }

    void Picture()
    {
        const TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(FName(TEXT("KadanMods"))));
        TArray<FColor> Pixels;
        FIntVector Size;
        if (Tab && FSlateApplication::Get().TakeScreenshot(Tab->GetContent(), Pixels, Size) && Size.X > 100 && Size.Y > 100)
        {
            TArray<uint8> PNG;
            FImageUtils::CompressImageArray(Size.X, Size.Y, Pixels, PNG);
            FFileHelper::SaveArrayToFile(PNG, *(Folder / TEXT("mods.png")));
        }
    }

    FAutomationTestBase* Test;
    FString Name, Asset, Folder, SuggestedId, Last;
    int32 Step = 0;
    double NextAt = 0, StepStarted = FPlatformTime::Seconds();
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4KadanPanelClickTest, "P4MapKit.Kadan.PanelClick",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FP4KadanPanelClickTest::RunTest(const FString&)
{
    if (!FSlateApplication::IsInitialized() || IsRunningCommandlet())
    {
        AddWarning(TEXT("PanelClick needs the editor's window."));
        return true;
    }
    const FString Export = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_KADAN_LOOK_EXPORT"));
    GConfig->SetString(TEXT("Kadan"), TEXT("ExportFolder"),
        *(Export.IsEmpty() ? FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("KadanPanelClickExport")) : Export),
        GEditorPerProjectIni);
    GConfig->Flush(false, GEditorPerProjectIni);
    P4RegisterKadanEditor();
    for (const TCHAR* Id : {TEXT("KadanImport"), TEXT("KadanMods")})
        if (const TSharedPtr<SDockTab> Restored = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(FName(Id))))
            Restored->RequestCloseTab();
    const FString Folder = FPaths::ProjectSavedDir() / TEXT("KadanPanelClick");
    IFileManager::Get().MakeDirectory(*Folder, true);
    const FString Name = TEXT("Click ") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(6);
    ADD_LATENT_AUTOMATION_COMMAND(FKadanPanelClick(this, Name, FPlatformMisc::GetEnvironmentVariable(TEXT("P4_KADAN_LOOK_ASSET")), Folder));
    return true;
}

namespace
{
class FKadanPanelReviewNoLoopCommand final : public IAutomationLatentCommand
{
  public:
    FKadanPanelReviewNoLoopCommand(FAutomationTestBase* InTest, UPackage* InPkg, UParticleSystem* InSystem,
        FString InModFile, FString InSelectionFile, FString InPreviousModId)
        : Test(InTest), Pkg(InPkg), System(InSystem), ModFile(MoveTemp(InModFile)),
          SelectionFile(MoveTemp(InSelectionFile)), PreviousModId(MoveTemp(InPreviousModId))
    {
        PreSaveHandle = UPackage::PreSavePackageEvent.AddLambda(
            [this](UPackage* Saving)
            {
                if (Saving != Pkg.Get())
                    return;
                ++CookCount;
                // Simulate UE4 firing OnObjectModified synchronously during a review's diagnostic cook.
                if (UObject* Obj = System.Get())
                    FCoreUObjectDelegates::BroadcastOnObjectModified(Obj);
            });
    }

    virtual ~FKadanPanelReviewNoLoopCommand() override
    {
        Cleanup();
    }

    virtual bool Update() override
    {
        const double Now = FPlatformTime::Seconds();
        if (Now - StartedAt > 30.0)
        {
            Test->AddError(FString::Printf(
                TEXT("PanelReviewNoLoop timed out (CookCount=%d, Settled=%d)."), CookCount, Settled ? 1 : 0));
            Cleanup();
            return true;
        }
        const TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(FName(TEXT("KadanMods"))));
        if (!Tab)
            return false;
        const TSharedPtr<SWidget> Summary = Tagged(Tab->GetContent(), TEXT("KadanExportReview"));
        const FString Text = Summary ? TextOf(Summary.ToSharedRef()) : FString();
        if (!Settled)
        {
            if (Text.IsEmpty() || Text.StartsWith(TEXT("Checking")))
                return false;
            Settled = true;
            SettledAt = Now;
            Test->TestEqual(TEXT("Initial review ran exactly one diagnostic cook"), CookCount, 1);
            return false;
        }
        if (Text.StartsWith(TEXT("Checking")))
        {
            Test->AddError(FString::Printf(
                TEXT("Review re-entered Checking loop after settling (CookCount=%d)."), CookCount));
            Cleanup();
            return true;
        }
        // Wait past the 1.5s review debounce to verify OnObjectModified during review did not re-queue it.
        if (Now - SettledAt < 2.2)
            return false;
        Test->TestEqual(TEXT("Review did not loop after OnObjectModified fired during cook"), CookCount, 1);
        Cleanup();
        return true;
    }

  private:
    void Cleanup()
    {
        if (Cleaned)
            return;
        Cleaned = true;
        if (PreSaveHandle.IsValid())
        {
            UPackage::PreSavePackageEvent.Remove(PreSaveHandle);
            PreSaveHandle.Reset();
        }
        if (const TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(FName(TEXT("KadanMods")))))
            Tab->RequestCloseTab();
        if (UParticleSystem* Obj = System.Get())
        {
            FAssetRegistryModule::AssetDeleted(Obj);
            Obj->ClearFlags(RF_Public | RF_Standalone);
            Obj->Rename(nullptr, GetTransientPackage(),
                REN_DontCreateRedirectors | REN_NonTransactional | REN_ForceNoResetLoaders);
            Obj->MarkPendingKill();
        }
        if (!ModFile.IsEmpty())
            IFileManager::Get().Delete(*ModFile, false, true, true);
        if (!SelectionFile.IsEmpty())
            IFileManager::Get().Delete(*SelectionFile, false, true, true);
        P4KadanRememberModId(GEditorPerProjectIni, PreviousModId);
    }

    FAutomationTestBase* Test;
    TWeakObjectPtr<UPackage> Pkg;
    TWeakObjectPtr<UParticleSystem> System;
    FString ModFile, SelectionFile, PreviousModId;
    FDelegateHandle PreSaveHandle;
    int32 CookCount = 0;
    bool Settled = false, Cleaned = false;
    double StartedAt = FPlatformTime::Seconds(), SettledAt = 0.0;
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4KadanPanelReviewNoLoopTest, "P4MapKit.Kadan.PanelReviewNoLoop",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FP4KadanPanelReviewNoLoopTest::RunTest(const FString&)
{
    if (!FSlateApplication::IsInitialized() || IsRunningCommandlet())
    {
        AddWarning(TEXT("PanelReviewNoLoop needs Slate."));
        return true;
    }
    FP4ExportModRequest Req;
    FP4ModNames Names;
    const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
    if (!P4ExportDriverTest::Request(*this, TEXT("panel.review.noloop.") + Suffix.ToLower(),
            TEXT("Panel Review No Loop ") + Suffix, Req, Names))
        return false;

    const FString ParticlePkgName = TEXT("/Game/Carrot4/Effects/P4Test_PanelNoLoop_") + Suffix;
    UPackage* ParticlePkg = CreatePackage(*ParticlePkgName);
    auto* System = NewObject<UParticleSystem>(
        ParticlePkg, P4RecoveredParticleSystemClass(), *FPackageName::GetShortName(ParticlePkgName),
        RF_Public | RF_Standalone);
    if (!TestNotNull(TEXT("Particle system created"), System))
        return false;
    auto* Emitter = NewObject<UParticleSpriteEmitter>(System, TEXT("ParticleSpriteEmitter_0"));
    auto* Lod = NewObject<UParticleLODLevel>(Emitter, TEXT("ParticleLODLevel_0"));
    auto* Required = NewObject<UParticleModuleRequired>(System, TEXT("ParticleModuleRequired_0"));
    auto* Spawn = NewObject<UParticleModuleSpawn>(System, TEXT("ParticleModuleSpawn_0"));
    Lod->Level = 0;
    Lod->bEnabled = true;
    Lod->RequiredModule = Required;
    Lod->SpawnModule = Spawn;
    Required->RandomImageTime = 1.0f;
    Emitter->LODLevels.Add(Lod);
    System->Emitters.Add(Emitter);
    System->LODDistances.Add(0.0f);
    System->UpdateAllModuleLists();
    System->SetupLODValidity();
    System->BuildEmitters();
    System->SetupSoloing();
    FAssetRegistryModule::AssetCreated(System);

    FString Error;
    FP4OriginalRecord Record;
    Record.Version = 2;
    Record.Package = ParticlePkgName;
    Record.Class = P4RecoveredParticleSystemClass()->GetPathName();
    Record.Kind = TEXT("object");
    Record.SourceDigest = TEXT("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    Record.SourceDigestKind = TEXT("header-body-sha256-v1");
    Record.ComparisonSchema = TEXT("object-lines-v1");
    Record.Fidelity = TEXT("complete");
    Record.ComparisonDigest = P4OriginalObjectAssetState(System);
    if (!TestTrue(TEXT("Computed comparison digest"), !Record.ComparisonDigest.IsEmpty()) ||
        !TestTrue(TEXT("Marked original record: ") + Error, P4MarkOriginalAsset(System, Record, Error)))
        return false;
    ParticlePkg->SetDirtyFlag(false);

    if (!TestTrue(TEXT("Wrote mod descriptor: ") + Error,
            P4WriteModDescriptor(FPaths::ProjectDir(), Req.Mod, nullptr, Error)) ||
        !TestTrue(TEXT("Wrote export roots: ") + Error,
            P4WriteExportRoots(FPaths::ProjectDir(), Req.Mod, {{EP4ExportRootKind::Package, ParticlePkgName}}, Error)))
        return false;

    const FString PreviousModId = P4KadanLastModId(GEditorPerProjectIni);
    GConfig->SetString(TEXT("Kadan"), TEXT("GamePaks"), *Req.GamePaksDirectory, GEditorPerProjectIni);
    GConfig->SetString(TEXT("Kadan"), TEXT("Retoc"), *Req.Tools.Retoc, GEditorPerProjectIni);
    GConfig->SetString(TEXT("Kadan"), TEXT("Repak"), *Req.Tools.Repak, GEditorPerProjectIni);
    GConfig->SetString(TEXT("Kadan"), TEXT("ExportFolder"), *Req.OutputDirectory, GEditorPerProjectIni);
    P4KadanRememberModId(GEditorPerProjectIni, Req.Mod.Id);
    GConfig->Flush(false, GEditorPerProjectIni);

    P4RegisterKadanEditor();
    if (const TSharedPtr<SDockTab> Restored = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(FName(TEXT("KadanMods")))))
        Restored->RequestCloseTab();

    const FString ModFile = FPaths::Combine(FPaths::ProjectDir(), TEXT("Config/KadanMods"), Req.Mod.Id + TEXT(".json"));
    const FString SelectionFile =
        FPaths::Combine(FPaths::ProjectDir(), TEXT("Config/KadanSelections"), Req.Mod.Id + TEXT(".json"));
    ADD_LATENT_AUTOMATION_COMMAND(
        FKadanPanelReviewNoLoopCommand(this, ParticlePkg, System, ModFile, SelectionFile, PreviousModId));
    P4KadanShowPanel(1);
    return true;
}
#endif
