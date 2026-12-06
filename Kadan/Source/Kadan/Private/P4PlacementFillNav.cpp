// Fillers of placement row blobs (P4PlacementFillers.h): places and nav links.
#include "P4PlacementFillers.h"
#include "P4MapKitCore/placeable_preview.h"
#include "AI/Navigation/NavLinkDefinition.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/PrimitiveComponent.h"
#include "NavLinkComponent.h"

namespace P4PlacementDetail
{
namespace
{
void SetVec(P::Value& Out, const FVector& V)
{
    for (int32 I = 0; I < 3; ++I)
        Out.Words[I] = P::Value::FloatBits(V[I]);
}

void SetQuat(P::Value& Out, const FQuat& Q)
{
    const float Words[] = {Q.X, Q.Y, Q.Z, Q.W};
    for (int32 I = 0; I < 4; ++I)
        Out.Words[I] = P::Value::FloatBits(Words[I]);
}

USceneComponent* SceneOf(UActorComponent* Component)
{
    return Cast<USceneComponent>(Component);
}

FString Wanted(const P::Field& Field)
{
    FString Out = Wide(Field.FillClass);
    if (!Field.FillTag.empty())
        Out += (Out.IsEmpty() ? TEXT("") : TEXT(" ")) + FString(TEXT("tagged ")) + Wide(Field.FillTag);
    if (!Field.FillName.empty())
        Out += (Out.IsEmpty() ? TEXT("") : TEXT(" ")) + FString(TEXT("named ")) + Wide(Field.FillName);
    return Out.IsEmpty() ? FString(TEXT("component")) : Out;
}

// The first of the actor's matching components (AActor::GetComponentByClass, or the first of GetComponents), or the
// last (a loop over GetComponents that keeps the last match), as a scene component.
USceneComponent* SceneComponentFor(AActor* Actor, const P::Field& Field, bool Last, FString& Error)
{
    const TArray<UActorComponent*> Found = ComponentsFor(Actor, Field);
    if (Found.Num() == 0)
    {
        Error = FString::Printf(TEXT("the actor has no %s"), *Wanted(Field));
        return nullptr;
    }
    USceneComponent* Scene = SceneOf(Last ? Found.Last() : Found[0]);
    if (!Scene)
        Error = FString::Printf(TEXT("the actor's %s is not a scene component"), *Wanted(Field));
    return Scene;
}

// One of a nav link component's links, as the game's serializer writes it: the members the item type names, in its
// order (NavLink: all of them; NavLinkEnds: the two ends, the direction and the snap height flag). SupportsAgentBits
// is the link's deprecated agent bits (FNavigationLinkBase::SupportedAgentsBits), which is what the game writes.
bool LinkValue(const FNavigationLink& Link, const P::Type& Item, P::Value& Out, FString& Error)
{
    Out = P::EmptyOf(Item, P::RowVersion);
    for (auto& Member : Out.Members)
    {
        const std::string& Name = Member.first;
        P::Value& V = Member.second;
        if (Name == "Left")
            SetVec(V, Link.Left);
        else if (Name == "Right")
            SetVec(V, Link.Right);
        else if (Name == "LeftProjectHeight")
            V.SetFloat(Link.LeftProjectHeight);
        else if (Name == "MaxFallDownLength")
            V.SetFloat(Link.MaxFallDownLength);
        else if (Name == "Direction")
            V.Bits = uint8(Link.Direction.GetValue());
        else if (Name == "SnapRadius")
            V.SetFloat(Link.SnapRadius);
        else if (Name == "SnapHeight")
            V.SetFloat(Link.SnapHeight);
        else if (Name == "SupportsAgentBits")
            V.Bits = Link.SupportedAgentsBits;
        else if (Name == "bUseSnapHeight")
            V.Bits = Link.bUseSnapHeight ? 1 : 0;
        else if (Name == "bSnapToCheapestArea")
            V.Bits = Link.bSnapToCheapestArea ? 1 : 0;
        else
        {
            Error = Wide(Name) + TEXT(" is not a member of a nav link");
            return false;
        }
    }
    return true;
}

bool LinksValue(const UNavLinkComponent* Component, const P::Type& Array, P::Value& Out, FString& Error)
{
    if (!Array.Item)
    {
        Error = TEXT("not an array of links");
        return false;
    }
    Out.Items.clear();
    for (const FNavigationLink& Link : Component->Links)
    {
        P::Value Item;
        if (!LinkValue(Link, *Array.Item, Item, Error))
            return false;
        Out.Items.push_back(std::move(Item));
    }
    return true;
}

// world_location: the world location of the actor's first component of the class / tag / name (the game reads its
// component-to-world translation); the field is not there when the actor has none.
bool WorldLocation(const FFillView& From, UObject*, const P::Field& Field, P::Value& Out, FString& Error)
{
    USceneComponent* Scene = SceneComponentFor(From.Actor, Field, false, Error);
    if (!Scene)
        return false;
    SetVec(Out, From.World(Scene).GetLocation());
    return true;
}

// world_location_or_zero: the same, and the zero vector when the actor has no such component (a fence without its
// sound emitter).
bool WorldLocationOrZero(const FFillView& From, UObject*, const P::Field& Field, P::Value& Out, FString& Error)
{
    const TArray<UActorComponent*> Found = ComponentsFor(From.Actor, Field);
    if (Found.Num() == 0)
    {
        SetVec(Out, FVector::ZeroVector);
        return true;
    }
    USceneComponent* Scene = SceneOf(Found[0]);
    if (!Scene)
    {
        Error = FString::Printf(TEXT("the actor's %s is not a scene component"), *Wanted(Field));
        return false;
    }
    SetVec(Out, From.World(Scene).GetLocation());
    return true;
}

// relative_location: the relative location of the last of the actor's components of the class / tag / name.
bool RelativeLocation(const FFillView& From, UObject*, const P::Field& Field, P::Value& Out, FString& Error)
{
    USceneComponent* Scene = SceneComponentFor(From.Actor, Field, true, Error);
    if (!Scene)
        return false;
    const USceneComponent* Own = Cast<USceneComponent>(From.Values(Scene));
    SetVec(Out, (Own ? Own : Scene)->GetRelativeLocation());
    return true;
}

// nav_links: the links of the actor's first nav link component (of the class / tag / name), as stored: the points are
// the component's own, not moved into the world.
bool NavLinks(const FFillView& From, UObject*, const P::Field& Field, P::Value& Out, FString& Error)
{
    const TArray<UActorComponent*> Found = ComponentsFor(From.Actor, Field);
    if (Found.Num() == 0)
    {
        Error = FString::Printf(TEXT("the actor has no %s"), *Wanted(Field));
        return false;
    }
    const UNavLinkComponent* Links = Cast<UNavLinkComponent>(From.Values(Found[0]));
    if (!Links)
    {
        Error = FString::Printf(TEXT("the actor's %s is not a nav link component"), *Wanted(Field));
        return false;
    }
    return LinksValue(Links, *Field.Of, Out, Error);
}

// nav_link_place: the last of the actor's components with the tag, a nav link component: its world location, then its
// links (the item type's members of each).
bool NavLinkPlace(const FFillView& From, UObject*, const P::Field& Field, P::Value& Out, FString& Error)
{
    USceneComponent* Scene = SceneComponentFor(From.Actor, Field, true, Error);
    if (!Scene)
        return false;
    const UNavLinkComponent* Links = Cast<UNavLinkComponent>(From.Values(Scene));
    P::Value* Location = Out.Find("Location");
    P::Value* Items = Out.Find("Links");
    const P::Type* ItemsType = nullptr;
    for (const auto& Member : Field.Of->Members)
        if (Member.Name == "Links")
            ItemsType = Member.Of;
    if (!Links || !Location || !Items || !ItemsType)
    {
        Error = !Links ? FString::Printf(TEXT("the actor's %s is not a nav link component"), *Wanted(Field))
                       : FString(TEXT("not a place with links"));
        return false;
    }
    SetVec(*Location, From.World(Scene).GetLocation());
    return LinksValue(Links, *ItemsType, *Items, Error);
}

// box_relative: the first of the actor's box components of the class / tag / name: its relative transform (rotation,
// location, scale) and its extent scaled by its world scale (UBoxComponent::GetScaledBoxExtent).
bool BoxRelative(const FFillView& From, UObject*, const P::Field& Field, P::Value& Out, FString& Error)
{
    USceneComponent* Scene = SceneComponentFor(From.Actor, Field, false, Error);
    if (!Scene)
        return false;
    const UBoxComponent* Box = Cast<UBoxComponent>(From.Values(Scene));
    P::Value* Rotation = Out.Find("Rotation");
    P::Value* Translation = Out.Find("Translation");
    P::Value* Scale = Out.Find("Scale3D");
    P::Value* Extent = Out.Find("BoxExtent");
    if (!Box || !Rotation || !Translation || !Scale || !Extent)
    {
        Error = !Box ? FString::Printf(TEXT("the actor's %s is not a box component"), *Wanted(Field))
                     : FString(TEXT("not a box"));
        return false;
    }
    const FTransform Relative = Box->GetRelativeTransform();
    SetQuat(*Rotation, Relative.GetRotation());
    SetVec(*Translation, Relative.GetTranslation());
    SetVec(*Scale, Relative.GetScale3D());
    SetVec(*Extent, Box->GetUnscaledBoxExtent() * From.World(Scene).GetScale3D());
    return true;
}

// nav_link_first_right: the Right point of the first link of the actor's first nav link component
// (CirculatorAIComponent 0x01450c20).
bool NavLinkFirstRight(const FFillView& From, UObject*, const P::Field& Field, P::Value& Out, FString& Error)
{
    const TArray<UActorComponent*> Found = ComponentsFor(From.Actor, Field);
    if (Found.Num() == 0)
    {
        Error = FString::Printf(TEXT("the actor has no %s"), *Wanted(Field));
        return false;
    }
    const UNavLinkComponent* Links = Cast<UNavLinkComponent>(From.Values(Found[0]));
    if (!Links || Links->Links.Num() < 1)
    {
        Error = !Links ? FString::Printf(TEXT("the actor's %s is not a nav link component"), *Wanted(Field))
                       : FString::Printf(TEXT("the actor's %s has no nav links"), *Wanted(Field));
        return false;
    }
    SetVec(Out, Links->Links[0].Right);
    return true;
}

// world_transform: the world transform (rotation quat, translation, scale) of the actor's first matching scene
// component (WasurenagusaAIComponent 0x01561cd0, OoAshibaKinokoAIComponent 0x01473c20).
bool WorldTransform(const FFillView& From, UObject*, const P::Field& Field, P::Value& Out, FString& Error)
{
    USceneComponent* Scene = SceneComponentFor(From.Actor, Field, false, Error);
    if (!Scene)
        return false;
    P::Value* Rotation = Out.Find("Rotation");
    P::Value* Translation = Out.Find("Translation");
    P::Value* Scale = Out.Find("Scale3D");
    if (!Rotation || !Translation || !Scale)
    {
        Error = TEXT("not a transform");
        return false;
    }
    const FTransform World = From.World(Scene);
    SetQuat(*Rotation, World.GetRotation());
    SetVec(*Translation, World.GetTranslation());
    SetVec(*Scale, World.GetScale3D());
    return true;
}

// relative_rotation: the relative rotation (Pitch, Yaw, Roll) of the actor's first matching scene component
// (MoveAssistAIComponent 0x014bf8d8).
bool RelativeRotation(const FFillView& From, UObject*, const P::Field& Field, P::Value& Out, FString& Error)
{
    USceneComponent* Scene = SceneComponentFor(From.Actor, Field, false, Error);
    if (!Scene)
        return false;
    const USceneComponent* Own = Cast<USceneComponent>(From.Values(Scene));
    const FRotator Rot = (Own ? Own : Scene)->GetRelativeRotation();
    Out.Words[0] = P::Value::FloatBits(Rot.Pitch);
    Out.Words[1] = P::Value::FloatBits(Rot.Yaw);
    Out.Words[2] = P::Value::FloatBits(Rot.Roll);
    return true;
}

// world_locations_by_name_prefix: the world locations of every component on the actor whose name starts with
// fill_name (case-insensitive, any component class), in component order, with no count (UTrampolineAIComponent,
// Pikmin 4 1.1.1, 0x014a16d0).
bool WorldLocationsByNamePrefix(const FFillView& From, UObject*, const P::Field& Field, P::Value& Out, FString& Error)
{
    if (!From.Actor || !Field.Of || !Field.Of->Item || Field.FillName.empty())
    {
        Error = TEXT("invalid prefix-run field");
        return false;
    }
    const FString Prefix = Wide(Field.FillName);
    Out.Items.clear();
    TInlineComponentArray<UActorComponent*> Parts(From.Actor);
    for (UActorComponent* Part : Parts)
    {
        if (!Part || !Part->GetName().StartsWith(Prefix, ESearchCase::IgnoreCase))
            continue;
        USceneComponent* Scene = SceneOf(Part);
        if (!Scene)
        {
            Error = FString::Printf(TEXT("the actor's %s is not a scene component"), *Part->GetName());
            return false;
        }
        P::Value Item = P::EmptyOf(*Field.Of->Item, P::RowVersion);
        SetVec(Item, From.World(Scene).GetLocation());
        Out.Items.push_back(std::move(Item));
    }
    return true;
}

// oo_ashiba_kinoko_head_location: AOoAshibaKinokoActor::OnConstruction (1.1.1, 0x01472d20) moves every non-capsule
// UPrimitiveComponent tagged NavBox or Col_AF_Head to (0, 0, GrowHeight + CollisionOffset), and the serializer
// (0x014737d0) writes one vector per matching component. Refuse actors whose matching primitive count is not 2.
bool OoAshibaKinokoHeadLocation(const FFillView& From, UObject* Owner, const P::Field& Field, P::Value& Out, FString& Error)
{
    if (!SceneComponentFor(From.Actor, Field, true, Error))
        return false;
    int32 Matching = 0;
    TInlineComponentArray<UPrimitiveComponent*> Primitives(From.Actor);
    for (const UPrimitiveComponent* Part : Primitives)
    {
        if (!Part || Cast<UCapsuleComponent>(Part))
            continue;
        if (Part->ComponentHasTag(FName(TEXT("NavBox"))) || Part->ComponentHasTag(FName(TEXT("Col_AF_Head"))))
            ++Matching;
    }
    if (Matching != 2)
    {
        Error = FString::Printf(
            TEXT("expected 2 non-capsule primitives tagged NavBox or Col_AF_Head, found %d"), Matching);
        return false;
    }
    UActorComponent* OwnerComp = Cast<UActorComponent>(Owner);
    const UObject* Source = OwnerComp ? From.Values(OwnerComp) : Owner;
    const FStructProperty* ParamProp = Source
        ? FindFProperty<FStructProperty>(Source->GetClass(), TEXT("OoAshibaKinokoAIParameter"))
        : nullptr;
    if (!ParamProp)
    {
        Error = TEXT("the owner has no OoAshibaKinokoAIParameter");
        return false;
    }
    const void* Param = ParamProp->ContainerPtrToValuePtr<void>(Source);
    const FFloatProperty* GrowProp = FindFProperty<FFloatProperty>(ParamProp->Struct, TEXT("GrowHeight"));
    const FFloatProperty* OffsetProp = FindFProperty<FFloatProperty>(ParamProp->Struct, TEXT("CollisionOffset"));
    if (!GrowProp || !OffsetProp)
    {
        Error = TEXT("OoAshibaKinokoAIParameter has no GrowHeight or CollisionOffset");
        return false;
    }
    const auto Pos = P4MapKit::PlaceablePreview::OoAshibaKinokoHeadLocation(
        GrowProp->GetPropertyValue_InContainer(Param), OffsetProp->GetPropertyValue_InContainer(Param));
    SetVec(Out, FVector(Pos.X, Pos.Y, Pos.Z));
    return true;
}

const FFillerKind Kinds[] = {
    {TEXT("world_location"), &WorldLocation},
    {TEXT("world_location_or_zero"), &WorldLocationOrZero},
    {TEXT("world_locations_by_name_prefix"), &WorldLocationsByNamePrefix},
    {TEXT("relative_location"), &RelativeLocation},
    {TEXT("relative_rotation"), &RelativeRotation},
    {TEXT("world_transform"), &WorldTransform},
    {TEXT("oo_ashiba_kinoko_head_location"), &OoAshibaKinokoHeadLocation},
    {TEXT("nav_links"), &NavLinks},
    {TEXT("nav_link_place"), &NavLinkPlace},
    {TEXT("nav_link_first_right"), &NavLinkFirstRight},
    {TEXT("box_relative"), &BoxRelative},
};
} // namespace

TArrayView<const FFillerKind> NavFillers()
{
    return MakeArrayView(Kinds);
}
} // namespace P4PlacementDetail
