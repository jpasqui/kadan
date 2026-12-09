// Surfaces the open level's UP4DandoriStage, UP4NewCave, or UP4NewArea settings directly inside
// UE4's native World Settings panel (IDetailCustomization on MyWorldSettings).
#include "P4WorldSettingsDetails.h"
#include "P4DandoriStage.h"
#include "P4NewArea.h"
#include "P4NewCave.h"
#include "AssetRegistryModule.h"
#include "ContentBrowserModule.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Editor.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "Framework/Notifications/NotificationManager.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "IContentBrowserSingleton.h"
#include "IDetailCustomization.h"
#include "IDetailGroup.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
const FName MyWorldSettingsClassName(TEXT("MyWorldSettings"));
bool bRegistered = false;

void Notify(const FString& Text, bool bFailed)
{
    if (Text.IsEmpty())
        return;
    FNotificationInfo Info(FText::FromString(Text));
    Info.ExpireDuration = bFailed ? 6.0f : 3.0f;
    Info.bUseLargeFont = false;
    if (const TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
        Item->SetCompletionState(bFailed ? SNotificationItem::CS_Fail : SNotificationItem::CS_Success);
}

bool MatchesWorldPackage(const TSoftObjectPtr<UWorld>& SoftLevel, const FString& TargetPackage)
{
    const FSoftObjectPath Path = SoftLevel.ToSoftObjectPath();
    if (Path.IsNull())
        return false;
    if (Path.GetLongPackageName().Equals(TargetPackage, ESearchCase::IgnoreCase))
        return true;
    // Also match when the user opened one of the persistent level's streaming sublevels directly.
    if (const UWorld* Loaded = SoftLevel.Get())
        for (const ULevelStreaming* Streaming : Loaded->GetStreamingLevels())
            if (Streaming && Streaming->GetWorldAssetPackageName().Equals(TargetPackage, ESearchCase::IgnoreCase))
                return true;
    return false;
}

bool FormMatchesWorld(const UObject* Form, const FString& WorldPackage)
{
    if (!IsValid(Form) || Form->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
        return false;
    if (const UP4DandoriStage* Stage = Cast<UP4DandoriStage>(Form))
        return MatchesWorldPackage(Stage->Level, WorldPackage);
    if (const UP4NewArea* Area = Cast<UP4NewArea>(Form))
        return MatchesWorldPackage(Area->Level, WorldPackage);
    if (const UP4NewCave* Cave = Cast<UP4NewCave>(Form))
    {
        for (const TSoftObjectPtr<UWorld>& Floor : Cave->Floors)
            if (MatchesWorldPackage(Floor, WorldPackage))
                return true;
    }
    return false;
}

bool SaveFormAsset(UObject* Asset, FString& Error)
{
    if (!IsValid(Asset))
    {
        Error = TEXT("Asset is no longer valid.");
        return false;
    }
    UPackage* Package = Asset->GetOutermost();
    FString Filename;
    if (!Package ||
        !FPackageName::TryConvertLongPackageNameToFilename(
            Package->GetName(), Filename, FPackageName::GetAssetPackageExtension()))
    {
        Error = TEXT("Could not resolve file path for asset.");
        return false;
    }
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Filename), true);
    if (!UPackage::SavePackage(
            Package, Asset, RF_Public | RF_Standalone, *Filename, GError, nullptr, false, true, SAVE_NoError))
    {
        Error = TEXT("Failed to save ") + Package->GetName() + TEXT(".");
        return false;
    }
    return true;
}

class FP4WorldSettingsDetails final : public IDetailCustomization
{
public:
    void CustomizeDetails(IDetailLayoutBuilder& Builder) override
    {
        TArray<TWeakObjectPtr<UObject>> Selected;
        Builder.GetObjectsBeingCustomized(Selected);
        AWorldSettings* WS = Selected.Num() == 1 ? Cast<AWorldSettings>(Selected[0].Get()) : nullptr;
        if (!IsValid(WS) || WS->IsTemplate())
            return;
        UWorld* World = WS->GetWorld();
        if (!IsValid(World))
            return;

        UObject* Form = P4FindLevelSettingsForm(World);
        if (!IsValid(Form))
            return;

        const FString CategoryTitle = Form->IsA<UP4DandoriStage>() ? TEXT("Pikmin 4 Stage")
            : Form->IsA<UP4NewCave>()                              ? TEXT("Pikmin 4 Cave")
                                                                   : TEXT("Pikmin 4 Area");

        IDetailCategoryBuilder& Category = Builder.EditCategory(
            FName(*CategoryTitle), FText::FromString(CategoryTitle), ECategoryPriority::Important);

        const TWeakObjectPtr<UObject> WeakForm(Form);
        Category.AddCustomRow(FText::FromString(CategoryTitle + TEXT(" Backing Asset")))
            .NameContent()
            [
                SNew(STextBlock)
                .Font(IDetailLayoutBuilder::GetDetailFont())
                .Text(FText::FromString(TEXT("Settings Asset")))
            ]
            .ValueContent()
            .MinDesiredWidth(180.f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                [
                    SNew(STextBlock)
                    .Font(IDetailLayoutBuilder::GetDetailFont())
                    .Text(FText::FromString(Form->GetName()))
                    .ToolTipText(FText::FromString(Form->GetOutermost()->GetName()))
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
                    [
                        SNew(SButton)
                        .Text(FText::FromString(TEXT("Save")))
                        .ToolTipText(FText::FromString(TEXT("Save changes to this level settings asset.")))
                        .OnClicked_Lambda([WeakForm]() -> FReply
                        {
                            FString Error;
                            if (SaveFormAsset(WeakForm.Get(), Error))
                                Notify(TEXT("Saved ") + WeakForm->GetName() + TEXT("."), false);
                            else
                                Notify(Error, true);
                            return FReply::Handled();
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton)
                        .Text(FText::FromString(TEXT("Browse")))
                        .ToolTipText(FText::FromString(TEXT("Locate and open this settings asset in the Content Browser.")))
                        .OnClicked_Lambda([WeakForm]() -> FReply
                        {
                            UObject* Asset = WeakForm.Get();
                            if (!IsValid(Asset) || !GEditor)
                                return FReply::Handled();
                            FContentBrowserModule& CB =
                                FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
                            TArray<UObject*> Assets{Asset};
                            CB.Get().SyncBrowserToAssets(Assets);
                            if (UAssetEditorSubsystem* Sub = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
                                Sub->OpenEditorForAsset(Asset);
                            return FReply::Handled();
                        })
                    ]
                ]
            ];

        // Embed every editable property of the backing Stage/Cave/Area DataAsset directly in World Settings.
        TArray<UObject*> External{Form};
        FString LastSection;
        for (TFieldIterator<FProperty> It(Form->GetClass()); It; ++It)
        {
            FProperty* Prop = *It;
            if (!Prop->HasAnyPropertyFlags(CPF_Edit) || Prop->HasAnyPropertyFlags(CPF_Transient))
                continue;
            const FString Section = Prop->GetMetaData(TEXT("Category"));
            if (!Section.IsEmpty() && Section != LastSection && Section != TEXT("Stage") && Section != TEXT("Cave") &&
                Section != TEXT("Area"))
            {
                LastSection = Section;
                Category.AddCustomRow(FText::FromString(Section))
                    .WholeRowContent()
                    [
                        SNew(STextBlock)
                        .Font(IDetailLayoutBuilder::GetDetailFontBold())
                        .Text(FText::FromString(Section))
                    ];
            }
            Category.AddExternalObjectProperty(External, Prop->GetFName());
        }
    }
};
} // namespace

UObject* P4FindLevelSettingsForm(const UWorld* World)
{
    if (!IsInGameThread() || !IsValid(World))
        return nullptr;
    const FString WorldPackage = World->GetOutermost()->GetName();
    if (!WorldPackage.StartsWith(TEXT("/Game/"), ESearchCase::IgnoreCase) ||
        WorldPackage.StartsWith(TEXT("/Game/Carrot4/"), ESearchCase::IgnoreCase))
        return nullptr;

    // 1. Check already-loaded forms first (fast path, also covers unsaved in-memory test worlds).
    for (TObjectIterator<UP4DandoriStage> It; It; ++It)
        if (FormMatchesWorld(*It, WorldPackage))
            return *It;
    for (TObjectIterator<UP4NewArea> It; It; ++It)
        if (FormMatchesWorld(*It, WorldPackage))
            return *It;
    for (TObjectIterator<UP4NewCave> It; It; ++It)
        if (FormMatchesWorld(*It, WorldPackage))
            return *It;

    // 2. Scan AssetRegistry for saved forms matching this level.
    if (FModuleManager::Get().IsModuleLoaded(TEXT("AssetRegistry")))
    {
        IAssetRegistry& Registry = FModuleManager::GetModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
        const UClass* Classes[] = {
            UP4DandoriStage::StaticClass(), UP4NewArea::StaticClass(), UP4NewCave::StaticClass()};
        for (const UClass* Class : Classes)
        {
            TArray<FAssetData> Assets;
            Registry.GetAssetsByClass(Class->GetFName(), Assets, true);
            for (const FAssetData& Data : Assets)
            {
                if (UObject* Loaded = Data.GetAsset())
                    if (FormMatchesWorld(Loaded, WorldPackage))
                        return Loaded;
            }
        }
    }
    return nullptr;
}

void P4RegisterWorldSettingsDetails()
{
    if (bRegistered || !FModuleManager::Get().IsModuleLoaded(TEXT("PropertyEditor")))
        return;
    FPropertyEditorModule& PropertyEditor =
        FModuleManager::GetModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
    PropertyEditor.RegisterCustomClassLayout(MyWorldSettingsClassName,
        FOnGetDetailCustomizationInstance::CreateLambda([] { return MakeShared<FP4WorldSettingsDetails>(); }));
    bRegistered = true;
}

void P4UnregisterWorldSettingsDetails()
{
    if (!bRegistered || !FModuleManager::Get().IsModuleLoaded(TEXT("PropertyEditor")))
        return;
    FPropertyEditorModule& PropertyEditor =
        FModuleManager::GetModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
    PropertyEditor.UnregisterCustomClassLayout(MyWorldSettingsClassName);
    bRegistered = false;
}
