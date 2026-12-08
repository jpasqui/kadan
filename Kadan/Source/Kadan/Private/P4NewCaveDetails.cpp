#include "P4NewCaveDetails.h"
#include "P4ModDescriptor.h"
#include "P4NewCave.h"
#include "P4NewLevel.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IDetailCustomization.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
const FName NewCaveClassName = TEXT("P4NewCave");

bool FindCaveFloorKeys(const UP4NewCave* Cave, TArray<FString>& OutKeys)
{
    OutKeys.Reset();
    if (!IsValid(Cave))
        return false;
    const FString Package = Cave->GetOutermost()->GetName();
    TArray<FP4ModDescriptor> Mods;
    FString Error;
    P4ListModDescriptors(FPaths::ProjectDir(), Mods, Error);
    for (const FP4ModDescriptor& Mod : Mods)
    {
        FP4ModNames Names;
        if (!P4ModDerivedNames(Mod, Names, Error))
            continue;
        if (!Package.StartsWith(Names.PackageRoot + TEXT("/"), ESearchCase::IgnoreCase))
            continue;
        FP4NewCavePlan Plan;
        if (P4PlanNewCave(Cave, Mod, Plan, Error))
        {
            for (const FP4NewCaveFloor& Floor : Plan.Floors)
                OutKeys.Add(Floor.Key);
            return OutKeys.Num() > 0;
        }
    }
    return false;
}

class FP4NewCaveDetails final : public IDetailCustomization
{
public:
    static TSharedRef<IDetailCustomization> MakeInstance() { return MakeShared<FP4NewCaveDetails>(); }

    virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override
    {
        TArray<TWeakObjectPtr<UObject>> Objects;
        DetailBuilder.GetObjectsBeingCustomized(Objects);
        if (Objects.Num() != 1)
            return;
        TWeakObjectPtr<UP4NewCave> WeakCave = Cast<UP4NewCave>(Objects[0].Get());
        if (!WeakCave.IsValid())
            return;

        IDetailCategoryBuilder& CaveCategory = DetailBuilder.EditCategory(TEXT("Cave"));

        CaveCategory.AddCustomRow(FText::FromString(TEXT("Portal keys")))
            .NameContent()
            [
                SNew(STextBlock)
                .Text(FText::FromString(TEXT("Portal To Level Name")))
                .ToolTipText(FText::FromString(
                    TEXT("Use this key on a GMadoriRuins or GDownPortal's To Level Name (or pick this cave from its dropdown under Game Options).")))
                .Font(IDetailLayoutBuilder::GetDetailFont())
            ]
            .ValueContent()
            .MinDesiredWidth(260.f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(0, 0, 6, 0)
                [
                    SNew(STextBlock)
                    .AutoWrapText(true)
                    .Font(IDetailLayoutBuilder::GetDetailFont())
                    .Text_Lambda([WeakCave]()
                    {
                        TArray<FString> Keys;
                        if (!FindCaveFloorKeys(WeakCave.Get(), Keys))
                            return FText::FromString(TEXT("Set Short Name and at least one floor to see keys."));
                        TArray<FString> Lines;
                        for (int32 i = 0; i < Keys.Num(); ++i)
                            Lines.Add(FString::Printf(TEXT("Floor %d: %s"), i + 1, *Keys[i]));
                        return FText::FromString(FString::Join(Lines, TEXT("\n")));
                    })
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top)
                [
                    SNew(SButton)
                    .Text(FText::FromString(TEXT("Copy Floor 1")))
                    .ToolTipText(FText::FromString(TEXT("Copy Floor 1's To Level Name key to the clipboard.")))
                    .IsEnabled_Lambda([WeakCave]()
                    {
                        TArray<FString> Keys;
                        return FindCaveFloorKeys(WeakCave.Get(), Keys);
                    })
                    .OnClicked_Lambda([WeakCave]()
                    {
                        TArray<FString> Keys;
                        if (FindCaveFloorKeys(WeakCave.Get(), Keys) && Keys.Num())
                            FPlatformApplicationMisc::ClipboardCopy(*Keys[0]);
                        return FReply::Handled();
                    })
                ]
            ];

        CaveCategory.AddCustomRow(FText::FromString(TEXT("Add floor")))
            .NameContent()[SNew(STextBlock).Text(FText::FromString(TEXT("Add Floor"))).Font(IDetailLayoutBuilder::GetDetailFont())]
            .ValueContent()
            [
                SNew(SButton)
                .Text(FText::FromString(TEXT("Add floor")))
                .ToolTipText(FText::FromString(TEXT("Create a new floor level (with sublevels) and append it to this custom cave.")))
                .IsEnabled_Lambda([WeakCave]()
                {
                    const UP4NewCave* Cave = WeakCave.Get();
                    return Cave && Cave->Floors.Num() < 16;
                })
                .OnClicked_Lambda([WeakCave]()
                {
                    UP4NewCave* Cave = WeakCave.Get();
                    if (!Cave)
                        return FReply::Handled();
                    FP4NewLevelResult Result;
                    FString Error;
                    if (!P4AddFloorToCave(Cave, Result, Error))
                    {
                        FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
                        return FReply::Handled();
                    }
                    FString Message = TEXT("Added ") + FPackageName::GetShortName(Result.World) +
                        TEXT(" to ") + Cave->GetName() +
                        TEXT(".\n\nIf the previous floor has a GDungeonExit, replace it with a GDownPortal so players can descend to the new floor.");
                    if (Result.Problems.Num())
                        Message += TEXT("\n\nNotes:\n- ") + FString::Join(Result.Problems, TEXT("\n- "));
                    FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Message));
                    return FReply::Handled();
                })
            ];
    }
};
} // namespace

void P4RegisterNewCaveDetails()
{
    if (!FModuleManager::Get().IsModuleLoaded(TEXT("PropertyEditor")))
        return;
    FPropertyEditorModule& PropertyEditor = FModuleManager::GetModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
    PropertyEditor.RegisterCustomClassLayout(
        NewCaveClassName, FOnGetDetailCustomizationInstance::CreateStatic(&FP4NewCaveDetails::MakeInstance));
}

void P4UnregisterNewCaveDetails()
{
    if (!FModuleManager::Get().IsModuleLoaded(TEXT("PropertyEditor")))
        return;
    FPropertyEditorModule& PropertyEditor = FModuleManager::GetModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
    PropertyEditor.UnregisterCustomClassLayout(NewCaveClassName);
}
