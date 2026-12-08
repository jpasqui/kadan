// The Details panel's Game Options: the options a gameplay object's placement row holds, at the top.
#include "P4GameOptionsDetails.h"
#include "P4DandoriStage.h"
#include "P4LevelContent.h"
#include "P4ModDescriptor.h"
#include "P4NewCave.h"
#include "P4PlacementExport.h"
#include "P4PlacementInternal.h"
#include "P4MapKitCore/dandori_stage.h"
#include "AssetRegistryModule.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IDetailCustomization.h"
#include "IDetailPropertyRow.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

using namespace P4PlacementDetail;

namespace
{
const FName LayoutClass(TEXT("GActor"));
bool bRegistered = false;

const FText NotHeld = FText::FromString(TEXT(
    "Not stored in the game's placement list (edits have no effect in-game)."));
const FText NotWritten = FText::FromString(TEXT(
    "Export for this property is not supported yet."));
const FText NotWrittenForNewPlacement = FText::FromString(TEXT(
    "Export for this property on new placements is not supported yet (game uses class default)."));

bool IsNewPlacement(const AActor* Actor)
{
    const ULevel* Level = Actor->GetLevel();
    UWorld* Source = Level ? Cast<UWorld>(Level->GetOuter()) : nullptr;
    return !Source || !P4ImportedLevelActors(Source).Contains(Actor->GetFName());
}

bool ReachesGame(AActor* Actor, UObject* Object, FProperty* Property, const P::Context& Context, bool bNewPlacement)
{
    if (!GameProperty(Property) || (Object == Actor && RowSetting(Property)))
        return true;
    for (const TPair<FProperty*, bool>& Held : HeldOptions(Actor, Object, Context, bNewPlacement))
        if (Held.Key == Property)
            return Held.Value;
    return false;
}

struct FPortalTargetEntry
{
    FString Label;
    FString Key;
    FString Category;
};

TArray<FPortalTargetEntry> GatherModPortalTargets()
{
    TArray<FPortalTargetEntry> Out;
    TArray<FP4ModDescriptor> Mods;
    FString Ignored;
    P4ListModDescriptors(FPaths::ProjectDir(), Mods, Ignored);
    struct FModRoot
    {
        FP4ModDescriptor Mod;
        FString Root;
    };
    TArray<FModRoot> Roots;
    for (const FP4ModDescriptor& Mod : Mods)
    {
        FP4ModNames Names;
        if (P4ModDerivedNames(Mod, Names, Ignored))
            Roots.Add({Mod, Names.PackageRoot});
    }
    if (!Roots.Num())
        return Out;
    const auto FindModFor = [&](const FString& Package) -> const FP4ModDescriptor*
    {
        for (const FModRoot& Entry : Roots)
            if (Package.StartsWith(Entry.Root + TEXT("/"), ESearchCase::IgnoreCase))
                return &Entry.Mod;
        return nullptr;
    };
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    FARFilter Filter;
    Filter.ClassNames.Add(UP4NewCave::StaticClass()->GetFName());
    Filter.ClassNames.Add(UP4DandoriStage::StaticClass()->GetFName());
    TArray<FAssetData> Found;
    Registry.GetAssets(Filter, Found);
    for (const FAssetData& Data : Found)
    {
        const FP4ModDescriptor* Mod = FindModFor(Data.PackageName.ToString());
        if (!Mod)
            continue;
        const std::string ModStr(TCHAR_TO_UTF8(*Mod->Id));
        if (!P4MapKit::DandoriStage::Id(ModStr))
            continue;
        const auto BuildKey = [&](const char* Prefix, const FString& ShortId, FString& OutKey) -> bool
        {
            const std::string IdStr(TCHAR_TO_UTF8(*ShortId));
            if (!P4MapKit::DandoriStage::Id(IdStr))
                return false;
            std::string Key = Prefix;
            for (const std::string& Part : {ModStr, std::string("_"), IdStr})
                for (char C : Part)
                    Key += (C == '.' || C == '-') ? '_' : C;
            if (3 + Key.size() + 4 > P4MapKit::DandoriStage::kKeyBytes)
                return false;
            OutKey = UTF8_TO_TCHAR(Key.c_str());
            return true;
        };
        if (const UP4NewCave* Cave = Cast<UP4NewCave>(Data.GetAsset()))
        {
            FString BaseKey;
            if (Cave->Floors.Num() > 0 && BuildKey("Cave_", Cave->ShortName, BaseKey))
            {
                const FString Name = Cave->DisplayName.IsEmpty() ? Cave->ShortName : Cave->DisplayName;
                for (int32 i = 0; i < Cave->Floors.Num(); ++i)
                {
                    const FString FloorKey = FString::Printf(TEXT("%s_F%02d"), *BaseKey, i);
                    Out.Add({FString::Printf(TEXT("%s — Floor %d (%s)"), *Name, i + 1, *FloorKey),
                        FloorKey, TEXT("Custom Caves")});
                }
            }
        }
        else if (const UP4DandoriStage* Stage = Cast<UP4DandoriStage>(Data.GetAsset()))
        {
            const char* Prefix = Stage->Menu == EP4DandoriMenu::TitleBattle ? "CaveLVS_"
                : Stage->Menu == EP4DandoriMenu::HubBattle ? "CaveVS_"
                                                           : "CaveSP_";
            FString BaseKey;
            if (!Stage->Level.IsNull() && BuildKey(Prefix, Stage->ShortName, BaseKey))
            {
                const FString Name = Stage->DisplayName.IsEmpty() ? Stage->ShortName : Stage->DisplayName;
                const FString FloorKey = BaseKey + TEXT("_F00");
                Out.Add({FString::Printf(TEXT("%s (%s)"), *Name, *FloorKey), FloorKey, TEXT("Custom Dandori Stages")});
            }
        }
    }
    return Out;
}

void AttachPortalTargetPicker(IDetailPropertyRow* Row)
{
    if (!Row)
        return;
    TSharedPtr<IPropertyHandle> Handle = Row->GetPropertyHandle();
    if (!Handle.IsValid())
        return;
    Row->CustomWidget()
        .NameContent()[Handle->CreatePropertyNameWidget()]
        .ValueContent()
        .MinDesiredWidth(240.f)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(0, 0, 4, 0)
            [
                Handle->CreatePropertyValueWidget()
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [
                SNew(SComboButton)
                .ToolTipText(FText::FromString(
                    TEXT("Pick a custom cave floor or Dandori stage from your project, or type any stock cave key in the box.")))
                .ButtonContent()[SNew(STextBlock).Text(FText::FromString(TEXT("Pick"))).Font(IDetailLayoutBuilder::GetDetailFont())]
                .OnGetMenuContent_Lambda([Handle]() -> TSharedRef<SWidget>
                {
                    FMenuBuilder Menu(true, nullptr);
                    Menu.AddMenuEntry(FText::FromString(TEXT("None (Clear)")),
                        FText::FromString(TEXT("Clear To Level Name (cave holes auto-chain to the next floor when empty).")),
                        FSlateIcon(),
                        FUIAction(FExecuteAction::CreateLambda([Handle]() { Handle->SetValue(FName(NAME_None)); })));
                    const TArray<FPortalTargetEntry> Targets = GatherModPortalTargets();
                    for (const TCHAR* Section : {TEXT("Custom Caves"), TEXT("Custom Dandori Stages")})
                    {
                        bool Started = false;
                        for (const FPortalTargetEntry& Target : Targets)
                        {
                            if (Target.Category != Section)
                                continue;
                            if (!Started)
                            {
                                Menu.BeginSection(NAME_None, FText::FromString(Section));
                                Started = true;
                            }
                            const FString Key = Target.Key;
                            Menu.AddMenuEntry(FText::FromString(Target.Label), FText::FromString(Key), FSlateIcon(),
                                FUIAction(FExecuteAction::CreateLambda([Handle, Key]() { Handle->SetValue(FName(*Key)); })));
                        }
                        if (Started)
                            Menu.EndSection();
                    }
                    if (!Targets.Num())
                    {
                        Menu.AddMenuSeparator();
                        Menu.AddMenuEntry(FText::FromString(TEXT("No custom caves or stages in this project")),
                            FText::FromString(TEXT("Create one from Kadan > New level, or type a stock key such as Cave001_F00.")),
                            FSlateIcon(),
                            FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })));
                    }
                    return Menu.MakeWidget();
                })
            ]
        ];
}

class FP4GameOptionsDetails final : public IDetailCustomization
{
public:
    void CustomizeDetails(IDetailLayoutBuilder& Builder) override
    {
        TArray<TWeakObjectPtr<UObject>> Selected;
        Builder.GetObjectsBeingCustomized(Selected);
        AActor* Actor = Selected.Num() == 1 ? Cast<AActor>(Selected[0].Get()) : nullptr;
        if (!Actor || Actor->IsTemplate() || !P4IsGameplayActor(Actor))
            return;
        const P::Context Context = ContextOf(Actor);
        const bool bNewPlacement = IsNewPlacement(Actor);
        const FText& CannotWrite = bNewPlacement ? NotWrittenForNewPlacement : NotWritten;
        IDetailCategoryBuilder* Category = nullptr;
        const auto Mark = [](IDetailPropertyRow* Row, bool Reaches, const FText& Why)
        {
            if (Row && !Reaches)
            {
                Row->IsEnabled(false);
                Row->ToolTip(Why);
            }
        };
        for (const TPair<UObject*, FProperty*>& Option : P4GameOptionsOf(Actor))
        {
            if (!Category)
                Category = &Builder.EditCategory(
                    TEXT("Game Options"), FText::FromString(TEXT("Game Options")), ECategoryPriority::Important);
            const bool Reaches = ReachesGame(Actor, Option.Key, Option.Value, Context, bNewPlacement);
            const bool IsPortalToLevel =
                Reaches && Option.Value->GetFName() == TEXT("ToLevelName") && Option.Value->IsA<FNameProperty>();
            // The actor's own option moves here from its other category; a component's is shown here as well.
            if (Option.Key == Actor)
            {
                TSharedRef<IPropertyHandle> Handle =
                    Builder.GetProperty(Option.Value->GetFName(), Option.Value->GetOwnerClass());
                if (Handle->IsValidHandle())
                {
                    IDetailPropertyRow& Row = Category->AddProperty(Handle);
                    Mark(&Row, Reaches, CannotWrite);
                    if (IsPortalToLevel)
                        AttachPortalTargetPicker(&Row);
                }
            }
            else
            {
                IDetailPropertyRow* Row =
                    Category->AddExternalObjectProperty(TArray<UObject*>{Option.Key}, Option.Value->GetFName());
                Mark(Row, Reaches, CannotWrite);
                if (IsPortalToLevel)
                    AttachPortalTargetPicker(Row);
            }
        }
        // The game's other values of the object do not reach the game: they are shown, not edited.
        const TArray<TPair<FProperty*, bool>> Held = HeldOptions(Actor, Actor, Context);
        for (TFieldIterator<FProperty> It(Actor->GetClass()); It; ++It)
        {
            FProperty* Property = *It;
            if (!Property->HasAnyPropertyFlags(CPF_Edit) || !GameProperty(Property) || RowSetting(Property) ||
                Held.ContainsByPredicate([&](const TPair<FProperty*, bool>& One) { return One.Key == Property; }))
                continue;
            TSharedRef<IPropertyHandle> Handle = Builder.GetProperty(Property->GetFName(), Property->GetOwnerClass());
            if (Handle->IsValidHandle())
                Mark(Builder.EditDefaultProperty(Handle), false, NotHeld);
        }
    }
};

TSharedRef<IDetailCustomization> Make()
{
    return MakeShared<FP4GameOptionsDetails>();
}
} // namespace

TArray<TPair<UObject*, FProperty*>> P4GameOptionsOf(AActor* Actor)
{
    TArray<TPair<UObject*, FProperty*>> Out;
    if (!Actor || !P4IsGameplayActor(Actor))
        return Out;
    const P::Context Context = ContextOf(Actor);
    TInlineComponentArray<UActorComponent*> Parts(Actor);
    TArray<UObject*> Objects{Actor};
    for (UActorComponent* Part : Parts)
        if (Part)
            Objects.Add(Part);
    for (UObject* Object : Objects)
        for (const TPair<FProperty*, bool>& Held : HeldOptions(Actor, Object, Context))
            if (Held.Key->HasAnyPropertyFlags(CPF_Edit))
                Out.Add(TPair<UObject*, FProperty*>(Object, Held.Key));
    return Out;
}

bool P4GameOptionReachesGame(AActor* Actor, UObject* Object, FProperty* Property)
{
    if (!Actor || !Object || !Property || !P4IsGameplayActor(Actor))
        return true;
    return ReachesGame(Actor, Object, Property, ContextOf(Actor), IsNewPlacement(Actor));
}

void P4RegisterGameOptionsDetails()
{
    if (bRegistered)
        return;
    FPropertyEditorModule& Editor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
    Editor.RegisterCustomClassLayout(LayoutClass, FOnGetDetailCustomizationInstance::CreateStatic(&Make));
    Editor.NotifyCustomizationModuleChanged();
    bRegistered = true;
}

void P4UnregisterGameOptionsDetails()
{
    if (!bRegistered)
        return;
    if (FPropertyEditorModule* Editor = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
        Editor->UnregisterCustomClassLayout(LayoutClass);
    bRegistered = false;
}
