// Native UE4 FComponentVisualizer registrations for Pikmin 4 enemy Territory cylinders
// and GroupDropManager GroupingRadius spheres.
#include "P4GameplayVisualizers.h"
#include "ComponentVisualizer.h"
#include "Components/ActorComponent.h"
#include "Editor/UnrealEdEngine.h"
#include "GameFramework/Actor.h"
#include "SceneManagement.h"
#include "UObject/UnrealType.h"
#include "UnrealEdGlobals.h"

namespace
{
const FName TekiAIComponentName(TEXT("TekiAIComponent"));
const FName GroupDropManagerComponentName(TEXT("GroupDropManagerComponent"));
bool bRegistered = false;

bool ReadFloatField(const UStruct* Struct, const void* Container, const TCHAR* Name, float& Out)
{
    if (const FFloatProperty* Prop = FindFProperty<FFloatProperty>(Struct, Name))
    {
        Out = Prop->GetPropertyValue_InContainer(Container);
        return true;
    }
    return false;
}

bool ReadVectorField(const UStruct* Struct, const void* Container, const TCHAR* Name, FVector& Out)
{
    if (const FStructProperty* Prop = FindFProperty<FStructProperty>(Struct, Name))
    {
        if (Prop->Struct == TBaseStructure<FVector>::Get())
        {
            Out = *Prop->ContainerPtrToValuePtr<FVector>(Container);
            return true;
        }
    }
    return false;
}

int64 ReadEnumField(const UStruct* Struct, const void* Container, const TCHAR* Name, int64 DefaultValue)
{
    if (const FProperty* Prop = FindFProperty<FProperty>(Struct, Name))
    {
        if (const FEnumProperty* EnumProp = CastField<FEnumProperty>(Prop))
            return EnumProp->GetUnderlyingProperty()->GetSignedIntPropertyValue(
                Prop->ContainerPtrToValuePtr<void>(Container));
        if (const FByteProperty* ByteProp = CastField<FByteProperty>(Prop))
            return ByteProp->GetPropertyValue_InContainer(Container);
    }
    return DefaultValue;
}

class FP4TekiTerritoryVisualizer final : public FComponentVisualizer
{
public:
    void DrawVisualization(
        const UActorComponent* Component, const FSceneView* View, FPrimitiveDrawInterface* PDI) override
    {
        if (!PDI)
            return;
        FVector WorldCenter = FVector::ZeroVector;
        float Radius = 0.f;
        float HalfHeight = 0.f;
        if (!P4ReadTekiTerritory(Component, WorldCenter, Radius, HalfHeight))
            return;

        const FLinearColor Color(1.0f, 0.55f, 0.1f);
        if (HalfHeight > 1.f)
        {
            DrawWireCylinder(PDI, WorldCenter, FVector::ForwardVector, FVector::RightVector, FVector::UpVector, Color,
                Radius, HalfHeight, 24, SDPG_World, 2.0f);
            DrawCircle(PDI, WorldCenter, FVector::ForwardVector, FVector::RightVector, Color, Radius, 32, SDPG_World,
                1.25f);
        }
        else
        {
            DrawCircle(
                PDI, WorldCenter, FVector::ForwardVector, FVector::RightVector, Color, Radius, 32, SDPG_World, 2.0f);
        }
    }
};

class FP4GroupDropManagerVisualizer final : public FComponentVisualizer
{
public:
    void DrawVisualization(
        const UActorComponent* Component, const FSceneView* View, FPrimitiveDrawInterface* PDI) override
    {
        if (!PDI)
            return;
        FVector WorldCenter = FVector::ZeroVector;
        float Radius = 0.f;
        if (!P4ReadGroupDropRadius(Component, WorldCenter, Radius))
            return;

        const FLinearColor SphereColor(0.15f, 0.85f, 1.0f);
        const FLinearColor RingColor(0.4f, 0.95f, 1.0f);
        DrawWireSphere(PDI, WorldCenter, SphereColor, Radius, 24, SDPG_World, 1.5f);
        DrawCircle(
            PDI, WorldCenter, FVector::ForwardVector, FVector::RightVector, RingColor, Radius, 32, SDPG_World, 2.5f);
    }
};
} // namespace

bool P4ReadTekiTerritory(
    const UActorComponent* Component, FVector& OutWorldCenter, float& OutRadius, float& OutHalfHeight)
{
    if (!IsValid(Component))
        return false;
    const AActor* Owner = Component->GetOwner();
    if (!IsValid(Owner))
        return false;

    const UStruct* TerritoryStruct = nullptr;
    const void* TerritoryPtr = nullptr;

    if (const FStructProperty* ParamProp = FindFProperty<FStructProperty>(Component->GetClass(), TEXT("TekiAIParameter")))
    {
        const void* ParamPtr = ParamProp->ContainerPtrToValuePtr<void>(Component);
        if (const FStructProperty* TProp = FindFProperty<FStructProperty>(ParamProp->Struct, TEXT("Territory")))
        {
            TerritoryStruct = TProp->Struct;
            TerritoryPtr = TProp->ContainerPtrToValuePtr<void>(ParamPtr);
        }
    }
    if (!TerritoryPtr)
    {
        if (const FBoolProperty* EnabledProp =
                FindFProperty<FBoolProperty>(Component->GetClass(), TEXT("IsTerritorySetting")))
        {
            if (!EnabledProp->GetPropertyValue_InContainer(Component))
                return false;
        }
        if (const FStructProperty* TProp = FindFProperty<FStructProperty>(Component->GetClass(), TEXT("Territory")))
        {
            TerritoryStruct = TProp->Struct;
            TerritoryPtr = TProp->ContainerPtrToValuePtr<void>(Component);
        }
    }
    if (!TerritoryStruct || !TerritoryPtr)
        return false;

    float Radius = 0.f;
    if (!ReadFloatField(TerritoryStruct, TerritoryPtr, TEXT("Radius"), Radius) || !FMath::IsFinite(Radius) ||
        Radius <= 0.f)
        return false;

    float HalfHeight = 0.f;
    ReadFloatField(TerritoryStruct, TerritoryPtr, TEXT("HalfHeight"), HalfHeight);
    if (!FMath::IsFinite(HalfHeight) || HalfHeight < 0.f)
        HalfHeight = 0.f;

    FVector LocalCenter = FVector::ZeroVector;
    ReadVectorField(TerritoryStruct, TerritoryPtr, TEXT("Center"), LocalCenter);

    // ESearchAreaSearchType: 0 = LocationDirZ (world-aligned offset), 1 = Matrix (actor-rotated offset).
    const int64 SearchType = ReadEnumField(TerritoryStruct, TerritoryPtr, TEXT("SearchType"), 0);
    OutWorldCenter = (SearchType == 1) ? Owner->GetActorTransform().TransformPositionNoScale(LocalCenter)
                                       : (Owner->GetActorLocation() + LocalCenter);
    OutRadius = Radius;
    OutHalfHeight = HalfHeight;
    return true;
}

bool P4ReadGroupDropRadius(const UActorComponent* Component, FVector& OutWorldCenter, float& OutRadius)
{
    if (!IsValid(Component))
        return false;
    const AActor* Owner = Component->GetOwner();
    if (!IsValid(Owner))
        return false;

    const FStructProperty* ParamProp =
        FindFProperty<FStructProperty>(Component->GetClass(), TEXT("GroupDropManagerAIParameter"));
    if (!ParamProp)
        return false;

    const void* ParamPtr = ParamProp->ContainerPtrToValuePtr<void>(Component);
    float Radius = 0.f;
    if (!ReadFloatField(ParamProp->Struct, ParamPtr, TEXT("GroupingRadius"), Radius) || !FMath::IsFinite(Radius) ||
        Radius <= 0.f)
        return false;

    OutWorldCenter = Owner->GetActorLocation();
    OutRadius = Radius;
    return true;
}

void P4RegisterGameplayVisualizers()
{
    if (bRegistered || !GUnrealEd)
        return;

    TSharedPtr<FComponentVisualizer> TekiVis = MakeShared<FP4TekiTerritoryVisualizer>();
    GUnrealEd->RegisterComponentVisualizer(TekiAIComponentName, TekiVis);
    TekiVis->OnRegister();

    TSharedPtr<FComponentVisualizer> GroupDropVis = MakeShared<FP4GroupDropManagerVisualizer>();
    GUnrealEd->RegisterComponentVisualizer(GroupDropManagerComponentName, GroupDropVis);
    GroupDropVis->OnRegister();

    bRegistered = true;
}

void P4UnregisterGameplayVisualizers()
{
    if (!bRegistered)
        return;
    if (GUnrealEd)
    {
        GUnrealEd->UnregisterComponentVisualizer(TekiAIComponentName);
        GUnrealEd->UnregisterComponentVisualizer(GroupDropManagerComponentName);
    }
    bRegistered = false;
}
