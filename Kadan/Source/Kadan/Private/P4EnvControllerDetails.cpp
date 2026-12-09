// Native Details panel UI for Pikmin 4 environment editing:
//   - IDetailCustomization on EnvController (Day/Night scene status, Make Editable Copy, Open, Preview Night toggle)
//   - IDetailCustomization on EnvParamScene (Make Editable Copy / Copy Remaining Stock Sections)
#include "P4EnvControllerDetails.h"
#include "P4EnvParamTools.h"
#include "P4KadanEditor.h"
#include "P4NativeConstructionPreview.h"
#include "P4OriginalRecord.h"
#include "ContentBrowserModule.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Framework/Notifications/NotificationManager.h"
#include "GameFramework/Actor.h"
#include "IContentBrowserSingleton.h"
#include "IDetailCustomization.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
const FName EnvControllerClassName(TEXT("EnvController"));
const FName EnvParamSceneClassName(TEXT("EnvParamScene"));
bool bRegistered = false;

void Notify(const FString& Text, bool bFailed)
{
    if (Text.IsEmpty())
        return;
    FNotificationInfo Info(FText::FromString(Text));
    Info.ExpireDuration = bFailed ? 7.0f : 3.5f;
    Info.bUseLargeFont = false;
    if (const TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
        Item->SetCompletionState(bFailed ? SNotificationItem::CS_Fail : SNotificationItem::CS_Success);
}

bool IsStockAsset(const UObject* Asset)
{
    if (!IsValid(Asset))
        return false;
    const FString Package = Asset->GetOutermost()->GetName();
    return Package.StartsWith(TEXT("/Game/Carrot4/"), ESearchCase::IgnoreCase) ||
        P4QueryOriginalAsset(const_cast<UObject*>(Asset)).IsOriginal();
}

UObject* GetSceneSlot(AActor* Controller, bool bNight)
{
    if (!IsValid(Controller))
        return nullptr;
    const TCHAR* Name = bNight ? TEXT("EnvParamSceneNight") : TEXT("EnvParamSceneDay");
    const FObjectPropertyBase* Prop = FindFProperty<FObjectPropertyBase>(Controller->GetClass(), Name);
    return Prop ? Prop->GetObjectPropertyValue_InContainer(Controller) : nullptr;
}

void OpenAssetInEditor(UObject* Asset)
{
    if (!IsValid(Asset) || !GEditor)
        return;
    if (UAssetEditorSubsystem* Sub = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
        Sub->OpenEditorForAsset(Asset);
    FContentBrowserModule& CB = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
    TArray<UObject*> AssetsToSync{Asset};
    CB.Get().SyncBrowserToAssets(AssetsToSync);
}

FText SceneStatusText(UObject* Scene)
{
    if (!IsValid(Scene))
        return FText::FromString(TEXT("None"));
    const FString Name = Scene->GetName();
    if (IsStockAsset(Scene))
        return FText::FromString(Name + TEXT(" (stock, read-only)"));
    const int32 StockChildren = P4CountStockEnvParamSections(Scene);
    if (StockChildren > 0)
        return FText::FromString(FString::Printf(TEXT("%s (custom, %d stock section%s)"), *Name, StockChildren,
            StockChildren == 1 ? TEXT("") : TEXT("s")));
    return FText::FromString(Name + TEXT(" (editable custom copy)"));
}

class FP4EnvControllerDetails final : public IDetailCustomization
{
public:
    void CustomizeDetails(IDetailLayoutBuilder& Builder) override
    {
        TArray<TWeakObjectPtr<UObject>> Selected;
        Builder.GetObjectsBeingCustomized(Selected);
        AActor* Controller = Selected.Num() == 1 ? Cast<AActor>(Selected[0].Get()) : nullptr;
        if (!IsValid(Controller) || Controller->IsTemplate())
            return;

        IDetailCategoryBuilder& Category = Builder.EditCategory(
            TEXT("Pikmin 4 Environment"), FText::FromString(TEXT("Pikmin 4 Environment")), ECategoryPriority::Important);

        const TWeakObjectPtr<AActor> WeakController(Controller);
        const auto AddSceneRow = [&](bool bNight)
        {
            const FString Label = bNight ? TEXT("Night Scene") : TEXT("Day Scene");
            struct FSceneStatusCache
            {
                TWeakObjectPtr<UObject> LastScene;
                double LastTime = -10.0;
                FText CachedText;
            };
            TSharedRef<FSceneStatusCache> Cache = MakeShared<FSceneStatusCache>();
            Category.AddCustomRow(FText::FromString(Label + TEXT(" EnvParamScene editable copy")))
                .NameContent()
                [
                    SNew(STextBlock)
                    .Font(IDetailLayoutBuilder::GetDetailFont())
                    .Text(FText::FromString(Label))
                ]
                .ValueContent()
                .MinDesiredWidth(280.f)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                    [
                        SNew(STextBlock)
                        .Font(IDetailLayoutBuilder::GetDetailFont())
                        .AutoWrapText(true)
                        .Text_Lambda([WeakController, bNight, Cache]()
                        {
                            UObject* Scene = GetSceneSlot(WeakController.Get(), bNight);
                            const double Now = FPlatformTime::Seconds();
                            if (Cache->LastScene.Get() != Scene || (Now - Cache->LastTime) >= 1.0)
                            {
                                Cache->LastScene = Scene;
                                Cache->LastTime = Now;
                                Cache->CachedText = SceneStatusText(Scene);
                            }
                            return Cache->CachedText;
                        })
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
                        [
                            SNew(SButton)
                            .Text_Lambda([WeakController, bNight]()
                            {
                                UObject* Scene = GetSceneSlot(WeakController.Get(), bNight);
                                if (!Scene)
                                    return FText::FromString(bNight ? TEXT("Create Night") : TEXT("Create"));
                                if (!IsStockAsset(Scene))
                                    return FText::FromString(TEXT("Duplicate"));
                                return FText::FromString(TEXT("Make Copy"));
                            })
                            .ToolTipText(FText::FromString(bNight
                                ? TEXT("Clone the Night environment scene and its child EnvParam DataAssets into an editable copy and assign it here.")
                                : TEXT("Clone the Day environment scene and its child EnvParam DataAssets into an editable copy and assign it here.")))
                            .OnClicked_Lambda([WeakController, bNight]() -> FReply
                            {
                                AActor* Actor = WeakController.Get();
                                if (!IsValid(Actor))
                                    return FReply::Handled();
                                UObject* NewScene = nullptr;
                                TArray<UObject*> Created;
                                FString Error;
                                if (!P4MakeControllerEnvironmentEditable(Actor, bNight, FString(), NewScene, Created, Error))
                                {
                                    Notify(Error, true);
                                    return FReply::Handled();
                                }
                                Notify(FString::Printf(TEXT("Created editable copy (%d asset%s): %s"),
                                    Created.Num(), Created.Num() == 1 ? TEXT("") : TEXT("s"),
                                    *NewScene->GetOutermost()->GetName()), false);
                                OpenAssetInEditor(NewScene);
                                return FReply::Handled();
                            })
                        ]
                        + SHorizontalBox::Slot().AutoWidth()
                        [
                            SNew(SButton)
                            .Text(FText::FromString(TEXT("Open")))
                            .IsEnabled_Lambda([WeakController, bNight]()
                            {
                                return IsValid(GetSceneSlot(WeakController.Get(), bNight));
                            })
                            .OnClicked_Lambda([WeakController, bNight]() -> FReply
                            {
                                OpenAssetInEditor(GetSceneSlot(WeakController.Get(), bNight));
                                return FReply::Handled();
                            })
                        ]
                    ]
                ];
        };

        AddSceneRow(false);
        AddSceneRow(true);

        // Transient viewport preview switch for Night environment (never modifies saved level).
        if (FindFProperty<FBoolProperty>(Controller->GetClass(), TEXT("bDebugNightTime")))
        {
            Category.AddCustomRow(FText::FromString(TEXT("Preview Night Environment")))
                .NameContent()
                [
                    SNew(STextBlock)
                    .Font(IDetailLayoutBuilder::GetDetailFont())
                    .Text(FText::FromString(TEXT("Preview Night")))
                ]
                .ValueContent()
                [
                    SNew(SCheckBox)
                    .ToolTipText(FText::FromString(
                        TEXT("Preview EnvParamSceneNight in the editor viewport without modifying the saved level.")))
                    .IsEnabled_Lambda([WeakController]()
                    {
                        return IsValid(GetSceneSlot(WeakController.Get(), true));
                    })
                    .IsChecked_Lambda([WeakController]()
                    {
                        AActor* Actor = WeakController.Get();
                        if (!IsValid(Actor))
                            return ECheckBoxState::Unchecked;
                        const FBoolProperty* Prop = FindFProperty<FBoolProperty>(Actor->GetClass(), TEXT("bDebugNightTime"));
                        return (Prop && Prop->GetPropertyValue_InContainer(Actor))
                            ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([WeakController](ECheckBoxState State)
                    {
                        AActor* Actor = WeakController.Get();
                        if (!IsValid(Actor))
                            return;
                        if (FBoolProperty* Prop = FindFProperty<FBoolProperty>(Actor->GetClass(), TEXT("bDebugNightTime")))
                        {
                            Prop->SetPropertyValue_InContainer(Actor, State == ECheckBoxState::Checked);
                            if (UWorld* World = Actor->GetWorld())
                                P4RefreshNativeEnvironmentPreviews(World);
                        }
                    })
                ];
        }
    }
};

class FP4EnvParamSceneDetails final : public IDetailCustomization
{
public:
    void CustomizeDetails(IDetailLayoutBuilder& Builder) override
    {
        TArray<TWeakObjectPtr<UObject>> Selected;
        Builder.GetObjectsBeingCustomized(Selected);
        UObject* Scene = Selected.Num() == 1 ? Selected[0].Get() : nullptr;
        if (!P4IsEnvParamAsset(Scene) || Scene->IsTemplate())
            return;

        IDetailCategoryBuilder& Category = Builder.EditCategory(
            TEXT("Pikmin 4 Environment"), FText::FromString(TEXT("Pikmin 4 Environment")), ECategoryPriority::Important);

        const TWeakObjectPtr<UObject> WeakScene(Scene);
        Category.AddCustomRow(FText::FromString(TEXT("Environment Status Copy")))
            .NameContent()
            [
                SNew(STextBlock)
                .Font(IDetailLayoutBuilder::GetDetailFont())
                .Text(FText::FromString(TEXT("Status")))
            ]
            .ValueContent()
            .MinDesiredWidth(260.f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                [
                    SNew(STextBlock)
                    .Font(IDetailLayoutBuilder::GetDetailFont())
                    .AutoWrapText(true)
                    .Text_Lambda([WeakScene, Status = MakeShared<TPair<double, FText>>(-10.0, FText())]()
                    {
                        // The status walks the scene's sections: once a second, not on every frame.
                        const double Now = FPlatformTime::Seconds();
                        if ((Now - Status->Key) >= 1.0)
                        {
                            Status->Key = Now;
                            Status->Value = SceneStatusText(WeakScene.Get());
                        }
                        return Status->Value;
                    })
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
                    [
                        SNew(SButton)
                        .Text(FText::FromString(TEXT("Make Editable Copy")))
                        .ToolTipText(FText::FromString(
                            TEXT("Clone this scene and all child EnvParam DataAssets into an editable copy.")))
                        .OnClicked_Lambda([WeakScene]() -> FReply
                        {
                            UObject* Asset = WeakScene.Get();
                            if (!P4IsEnvParamAsset(Asset))
                                return FReply::Handled();
                            FString Root, Error;
                            const FString Leaf = Asset->GetName() + TEXT("_Copy");
                            FString Folder;
                            if (P4KadanActiveCreatorRoot(Root, Error))
                                Folder = Root + TEXT("/Environment/") + Leaf;
                            else
                                Folder = TEXT("/Game/Environment/") + Leaf;
                            UObject* NewCopy = nullptr;
                            TArray<UObject*> Created;
                            if (!P4DuplicateEnvParamTree(Asset, Folder, Leaf, NewCopy, Created, Error))
                            {
                                Notify(Error, true);
                                return FReply::Handled();
                            }
                            Notify(FString::Printf(TEXT("Created editable copy (%d asset%s)."),
                                Created.Num(), Created.Num() == 1 ? TEXT("") : TEXT("s")), false);
                            OpenAssetInEditor(NewCopy);
                            return FReply::Handled();
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton)
                        .Text(FText::FromString(TEXT("Copy Stock Sections")))
                        .ToolTipText(FText::FromString(
                            TEXT("Clone any child EnvParam sections that still reference stock game assets.")))
                        .Visibility_Lambda([WeakScene, LastCount = MakeShared<TPair<double, int32>>(-10.0, 0)]()
                        {
                            UObject* Asset = WeakScene.Get();
                            if (!P4IsEnvParamAsset(Asset) || IsStockAsset(Asset))
                                return EVisibility::Collapsed;
                            const double Now = FPlatformTime::Seconds();
                            if ((Now - LastCount->Key) >= 1.0)
                            {
                                LastCount->Key = Now;
                                LastCount->Value = P4CountStockEnvParamSections(Asset);
                            }
                            return LastCount->Value > 0 ? EVisibility::Visible : EVisibility::Collapsed;
                        })
                        .OnClicked_Lambda([WeakScene]() -> FReply
                        {
                            UObject* Asset = WeakScene.Get();
                            if (!P4IsEnvParamAsset(Asset))
                                return FReply::Handled();
                            TArray<UObject*> Created;
                            FString Error;
                            if (!P4CopyStockEnvParamSections(Asset, FString(), Created, Error))
                            {
                                Notify(Error, true);
                                return FReply::Handled();
                            }
                            Notify(FString::Printf(TEXT("Copied %d stock section%s."),
                                Created.Num(), Created.Num() == 1 ? TEXT("") : TEXT("s")), false);
                            return FReply::Handled();
                        })
                    ]
                ]
            ];
    }
};
} // namespace

void P4RegisterEnvControllerDetails()
{
    if (bRegistered || !FModuleManager::Get().IsModuleLoaded(TEXT("PropertyEditor")))
        return;
    FPropertyEditorModule& PropertyEditor = FModuleManager::GetModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
    PropertyEditor.RegisterCustomClassLayout(EnvControllerClassName,
        FOnGetDetailCustomizationInstance::CreateLambda([] { return MakeShared<FP4EnvControllerDetails>(); }));
    PropertyEditor.RegisterCustomClassLayout(EnvParamSceneClassName,
        FOnGetDetailCustomizationInstance::CreateLambda([] { return MakeShared<FP4EnvParamSceneDetails>(); }));
    bRegistered = true;
}

void P4UnregisterEnvControllerDetails()
{
    if (!bRegistered || !FModuleManager::Get().IsModuleLoaded(TEXT("PropertyEditor")))
        return;
    FPropertyEditorModule& PropertyEditor = FModuleManager::GetModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
    PropertyEditor.UnregisterCustomClassLayout(EnvControllerClassName);
    PropertyEditor.UnregisterCustomClassLayout(EnvParamSceneClassName);
    bRegistered = false;
}
