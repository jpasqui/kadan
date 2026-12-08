// Native Details panel UI for Pikmin 4 collision tags, collision profiles, separate collision meshes,
// visual CP_Dither, and landscape ground tags:
//   - IPropertyTypeCustomization on C4TerrainTagContainer (per-material-slot tag editor)
//   - IDetailCustomization on StaticCollisionComponent (profile selector + tag editor + remove)
//   - IDetailCustomization on StaticMeshActor (visual CP_Dither, add/manage collision components & separate meshes)
//   - IDetailCustomization on LandscapeProxy (ground surface tag editor)
#include "P4CollisionDetails.h"
#include "P4GroundTypes.h"
#include "P4KadanReadOnly.h"
#include "P4PlacementExport.h"
#include "P4MapKitCore/terrain_tags.h"
#include "Components/StaticMeshComponent.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "EditorStyleSet.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailCustomization.h"
#include "IDetailGroup.h"
#include "IDetailPropertyRow.h"
#include "IPropertyTypeCustomization.h"
#include "IPropertyUtilities.h"
#include "LandscapeProxy.h"
#include "Modules/ModuleManager.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
using namespace P4MapKit::TerrainTags;

const FName ContainerStructName(TEXT("C4TerrainTagContainer"));
const FName StaticCollisionClassName(TEXT("StaticCollisionComponent"));
const FName StaticMeshActorClassName(TEXT("StaticMeshActor"));
const FName LandscapeProxyClassName(TEXT("LandscapeProxy"));

bool bRegistered = false;
FOnGetDetailCustomizationInstance PreviousStaticMeshActorLayout;
FOnGetDetailCustomizationInstance PreviousLandscapeLayout;

void NotifyResult(const FString& Text, bool bFailed)
{
    if (Text.IsEmpty())
        return;
    FNotificationInfo Info(FText::FromString(Text));
    Info.ExpireDuration = bFailed ? 7.0f : 3.5f;
    Info.bUseLargeFont = false;
    if (const TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
        Item->SetCompletionState(bFailed ? SNotificationItem::CS_Fail : SNotificationItem::CS_Success);
}

struct FCategoryChoice
{
    Category Value = Category::Ground;
    FString Label;
};

struct FSurfaceChoice
{
    uint8 Id = 1;
    FString Label;
};

struct FProfileChoice
{
    FName Name;
    FString Display;
    FString Tooltip;
};

const TArray<TSharedPtr<FCategoryChoice>>& CategoryChoices(bool bGroundOnly)
{
    static TArray<TSharedPtr<FCategoryChoice>> GroundOnlyChoices;
    static TArray<TSharedPtr<FCategoryChoice>> AllChoices;
    if (!AllChoices.Num())
    {
        auto Add = [](TArray<TSharedPtr<FCategoryChoice>>& Dest, Category C, const TCHAR* Text)
        {
            auto Item = MakeShared<FCategoryChoice>();
            Item->Value = C;
            Item->Label = Text;
            Dest.Add(Item);
        };
        Add(GroundOnlyChoices, Category::Ground, TEXT("Ground"));
        Add(AllChoices, Category::Ground, TEXT("Ground"));
        Add(AllChoices, Category::Wall, TEXT("Wall"));
        Add(AllChoices, Category::Ceiling, TEXT("Ceiling"));
    }
    return bGroundOnly ? GroundOnlyChoices : AllChoices;
}

TArray<TSharedPtr<FSurfaceChoice>> MakeSurfaceChoices(uint8 CurrentId)
{
    TArray<TSharedPtr<FSurfaceChoice>> Choices;
    bool bFoundCurrent = false;
    for (const SurfaceInfo& Info : VerifiedSurfaces())
    {
        auto Item = MakeShared<FSurfaceChoice>();
        Item->Id = Info.Id;
        Item->Label = UTF8_TO_TCHAR(Info.DisplayName);
        if (Info.Id == CurrentId)
            bFoundCurrent = true;
        Choices.Add(Item);
    }
    if (!bFoundCurrent)
    {
        auto Unknown = MakeShared<FSurfaceChoice>();
        Unknown->Id = CurrentId;
        Unknown->Label = FString::Printf(TEXT("Unknown (#%u)"), static_cast<unsigned>(CurrentId));
        Choices.Add(Unknown);
    }
    return Choices;
}

const TArray<TSharedPtr<FProfileChoice>>& CollisionProfileChoices()
{
    static TArray<TSharedPtr<FProfileChoice>> Choices;
    if (!Choices.Num())
    {
        for (const CollisionProfileInfo& Info : CollisionProfiles())
        {
            if (Info.ForVisualMesh)
                continue;
            auto Item = MakeShared<FProfileChoice>();
            Item->Name = FName(UTF8_TO_TCHAR(Info.Name));
            Item->Display = FString::Printf(
                TEXT("%s (%s)"), UTF8_TO_TCHAR(Info.DisplayName), UTF8_TO_TCHAR(Info.Name));
            Item->Tooltip = UTF8_TO_TCHAR(Info.Description);
            Choices.Add(Item);
        }
    }
    return Choices;
}

FString ProfileDisplayText(FName ProfileName)
{
    for (const auto& Choice : CollisionProfileChoices())
        if (Choice->Name == ProfileName)
            return Choice->Display;
    return ProfileName == NAME_None ? TEXT("(None)") : ProfileName.ToString();
}

// Reusable per-slot tag editor row: Category + Surface + Flag toggles + hex readout.
class SP4TerrainTagEditor final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SP4TerrainTagEditor)
        : _Editable(true)
        , _GroundOnly(false)
    {}
        SLATE_ARGUMENT(TFunction<uint32()>, GetTag)
        SLATE_ARGUMENT(TFunction<void(uint32)>, SetTag)
        SLATE_ARGUMENT(bool, Editable)
        SLATE_ARGUMENT(bool, GroundOnly)
    SLATE_END_ARGS()

    void Construct(const FArguments& InArgs)
    {
        GetTagFn = InArgs._GetTag;
        SetTagFn = InArgs._SetTag;
        bEditable = InArgs._Editable;
        bGroundOnly = InArgs._GroundOnly;

        const uint32 Initial = SafeGetTag();
        const DecodedTag Dec = Decode(Initial);
        SurfaceOptions = MakeSurfaceChoices(Dec.SurfaceId);

        auto MakeFlagBox = [this](const TCHAR* ShortLabel, const TCHAR* Tip, uint32 Bit) -> TSharedRef<SWidget>
        {
            return SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0, 1, 0)
                [
                    SNew(SCheckBox)
                        .IsEnabled(bEditable)
                        .ToolTipText(FText::FromString(Tip))
                        .IsChecked_Lambda([this, Bit]()
                        {
                            return (SafeGetTag() & Bit) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                        })
                        .OnCheckStateChanged_Lambda([this, Bit](ECheckBoxState NewState)
                        {
                            if (!bEditable || !SetTagFn)
                                return;
                            DecodedTag Current = Decode(SafeGetTag());
                            if (Current.Cat == Category::None)
                                Current.Cat = Category::Ground;
                            if (NewState == ECheckBoxState::Checked)
                                Current.Flags |= Bit;
                            else
                                Current.Flags &= ~Bit;
                            SetTagFn(Encode(Current));
                        })
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 2, 0)
                [
                    SNew(STextBlock)
                        .Font(IDetailLayoutBuilder::GetDetailFont())
                        .ToolTipText(FText::FromString(Tip))
                        .Text(FText::FromString(ShortLabel))
                ];
        };

        ChildSlot
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(0, 1)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)
                [
                    SNew(SBox).MinDesiredWidth(76.f)
                    [
                        SNew(SComboBox<TSharedPtr<FCategoryChoice>>)
                            .IsEnabled(bEditable && !bGroundOnly)
                            .OptionsSource(&CategoryChoices(bGroundOnly))
                            .OnGenerateWidget_Lambda([](TSharedPtr<FCategoryChoice> Item)
                            {
                                return SNew(STextBlock)
                                    .Font(IDetailLayoutBuilder::GetDetailFont())
                                    .Text(FText::FromString(Item->Label));
                            })
                            .OnSelectionChanged_Lambda([this](TSharedPtr<FCategoryChoice> Item, ESelectInfo::Type)
                            {
                                if (!bEditable || !Item.IsValid() || !SetTagFn)
                                    return;
                                DecodedTag Current = Decode(SafeGetTag());
                                Current.Cat = Item->Value;
                                SetTagFn(Encode(Current));
                            })
                            [
                                SNew(STextBlock)
                                    .Font(IDetailLayoutBuilder::GetDetailFont())
                                    .Text_Lambda([this]()
                                    {
                                        return FText::FromString(UTF8_TO_TCHAR(CategoryName(Decode(SafeGetTag()).Cat)));
                                    })
                            ]
                    ]
                ]
                + SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(0, 0, 4, 0)
                [
                    SNew(SComboBox<TSharedPtr<FSurfaceChoice>>)
                        .IsEnabled(bEditable)
                        .OptionsSource(&SurfaceOptions)
                        .OnGenerateWidget_Lambda([](TSharedPtr<FSurfaceChoice> Item)
                        {
                            return SNew(STextBlock)
                                .Font(IDetailLayoutBuilder::GetDetailFont())
                                .Text(FText::FromString(Item->Label));
                        })
                        .OnSelectionChanged_Lambda([this](TSharedPtr<FSurfaceChoice> Item, ESelectInfo::Type)
                        {
                            if (!bEditable || !Item.IsValid() || !SetTagFn)
                                return;
                            DecodedTag Current = Decode(SafeGetTag());
                            if (Current.Cat == Category::None)
                                Current.Cat = Category::Ground;
                            Current.SurfaceId = Item->Id;
                            SetTagFn(Encode(Current));
                        })
                        [
                            SNew(STextBlock)
                                .Font(IDetailLayoutBuilder::GetDetailFont())
                                .Text_Lambda([this]()
                                {
                                    const uint8 Id = Decode(SafeGetTag()).SurfaceId;
                                    if (const SurfaceInfo* Info = FindSurfaceById(Id))
                                        return FText::FromString(UTF8_TO_TCHAR(Info->DisplayName));
                                    return FText::FromString(FString::Printf(TEXT("Unknown (#%u)"), static_cast<unsigned>(Id)));
                                })
                        ]
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0, 0, 0)
                [
                    SNew(STextBlock)
                        .Font(IDetailLayoutBuilder::GetDetailFont())
                        .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                        .ToolTipText_Lambda([this]()
                        {
                            return FText::FromString(UTF8_TO_TCHAR(FormatTag(SafeGetTag()).c_str()));
                        })
                        .Text_Lambda([this]()
                        {
                            return FText::FromString(UTF8_TO_TCHAR(FormatHex(SafeGetTag()).c_str()));
                        })
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0, 1, 0, 2)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth()[MakeFlagBox(TEXT("c"), TEXT("Standard terrain flag (_c, 0x02)"), kFlagStandard)]
                + SHorizontalBox::Slot().AutoWidth()[MakeFlagBox(TEXT("s"), TEXT("Slide / steep wall flag (_s, 0x08)"), kFlagSlide)]
                + SHorizontalBox::Slot().AutoWidth()[MakeFlagBox(TEXT("x"), TEXT("Cave / no-radar flag (_x, 0x20)"), kFlagCaveOrNoRadar)]
                + SHorizontalBox::Slot().AutoWidth()[MakeFlagBox(TEXT("o"), TEXT("Obstruct / ceiling flag (_o, 0x100)"), kFlagObstruct)]
                + SHorizontalBox::Slot().AutoWidth()[MakeFlagBox(TEXT("Barrier"), TEXT("Special barrier flag (0x04, used by CP_RayBlindWall / CP_TerrainIgnorePikmin / CP_Xlu_Pointer)"), kFlagBarrier)]
                + SHorizontalBox::Slot().AutoWidth()[MakeFlagBox(TEXT("NoRadar"), TEXT("Ignore radar flag (0x40, W_IgnoreRadar)"), kFlagIgnoreRadar)]
            ]
        ];
    }

private:
    uint32 SafeGetTag() const { return GetTagFn ? GetTagFn() : 0u; }

    TFunction<uint32()> GetTagFn;
    TFunction<void(uint32)> SetTagFn;
    TArray<TSharedPtr<FSurfaceChoice>> SurfaceOptions;
    bool bEditable = true;
    bool bGroundOnly = false;
};

TSharedRef<SWidget> MakeProfileCombo(
    TWeakObjectPtr<UStaticMeshComponent> WeakComp, bool bEditable, TWeakPtr<IPropertyUtilities> WeakUtils)
{
    return SNew(SComboBox<TSharedPtr<FProfileChoice>>)
        .IsEnabled(bEditable)
        .OptionsSource(&CollisionProfileChoices())
        .OnGenerateWidget_Lambda([](TSharedPtr<FProfileChoice> Item)
        {
            return SNew(STextBlock)
                .Font(IDetailLayoutBuilder::GetDetailFont())
                .ToolTipText(FText::FromString(Item->Tooltip))
                .Text(FText::FromString(Item->Display));
        })
        .OnSelectionChanged_Lambda([WeakComp, bEditable, WeakUtils](TSharedPtr<FProfileChoice> Item, ESelectInfo::Type)
        {
            UStaticMeshComponent* Comp = WeakComp.Get();
            if (!bEditable || !IsValid(Comp) || !Item.IsValid())
                return;
            UStaticMesh* Mesh = Comp->GetStaticMesh();
            if (!IsValid(Mesh) || !Mesh->StaticMaterials.Num())
                return;
            TArray<uint32> Tags;
            P4ReadGroundTags(Comp, Tags);
            const auto* OldInfo = FindCollisionProfile(TCHAR_TO_UTF8(*Comp->GetCollisionProfileName().ToString()));
            const uint32 OldDefault = OldInfo ? OldInfo->DefaultTag : 0u;
            const auto* Info = FindCollisionProfile(TCHAR_TO_UTF8(*Item->Name.ToString()));
            const uint32 Fallback = (Info && Info->DefaultTag) ? Info->DefaultTag : P4SoilGroundTag;
            if (Tags.Num() != Mesh->StaticMaterials.Num())
                Tags.Init(Fallback, Mesh->StaticMaterials.Num());
            for (uint32& Tag : Tags)
                if (Tag == 0u || (Tag & kCategoryMask) == 0u || (OldDefault != 0u && Tag == OldDefault))
                    Tag = Fallback;
            FString Error;
            if (!P4SetComponentCollisionTags(Comp, Tags, Item->Name, Error))
                NotifyResult(Error, true);
            else if (const TSharedPtr<IPropertyUtilities> Utils = WeakUtils.Pin())
                Utils->ForceRefresh();
        })
        [
            SNew(STextBlock)
                .Font(IDetailLayoutBuilder::GetDetailFont())
                .Text_Lambda([WeakComp]()
                {
                    const UStaticMeshComponent* Comp = WeakComp.Get();
                    return FText::FromString(
                        IsValid(Comp) ? ProfileDisplayText(Comp->GetCollisionProfileName()) : TEXT("(Invalid)"));
                })
        ];
}

void ApplyAutoFillFromSlots(UStaticMeshComponent* Comp, TWeakPtr<IPropertyUtilities> WeakUtils)
{
    if (!IsValid(Comp) || !IsValid(Comp->GetStaticMesh()))
        return;
    UStaticMesh* Mesh = Comp->GetStaticMesh();
    TArray<uint32> Detected;
    int32 Matched = 0;
    P4AutoDetectMeshSlotTags(Mesh, Detected, Matched);
    if (Matched == 0)
    {
        NotifyResult(TEXT("No material slot names matched Pikmin 4 tag patterns (e.g. MI_Tag_G_Soil_cx, G_Grass, W_Rock)."),
            true);
        return;
    }
    TArray<uint32> Existing;
    P4ReadGroundTags(Comp, Existing);
    const auto* Info = FindCollisionProfile(TCHAR_TO_UTF8(*Comp->GetCollisionProfileName().ToString()));
    const uint32 Fallback = (Info && Info->DefaultTag) ? Info->DefaultTag : P4SoilGroundTag;
    TArray<uint32> Merged;
    Merged.SetNum(Mesh->StaticMaterials.Num());
    for (int32 Index = 0; Index < Merged.Num(); ++Index)
    {
        if (Index < Detected.Num() && Detected[Index] != 0u)
            Merged[Index] = Detected[Index];
        else if (Index < Existing.Num() && Existing[Index] != 0u)
            Merged[Index] = Existing[Index];
        else
            Merged[Index] = Fallback;
    }
    FString Error;
    if (!P4SetComponentCollisionTags(Comp, Merged, NAME_None, Error))
    {
        NotifyResult(Error, true);
        return;
    }
    NotifyResult(FString::Printf(TEXT("Auto-filled %d of %d material slot%s."), Matched, Merged.Num(),
                     Merged.Num() == 1 ? TEXT("") : TEXT("s")),
        false);
    if (const TSharedPtr<IPropertyUtilities> Utils = WeakUtils.Pin())
        Utils->ForceRefresh();
}

void SetSingleSlotTag(UStaticMeshComponent* Comp, int32 SlotIndex, uint32 NewTag)
{
    if (!IsValid(Comp) || !IsValid(Comp->GetStaticMesh()))
        return;
    UStaticMesh* Mesh = Comp->GetStaticMesh();
    if (SlotIndex < 0 || SlotIndex >= Mesh->StaticMaterials.Num())
        return;
    TArray<uint32> Tags;
    P4ReadGroundTags(Comp, Tags);
    if (Tags.Num() != Mesh->StaticMaterials.Num())
    {
        const auto* Info = FindCollisionProfile(TCHAR_TO_UTF8(*Comp->GetCollisionProfileName().ToString()));
        const uint32 Fallback = (Info && Info->DefaultTag) ? Info->DefaultTag : P4SoilGroundTag;
        Tags.Init(Fallback, Mesh->StaticMaterials.Num());
    }
    Tags[SlotIndex] = NewTag;
    FString Error;
    if (!P4SetComponentCollisionTags(Comp, Tags, NAME_None, Error))
        NotifyResult(Error, true);
}

// 1. IPropertyTypeCustomization on /Script/Engine.C4TerrainTagContainer
class FP4TerrainTagContainerCustomization final : public IPropertyTypeCustomization
{
public:
    static TSharedRef<IPropertyTypeCustomization> Make()
    {
        return MakeShared<FP4TerrainTagContainerCustomization>();
    }

    void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow,
        IPropertyTypeCustomizationUtils& CustomizationUtils) override
    {
        TArray<UObject*> Outers;
        PropertyHandle->GetOuterObjects(Outers);
        UStaticMeshComponent* Comp = Outers.Num() == 1 ? Cast<UStaticMeshComponent>(Outers[0]) : nullptr;
        const bool bIsOriginal = Comp && Comp->GetOwner() && P4Kadan::GameActorOf(Comp->GetOwner()) != nullptr;
        const TWeakObjectPtr<UStaticMeshComponent> WeakComp(Comp);
        const TWeakPtr<IPropertyUtilities> WeakUtils(CustomizationUtils.GetPropertyUtilities());

        HeaderRow.NameContent()[PropertyHandle->CreatePropertyNameWidget()]
            .ValueContent()
            .MinDesiredWidth(260.f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
                [
                    SNew(STextBlock)
                        .Font(IDetailLayoutBuilder::GetDetailFont())
                        .Text_Lambda([WeakComp]()
                        {
                            UStaticMeshComponent* C = WeakComp.Get();
                            if (!IsValid(C) || !IsValid(C->GetStaticMesh()))
                                return FText::FromString(TEXT("Assign a static mesh to configure slot tags"));
                            const int32 Slots = C->GetStaticMesh()->StaticMaterials.Num();
                            return FText::FromString(
                                FString::Printf(TEXT("%d material slot%s"), Slots, Slots == 1 ? TEXT("") : TEXT("s")));
                        })
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0, 0, 0)
                [
                    SNew(SButton)
                        .IsEnabled(IsValid(Comp) && !bIsOriginal)
                        .ToolTipText(FText::FromString(TEXT(
                            "Parse Pikmin 4 tag names from this mesh's material slots (e.g. MI_Tag_G_Soil_cx, G_Grass, W_Rock).")))
                        .Text(FText::FromString(TEXT("Auto-fill from slots")))
                        .OnClicked_Lambda([WeakComp, WeakUtils]()
                        {
                            ApplyAutoFillFromSlots(WeakComp.Get(), WeakUtils);
                            return FReply::Handled();
                        })
                ]
            ];
    }

    void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder,
        IPropertyTypeCustomizationUtils& CustomizationUtils) override
    {
        TArray<UObject*> Outers;
        PropertyHandle->GetOuterObjects(Outers);
        UStaticMeshComponent* Comp = Outers.Num() == 1 ? Cast<UStaticMeshComponent>(Outers[0]) : nullptr;
        if (!IsValid(Comp) || !IsValid(Comp->GetStaticMesh()))
            return;
        const bool bEditable = !(Comp->GetOwner() && P4Kadan::GameActorOf(Comp->GetOwner()) != nullptr);
        const TWeakObjectPtr<UStaticMeshComponent> WeakComp(Comp);
        UStaticMesh* Mesh = Comp->GetStaticMesh();

        for (int32 SlotIndex = 0; SlotIndex < Mesh->StaticMaterials.Num(); ++SlotIndex)
        {
            const FString SlotName = Mesh->StaticMaterials[SlotIndex].MaterialSlotName.ToString();
            const FString Label = SlotName.IsEmpty()
                ? FString::Printf(TEXT("Slot %d"), SlotIndex)
                : FString::Printf(TEXT("Slot %d (%s)"), SlotIndex, *SlotName);

            ChildBuilder.AddCustomRow(FText::FromString(Label))
                .NameContent()
                [
                    SNew(STextBlock)
                        .Font(IDetailLayoutBuilder::GetDetailFont())
                        .Text(FText::FromString(Label))
                ]
                .ValueContent()
                .MinDesiredWidth(340.f)
                [
                    SNew(SP4TerrainTagEditor)
                        .Editable(bEditable)
                        .GroundOnly(false)
                        .GetTag([WeakComp, SlotIndex]()
                        {
                            TArray<uint32> Tags;
                            if (UStaticMeshComponent* C = WeakComp.Get())
                                if (P4ReadGroundTags(C, Tags) && SlotIndex < Tags.Num())
                                    return Tags[SlotIndex];
                            return 0u;
                        })
                        .SetTag([WeakComp, SlotIndex](uint32 NewTag)
                        {
                            SetSingleSlotTag(WeakComp.Get(), SlotIndex, NewTag);
                        })
                ];
        }
    }
};

// 2. IDetailCustomization on /Script/Carrot4.StaticCollisionComponent
class FP4StaticCollisionComponentDetails final : public IDetailCustomization
{
public:
    static TSharedRef<IDetailCustomization> Make()
    {
        return MakeShared<FP4StaticCollisionComponentDetails>();
    }

    void CustomizeDetails(IDetailLayoutBuilder& Builder) override
    {
        TArray<TWeakObjectPtr<UObject>> Selected;
        Builder.GetObjectsBeingCustomized(Selected);
        UStaticMeshComponent* Comp = Selected.Num() == 1 ? Cast<UStaticMeshComponent>(Selected[0].Get()) : nullptr;
        if (!IsValid(Comp) || Comp->IsTemplate() || !P4IsStaticCollisionComponent(Comp))
            return;

        AActor* Owner = Comp->GetOwner();
        const bool bIsOriginal = Owner && P4Kadan::GameActorOf(Owner) != nullptr;
        const bool bCanRemove =
            !bIsOriginal && Owner && Comp->CreationMethod == EComponentCreationMethod::Instance;
        const TWeakObjectPtr<UStaticMeshComponent> WeakComp(Comp);
        const TWeakPtr<IPropertyUtilities> WeakUtils(Builder.GetPropertyUtilities());

        IDetailCategoryBuilder& Category = Builder.EditCategory(
            TEXT("Pikmin 4 Collision"), FText::FromString(TEXT("Pikmin 4 Collision")), ECategoryPriority::Important);

        Category.AddCustomRow(FText::FromString(TEXT("Collision Profile")))
            .NameContent()
            [
                SNew(STextBlock)
                    .Font(IDetailLayoutBuilder::GetDetailFont())
                    .Text(FText::FromString(TEXT("Collision Profile")))
            ]
            .ValueContent()
            .MinDesiredWidth(280.f)
            [
                MakeProfileCombo(WeakComp, !bIsOriginal, WeakUtils)
            ];

        TSharedRef<IPropertyHandle> ContainerHandle =
            Builder.GetProperty(TEXT("C4TerrainTagContainer"), Comp->GetClass());
        if (ContainerHandle->IsValidHandle())
            Category.AddProperty(ContainerHandle);

        if (bCanRemove)
        {
            Category.AddCustomRow(FText::FromString(TEXT("Remove Collision Component")))
                .ValueContent()
                [
                    SNew(SButton)
                        .Text(FText::FromString(TEXT("Remove Collision Component")))
                        .OnClicked_Lambda([WeakComp, WeakUtils]()
                        {
                            FString Error;
                            if (!P4RemoveCreatorCollisionComponent(WeakComp.Get(), Error))
                                NotifyResult(Error, true);
                            else if (const TSharedPtr<IPropertyUtilities> Utils = WeakUtils.Pin())
                                Utils->ForceRefresh();
                            return FReply::Handled();
                        })
                ];
        }
    }
};

// 3. IDetailCustomization on StaticMeshActor (chains prior layout)
class FP4StaticMeshActorCollisionDetails final : public IDetailCustomization
{
public:
    static TSharedRef<IDetailCustomization> Make()
    {
        return MakeShared<FP4StaticMeshActorCollisionDetails>();
    }

    void CustomizeDetails(IDetailLayoutBuilder& Builder) override
    {
        if (PreviousStaticMeshActorLayout.IsBound())
        {
            Prior = PreviousStaticMeshActorLayout.Execute();
            Prior->CustomizeDetails(Builder);
        }

        TArray<TWeakObjectPtr<UObject>> Selected;
        Builder.GetObjectsBeingCustomized(Selected);
        AStaticMeshActor* Actor = Selected.Num() == 1 ? Cast<AStaticMeshActor>(Selected[0].Get()) : nullptr;
        if (!IsValid(Actor) || Actor->IsTemplate() || !Actor->GetLevel() || P4IsGameplayActor(Actor) ||
            P4Kadan::GameActorOf(Actor))
            return;

        TInlineComponentArray<UStaticMeshComponent*> AllMeshes(Actor);
        UStaticMeshComponent* Visual = nullptr;
        TArray<UStaticMeshComponent*> Collisions;
        for (UStaticMeshComponent* Part : AllMeshes)
        {
            if (!IsValid(Part))
                continue;
            if (P4IsStaticCollisionComponent(Part))
                Collisions.Add(Part);
            else if (!Visual && Part->GetClass() == UStaticMeshComponent::StaticClass())
                Visual = Part;
        }

        const TWeakObjectPtr<AStaticMeshActor> WeakActor(Actor);
        const TWeakObjectPtr<UStaticMeshComponent> WeakVisual(Visual);
        const TWeakPtr<IPropertyUtilities> WeakUtils(Builder.GetPropertyUtilities());

        IDetailCategoryBuilder& Category = Builder.EditCategory(
            TEXT("Pikmin 4 Collision"), FText::FromString(TEXT("Pikmin 4 Collision")), ECategoryPriority::Important);

        // Visual camera dither toggle (CP_Dither)
        if (IsValid(Visual))
        {
            Category.AddCustomRow(FText::FromString(TEXT("Camera Dither CP_Dither")))
                .NameContent()
                [
                    SNew(STextBlock)
                        .Font(IDetailLayoutBuilder::GetDetailFont())
                        .ToolTipText(FText::FromString(TEXT(
                            "Apply CP_Dither to the visible mesh so it fades out when blocking the player camera.")))
                        .Text(FText::FromString(TEXT("Camera Dither (CP_Dither)")))
                ]
                .ValueContent()
                [
                    SNew(SCheckBox)
                        .IsChecked_Lambda([WeakVisual]()
                        {
                            const UStaticMeshComponent* Vis = WeakVisual.Get();
                            return (IsValid(Vis) && Vis->GetCollisionProfileName() == FName(TEXT("CP_Dither")))
                                ? ECheckBoxState::Checked
                                : ECheckBoxState::Unchecked;
                        })
                        .OnCheckStateChanged_Lambda([WeakVisual](ECheckBoxState NewState)
                        {
                            FString Error;
                            if (!P4SetCreatorVisualDither(
                                    WeakVisual.Get(), NewState == ECheckBoxState::Checked, Error))
                                NotifyResult(Error, true);
                        })
                ];
        }

        // Quick-add buttons for common Pikmin 4 collision components
        auto AddCollisionButton = [WeakActor, WeakUtils](const TCHAR* Label, const TCHAR* Tip, FName Profile)
        {
            return SNew(SButton)
                .ToolTipText(FText::FromString(Tip))
                .Text(FText::FromString(Label))
                .OnClicked_Lambda([WeakActor, WeakUtils, Profile]()
                {
                    AStaticMeshActor* A = WeakActor.Get();
                    if (!IsValid(A))
                        return FReply::Handled();
                    UStaticMeshComponent* Created = nullptr;
                    FString Error;
                    if (!P4AttachCreatorCollisionComponent(A, nullptr, Profile, {}, Created, Error))
                        NotifyResult(Error, true);
                    else if (const TSharedPtr<IPropertyUtilities> Utils = WeakUtils.Pin())
                        Utils->ForceRefresh();
                    return FReply::Handled();
                });
        };

        Category.AddCustomRow(FText::FromString(TEXT("Add Collision Component")))
            .NameContent()
            [
                SNew(STextBlock)
                    .Font(IDetailLayoutBuilder::GetDetailFont())
                    .Text(FText::FromString(TEXT("Add Collision")))
            ]
            .ValueContent()
            .MinDesiredWidth(320.f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
                [
                    AddCollisionButton(TEXT("+ Terrain"),
                        TEXT("Add hidden CP_Terrain StaticCollisionComponent using this mesh (auto-detects MI_Tag_* slots)."),
                        FName(TEXT("CP_Terrain")))
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
                [
                    AddCollisionButton(TEXT("+ Drone Wall"),
                        TEXT("Add hidden CP_DroneWall StaticCollisionComponent (query-only camera/cursor boundary)."),
                        FName(TEXT("CP_DroneWall")))
                ]
                + SHorizontalBox::Slot().AutoWidth()
                [
                    AddCollisionButton(TEXT("+ Ignore Pikmin"),
                        TEXT("Add hidden CP_TerrainIgnorePikmin StaticCollisionComponent (blocks captains/Oatchi, allows Pikmin)."),
                        FName(TEXT("CP_TerrainIgnorePikmin")))
                ]
            ];

        // Per-component inline controls (separate collision mesh picker, profile, per-slot tags, remove)
        for (int32 CompIndex = 0; CompIndex < Collisions.Num(); ++CompIndex)
        {
            UStaticMeshComponent* Comp = Collisions[CompIndex];
            const TWeakObjectPtr<UStaticMeshComponent> WeakComp(Comp);
            const FName GroupId(*FString::Printf(TEXT("P4Col_%d_%s"), CompIndex, *Comp->GetName()));
            const FText GroupTitle = FText::FromString(
                FString::Printf(TEXT("%s (%s)"), *Comp->GetName(), *Comp->GetCollisionProfileName().ToString()));
            IDetailGroup& Group = Category.AddGroup(GroupId, GroupTitle, false, true);

            // Collision Mesh picker (enables separate simplified collision mesh workflow!)
            Group.AddWidgetRow()
                .NameContent()
                [
                    SNew(STextBlock)
                        .Font(IDetailLayoutBuilder::GetDetailFont())
                        .ToolTipText(FText::FromString(TEXT(
                            "Static mesh used for Pikmin 4 collision. Pick a separate simplified COL_* mesh or reuse the visual mesh.")))
                        .Text(FText::FromString(TEXT("Collision Mesh")))
                ]
                .ValueContent()
                .MinDesiredWidth(280.f)
                [
                    SNew(SObjectPropertyEntryBox)
                        .AllowedClass(UStaticMesh::StaticClass())
                        .DisplayUseSelected(true)
                        .DisplayBrowse(true)
                        .ObjectPath_Lambda([WeakComp]()
                        {
                            const UStaticMeshComponent* C = WeakComp.Get();
                            return (IsValid(C) && IsValid(C->GetStaticMesh())) ? C->GetStaticMesh()->GetPathName()
                                                                                : FString();
                        })
                        .OnObjectChanged_Lambda([WeakComp, WeakUtils](const FAssetData& Data)
                        {
                            UStaticMesh* Mesh = Cast<UStaticMesh>(Data.GetAsset());
                            if (!Mesh)
                                return;
                            FString Error;
                            if (!P4SetComponentCollisionMesh(WeakComp.Get(), Mesh, Error))
                                NotifyResult(Error, true);
                            else if (const TSharedPtr<IPropertyUtilities> Utils = WeakUtils.Pin())
                                Utils->ForceRefresh();
                        })
                ];

            // Collision Profile dropdown
            Group.AddWidgetRow()
                .NameContent()
                [
                    SNew(STextBlock)
                        .Font(IDetailLayoutBuilder::GetDetailFont())
                        .Text(FText::FromString(TEXT("Collision Profile")))
                ]
                .ValueContent()
                .MinDesiredWidth(280.f)
                [
                    MakeProfileCombo(WeakComp, true, WeakUtils)
                ];

            // Auto-fill & Remove row
            Group.AddWidgetRow()
                .NameContent()
                [
                    SNew(STextBlock)
                        .Font(IDetailLayoutBuilder::GetDetailFont())
                        .Text(FText::FromString(TEXT("Actions")))
                ]
                .ValueContent()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
                    [
                        SNew(SButton)
                            .Text(FText::FromString(TEXT("Auto-fill from slots")))
                            .OnClicked_Lambda([WeakComp, WeakUtils]()
                            {
                                ApplyAutoFillFromSlots(WeakComp.Get(), WeakUtils);
                                return FReply::Handled();
                            })
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton)
                            .IsEnabled(Comp->CreationMethod == EComponentCreationMethod::Instance)
                            .Text(FText::FromString(TEXT("Remove")))
                            .OnClicked_Lambda([WeakComp, WeakUtils]()
                            {
                                FString Error;
                                if (!P4RemoveCreatorCollisionComponent(WeakComp.Get(), Error))
                                    NotifyResult(Error, true);
                                else if (const TSharedPtr<IPropertyUtilities> Utils = WeakUtils.Pin())
                                    Utils->ForceRefresh();
                                return FReply::Handled();
                            })
                    ]
                ];

            // Per-slot terrain tags
            if (UStaticMesh* Mesh = Comp->GetStaticMesh())
            {
                for (int32 SlotIndex = 0; SlotIndex < Mesh->StaticMaterials.Num(); ++SlotIndex)
                {
                    const FString SlotName = Mesh->StaticMaterials[SlotIndex].MaterialSlotName.ToString();
                    const FString Label = SlotName.IsEmpty()
                        ? FString::Printf(TEXT("Slot %d"), SlotIndex)
                        : FString::Printf(TEXT("Slot %d (%s)"), SlotIndex, *SlotName);
                    Group.AddWidgetRow()
                        .NameContent()
                        [
                            SNew(STextBlock)
                                .Font(IDetailLayoutBuilder::GetDetailFont())
                                .Text(FText::FromString(Label))
                        ]
                        .ValueContent()
                        .MinDesiredWidth(340.f)
                        [
                            SNew(SP4TerrainTagEditor)
                                .Editable(true)
                                .GroundOnly(false)
                                .GetTag([WeakComp, SlotIndex]()
                                {
                                    TArray<uint32> Tags;
                                    if (UStaticMeshComponent* C = WeakComp.Get())
                                        if (P4ReadGroundTags(C, Tags) && SlotIndex < Tags.Num())
                                            return Tags[SlotIndex];
                                    return 0u;
                                })
                                .SetTag([WeakComp, SlotIndex](uint32 NewTag)
                                {
                                    SetSingleSlotTag(WeakComp.Get(), SlotIndex, NewTag);
                                })
                        ];
                }
            }
        }
    }

private:
    TSharedPtr<IDetailCustomization> Prior;
};

// 4. IDetailCustomization on LandscapeProxy (chains prior layout)
class FP4LandscapeCollisionDetails final : public IDetailCustomization
{
public:
    static TSharedRef<IDetailCustomization> Make()
    {
        return MakeShared<FP4LandscapeCollisionDetails>();
    }

    void CustomizeDetails(IDetailLayoutBuilder& Builder) override
    {
        if (PreviousLandscapeLayout.IsBound())
        {
            Prior = PreviousLandscapeLayout.Execute();
            Prior->CustomizeDetails(Builder);
        }

        TArray<TWeakObjectPtr<UObject>> Selected;
        Builder.GetObjectsBeingCustomized(Selected);
        ALandscapeProxy* Landscape = Selected.Num() == 1 ? Cast<ALandscapeProxy>(Selected[0].Get()) : nullptr;
        if (!IsValid(Landscape) || Landscape->IsTemplate() || !Landscape->GetLevel() ||
            P4Kadan::GameActorOf(Landscape))
            return;

        const TWeakObjectPtr<ALandscapeProxy> WeakLandscape(Landscape);
        IDetailCategoryBuilder& Category = Builder.EditCategory(
            TEXT("Pikmin 4 Collision"), FText::FromString(TEXT("Pikmin 4 Collision")), ECategoryPriority::Important);

        Category.AddCustomRow(FText::FromString(TEXT("Landscape Ground Tag")))
            .NameContent()
            [
                SNew(STextBlock)
                    .Font(IDetailLayoutBuilder::GetDetailFont())
                    .Text(FText::FromString(TEXT("Ground Surface Tag")))
            ]
            .ValueContent()
            .MinDesiredWidth(340.f)
            [
                SNew(SP4TerrainTagEditor)
                    .Editable(true)
                    .GroundOnly(true)
                    .GetTag([WeakLandscape]()
                    {
                        TArray<uint32> Tags;
                        if (ALandscapeProxy* L = WeakLandscape.Get())
                            if (P4ReadLandscapeTags(L, Tags) && Tags.Num() > 0)
                                return Tags[0];
                        return P4SoilGroundTag;
                    })
                    .SetTag([WeakLandscape](uint32 NewTag)
                    {
                        FString Error;
                        if (!P4SetLandscapeTags(WeakLandscape.Get(), TArray<uint32>{NewTag}, Error))
                            NotifyResult(Error, true);
                    })
            ];
    }

private:
    TSharedPtr<IDetailCustomization> Prior;
};
} // namespace

void P4RegisterCollisionDetails()
{
    if (bRegistered)
        return;
    // Load Unreal's standard detail layouts first so we chain them cleanly instead of replacing them.
    FModuleManager::LoadModuleChecked<IModuleInterface>(TEXT("DetailCustomizations"));
    FPropertyEditorModule& Editor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));

    if (const auto* PriorMesh = Editor.GetClassNameToDetailLayoutNameMap().Find(StaticMeshActorClassName))
        PreviousStaticMeshActorLayout = PriorMesh->DetailLayoutDelegate;
    if (const auto* PriorLand = Editor.GetClassNameToDetailLayoutNameMap().Find(LandscapeProxyClassName))
        PreviousLandscapeLayout = PriorLand->DetailLayoutDelegate;

    Editor.RegisterCustomPropertyTypeLayout(
        ContainerStructName, FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FP4TerrainTagContainerCustomization::Make));
    Editor.RegisterCustomClassLayout(
        StaticCollisionClassName, FOnGetDetailCustomizationInstance::CreateStatic(&FP4StaticCollisionComponentDetails::Make));
    Editor.RegisterCustomClassLayout(
        StaticMeshActorClassName, FOnGetDetailCustomizationInstance::CreateStatic(&FP4StaticMeshActorCollisionDetails::Make));
    Editor.RegisterCustomClassLayout(
        LandscapeProxyClassName, FOnGetDetailCustomizationInstance::CreateStatic(&FP4LandscapeCollisionDetails::Make));

    Editor.NotifyCustomizationModuleChanged();
    bRegistered = true;
}

void P4UnregisterCollisionDetails()
{
    if (!bRegistered)
        return;
    if (FPropertyEditorModule* Editor = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
    {
        Editor->UnregisterCustomPropertyTypeLayout(ContainerStructName);
        Editor->UnregisterCustomClassLayout(StaticCollisionClassName);
        Editor->UnregisterCustomClassLayout(StaticMeshActorClassName);
        Editor->UnregisterCustomClassLayout(LandscapeProxyClassName);
        if (PreviousStaticMeshActorLayout.IsBound() && FModuleManager::Get().IsModuleLoaded(TEXT("DetailCustomizations")))
            Editor->RegisterCustomClassLayout(StaticMeshActorClassName, PreviousStaticMeshActorLayout);
        if (PreviousLandscapeLayout.IsBound() && FModuleManager::Get().IsModuleLoaded(TEXT("DetailCustomizations")))
            Editor->RegisterCustomClassLayout(LandscapeProxyClassName, PreviousLandscapeLayout);
    }
    PreviousStaticMeshActorLayout.Unbind();
    PreviousLandscapeLayout.Unbind();
    bRegistered = false;
}
