#include "P4NewCaveDetails.h"
#include "P4ModDescriptor.h"
#include "P4NewCave.h"
#include "P4NewLevel.h"
#include "P4MapKitCore/dandori_stage.h"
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

FString FindOwningModId(const UP4NewCave* Cave)
{
    if (!IsValid(Cave))
        return FString();
    const FString Package = Cave->GetOutermost()->GetName();
    TArray<FP4ModDescriptor> Mods;
    FString Error;
    P4ListModDescriptors(FPaths::ProjectDir(), Mods, Error);
    for (const FP4ModDescriptor& Mod : Mods)
    {
        FP4ModNames Names;
        if (P4ModDerivedNames(Mod, Names, Error) &&
            Package.StartsWith(Names.PackageRoot + TEXT("/"), ESearchCase::IgnoreCase))
            return Mod.Id;
    }
    return FString();
}

// Computes the cave's floor portal keys purely from ModId, ShortName, and floor count (matching core/new_cave.h)
// without touching disk or loading any floor UWorld assets.
bool BuildCaveFloorKeys(const FString& ModId, const UP4NewCave* Cave, TArray<FString>& OutKeys)
{
    OutKeys.Reset();
    if (!IsValid(Cave) || ModId.IsEmpty() || Cave->Floors.Num() == 0)
        return false;
    const std::string ModStr(TCHAR_TO_UTF8(*ModId));
    const std::string IdStr(TCHAR_TO_UTF8(*Cave->ShortName));
    if (!P4MapKit::DandoriStage::Id(ModStr) || !P4MapKit::DandoriStage::Id(IdStr))
        return false;
    std::string Base = "Cave_";
    for (const std::string& Part : {ModStr, std::string("_"), IdStr})
        for (char C : Part)
            Base += (C == '.' || C == '-') ? '_' : C;
    if (3 + Base.size() + 4 > P4MapKit::DandoriStage::kKeyBytes)
        return false;
    const FString BaseKey = UTF8_TO_TCHAR(Base.c_str());
    for (int32 i = 0; i < Cave->Floors.Num(); ++i)
        OutKeys.Add(FString::Printf(TEXT("%s_F%02d"), *BaseKey, i));
    return OutKeys.Num() > 0;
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

        // Read the owning mod ID once per details refresh rather than scanning mod descriptors every Slate tick.
        const FString ModId = FindOwningModId(WeakCave.Get());
        struct FKeyCache
        {
            FString LastShortName;
            int32 LastFloorCount = -1;
            TArray<FString> Keys;
            bool Refresh(const FString& InModId, const UP4NewCave* Cave)
            {
                if (!IsValid(Cave))
                {
                    Keys.Reset();
                    return false;
                }
                if (LastShortName != Cave->ShortName || LastFloorCount != Cave->Floors.Num())
                {
                    LastShortName = Cave->ShortName;
                    LastFloorCount = Cave->Floors.Num();
                    BuildCaveFloorKeys(InModId, Cave, Keys);
                }
                return Keys.Num() > 0;
            }
        };
        TSharedRef<FKeyCache> KeyCache = MakeShared<FKeyCache>();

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
                    .Text_Lambda([WeakCave, ModId, KeyCache]()
                    {
                        if (!KeyCache->Refresh(ModId, WeakCave.Get()))
                            return FText::FromString(TEXT("Set Short Name and at least one floor to see keys."));
                        TArray<FString> Lines;
                        for (int32 i = 0; i < KeyCache->Keys.Num(); ++i)
                            Lines.Add(FString::Printf(TEXT("Floor %d: %s"), i + 1, *KeyCache->Keys[i]));
                        return FText::FromString(FString::Join(Lines, TEXT("\n")));
                    })
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top)
                [
                    SNew(SButton)
                    .Text(FText::FromString(TEXT("Copy Floor 1")))
                    .ToolTipText(FText::FromString(TEXT("Copy Floor 1's To Level Name key to the clipboard.")))
                    .IsEnabled_Lambda([WeakCave, ModId, KeyCache]()
                    {
                        return KeyCache->Refresh(ModId, WeakCave.Get());
                    })
                    .OnClicked_Lambda([WeakCave, ModId, KeyCache]()
                    {
                        if (KeyCache->Refresh(ModId, WeakCave.Get()) && KeyCache->Keys.Num())
                            FPlatformApplicationMisc::ClipboardCopy(*KeyCache->Keys[0]);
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
