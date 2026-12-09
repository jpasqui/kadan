// The editor preview of geometry the game builds when a work object begins play.
#include "P4BuildObjectPreview.h"
#include "P4GameNames.h"
#include "P4NativeConstructionPreview.h"
#include "P4MapKitCore/build_wall.h"
#include "P4MapKitCore/geyser_link.h"
#include "P4MapKitCore/placeable_preview.h"
#include "AI/Navigation/NavLinkDefinition.h"
#include "AI/NavigationSystemBase.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/ChildActorComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SplineComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Curves/CurveFloat.h"
#include "Curves/CurveVector.h"
#include "Editor.h"
#include "EditorUndoClient.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"
#include "NavAreas/NavArea.h"
#include "NavLinkComponent.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace
{
namespace B = P4MapKit::BuildWall;
namespace G = P4MapKit::Geyser;
namespace PP = P4MapKit::PlaceablePreview;

// What the map holds of a component of the wall the preview moves or stretches.
struct FOwn
{
    FVector Location = FVector::ZeroVector, Scale = FVector::OneVector;
    TOptional<FRotator> Rotation;
};

struct FBuildPreview
{
    // By component name: construction makes a wall's components again, and the map's values stay the ones read
    // before the preview first changed them.
    TMap<FName, FOwn> Own;
    // By child actor component name: the first link of a wall's or a geyser's link proxy as the map has it.
    TMap<FName, FNavigationLink> OwnLinks;
    // By NavLinkComponent name: the first link of a bridge's NavLinkForAdjust before bEnableAdjustNavLinkPos adjusts it.
    TMap<FName, FNavigationLink> OwnNavLinks;
    TArray<TWeakObjectPtr<UStaticMeshComponent>> Pieces;
    TMap<TWeakObjectPtr<USceneComponent>, bool> Visibility;
    TWeakObjectPtr<UStaticMeshComponent> ReplacedMeshComponent;
    TStrongObjectPtr<UStaticMesh> AuthoredMesh;
    bool bShown = false;
    bool bExchange = false;
};

TMap<TWeakObjectPtr<AActor>, FBuildPreview>& BuildPreviews()
{
    static TMap<TWeakObjectPtr<AActor>, FBuildPreview> Held;
    return Held;
}

FDelegateHandle PreChangeHandle, ChangedHandle, BeginMoveHandle, EndMoveHandle, MovedHandle, AddedHandle, CollectedHandle;

// An undo or redo puts the build objects' components back as the transaction recorded them: they are drawn again after.
class FBuildPreviewUndo final : public FEditorUndoClient
{
public:
    void PostUndo(bool) override
    {
        Again();
    }
    void PostRedo(bool) override
    {
        Again();
    }

private:
    static void Again();
};
TUniquePtr<FBuildPreviewUndo> Undo;

bool DerivesNative(const UClass* Class, FName Name)
{
    for (; Class; Class = Class->GetSuperClass())
        if (Class->HasAnyClassFlags(CLASS_Native) && Class->GetFName() == Name)
            return true;
    return false;
}

bool DerivesNative(const UClass* Class, const TCHAR* Name)
{
    return DerivesNative(Class, FName(Name));
}

TMap<TWeakObjectPtr<const UClass>, bool>& PreviewClassCache()
{
    static TMap<TWeakObjectPtr<const UClass>, bool> Held;
    return Held;
}

UActorComponent* BuildAI(const AActor* Actor)
{
    if (!Actor)
        return nullptr;
    static const FName Names[] = {
        FName(TEXT("BuildWallFlexibleAIComponent")),
        FName(TEXT("BridgeFlexibleAIComponent")),
        FName(TEXT("ValveAIComponent")),
        FName(TEXT("PieceStationAIComponent")),
    };
    for (UActorComponent* Component : Actor->GetComponents())
        if (Component)
            for (const FName& Name : Names)
                if (DerivesNative(Component->GetClass(), Name))
                    return Component;
    return nullptr;
}

// A geyser is no build object, but the game's editor saved its link where the preview puts it (core/geyser_link.h).
UActorComponent* GeyserAI(const AActor* Actor)
{
    if (!Actor)
        return nullptr;
    static const FName GeyserName(TEXT("GeyserAIComponent"));
    for (UActorComponent* Component : Actor->GetComponents())
        if (Component && DerivesNative(Component->GetClass(), GeyserName))
            return Component;
    return nullptr;
}

UActorComponent* PreviewAI(const AActor* Actor)
{
    if (UActorComponent* AI = BuildAI(Actor))
        return AI;
    if (UActorComponent* AI = GeyserAI(Actor))
        return AI;
    if (!Actor)
        return nullptr;
    static const FName ExtraAIs[] = {
        FName(TEXT("SlopeBothAIComponent")),
        FName(TEXT("BranchAIComponent")),
        FName(TEXT("CirculatorAIComponent")),
        FName(TEXT("FenceFallAIComponent")),
        FName(TEXT("HandleBoardAIComponent")),
        FName(TEXT("PullNekkoAIComponent")),
        FName(TEXT("WaterBoxNavAIComponent")),
        FName(TEXT("ConveyorNavAIComponent")),
        FName(TEXT("MoveFloorAIComponent")),
        FName(TEXT("StringAIComponent")),
        FName(TEXT("OoAshibaKinokoAIComponent")),
    };
    for (UActorComponent* Component : Actor->GetComponents())
        if (Component)
            for (const FName& Name : ExtraAIs)
                if (DerivesNative(Component->GetClass(), Name))
                    return Component;
    return nullptr;
}

bool HasPreview(const AActor* Actor)
{
    if (!Actor)
        return false;
    const UClass* Class = Actor->GetClass();
    if (const bool* Cached = PreviewClassCache().Find(Class))
        return *Cached;
    static const FName XBoxName(TEXT("XBoxActor"));
    static const FName YBoxName(TEXT("YBoxActor"));
    static const FName ZiplineName(TEXT("ZiplineActor"));
    const bool bMatches = PreviewAI(Actor) != nullptr || DerivesNative(Class, XBoxName) ||
        DerivesNative(Class, YBoxName) || DerivesNative(Class, ZiplineName);
    // Only cache negative answers when the actor is fully initialized (has components or derives a native actor).
    if (bMatches || Actor->GetComponents().Num() > 0)
        PreviewClassCache().Add(Class, bMatches);
    return bMatches;
}

int32 Int(const UObject* Object, const TCHAR* Name, int32 Default = 0)
{
    const FIntProperty* Property = FindFProperty<FIntProperty>(Object->GetClass(), Name);
    return Property ? Property->GetPropertyValue_InContainer(Object) : Default;
}

float Float(const UObject* Object, const TCHAR* Name)
{
    const FFloatProperty* Property = FindFProperty<FFloatProperty>(Object->GetClass(), Name);
    return Property ? Property->GetPropertyValue_InContainer(Object) : 0.f;
}

bool Bool(const UObject* Object, const TCHAR* Name)
{
    const FBoolProperty* Property = FindFProperty<FBoolProperty>(Object->GetClass(), Name);
    return Property && Property->GetPropertyValue_InContainer(Object);
}

FVector Vec(const UObject* Object, const TCHAR* Name)
{
    const FStructProperty* Property = FindFProperty<FStructProperty>(Object->GetClass(), Name);
    if (!Property || Property->Struct != TBaseStructure<FVector>::Get())
        return FVector::ZeroVector;
    return *Property->ContainerPtrToValuePtr<FVector>(Object);
}

const void* StructField(const UObject* Object, const TCHAR* Name, const UScriptStruct*& OutStruct)
{
    OutStruct = nullptr;
    const FStructProperty* Property = Object ? FindFProperty<FStructProperty>(Object->GetClass(), Name) : nullptr;
    if (!Property || !Property->Struct)
        return nullptr;
    OutStruct = Property->Struct;
    return Property->ContainerPtrToValuePtr<void>(Object);
}

float StructFloat(const UScriptStruct* Struct, const void* Data, const TCHAR* Name)
{
    const FFloatProperty* Property = Struct && Data ? FindFProperty<FFloatProperty>(Struct, Name) : nullptr;
    return Property ? Property->GetPropertyValue_InContainer(Data) : 0.f;
}

bool StructBool(const UScriptStruct* Struct, const void* Data, const TCHAR* Name)
{
    const FBoolProperty* Property = Struct && Data ? FindFProperty<FBoolProperty>(Struct, Name) : nullptr;
    return Property && Property->GetPropertyValue_InContainer(Data);
}

FVector StructVec(const UScriptStruct* Struct, const void* Data, const TCHAR* Name)
{
    const FStructProperty* Property = Struct && Data ? FindFProperty<FStructProperty>(Struct, Name) : nullptr;
    if (!Property || Property->Struct != TBaseStructure<FVector>::Get())
        return FVector::ZeroVector;
    return *Property->ContainerPtrToValuePtr<FVector>(Data);
}

PP::Vec3 ToVec3(const FVector& V)
{
    return {V.X, V.Y, V.Z};
}

bool Tagged(const UActorComponent* Component, const TCHAR* Tag)
{
    return Component && Component->ComponentHasTag(FName(Tag));
}

bool OwnPiece(const FBuildPreview& State, const UActorComponent* Component)
{
    return State.Pieces.ContainsByPredicate(
        [&](const TWeakObjectPtr<UStaticMeshComponent>& Piece) { return Piece.Get() == Component; });
}

void Keep(FBuildPreview& State, USceneComponent* Component)
{
    if (State.Own.Contains(Component->GetFName()))
        return;
    FOwn& Own = State.Own.Add(Component->GetFName());
    Own.Location = Component->GetRelativeLocation();
    Own.Scale = Component->GetRelativeScale3D();
}

void Moved(USceneComponent* Component)
{
    Component->MarkRenderStateDirty();
    FNavigationSystem::UpdateComponentData(*Component);
}

void DropPieces(FBuildPreview& State)
{
    for (const TWeakObjectPtr<UStaticMeshComponent>& Piece : State.Pieces)
        if (UStaticMeshComponent* Held = Piece.Get())
            Held->DestroyComponent();
    State.Pieces.Reset();
    for (const auto& Part : State.Visibility)
        if (USceneComponent* Held = Part.Key.Get())
            Held->SetVisibility(Part.Value);
    State.Visibility.Reset();
    if (UStaticMeshComponent* Mesh = State.ReplacedMeshComponent.Get())
        Mesh->SetStaticMesh(State.AuthoredMesh.Get());
    State.ReplacedMeshComponent.Reset();
    State.AuthoredMesh.Reset();
}

void SetPreviewVisibility(FBuildPreview& State, USceneComponent* Part, bool bVisible)
{
    const bool bAuthoredVisible = Part->GetVisibleFlag();
    if (bAuthoredVisible == bVisible)
        return;
    State.Visibility.FindOrAdd(Part, bAuthoredVisible);
    Part->SetVisibility(bVisible);
}

// The first point link of a wall's link proxy (the engine's ANavLinkProxy, by its fields: its module is not one the
// plugin links), or null for a child that is none or has no link.
FNavigationLink* ProxyLink(const UChildActorComponent* Child, AActor*& Proxy)
{
    Proxy = Child ? Child->GetChildActor() : nullptr;
    if (!Proxy || !DerivesNative(Proxy->GetClass(), TEXT("CarrotNavLinkProxy")))
        return nullptr;
    FArrayProperty* Field = FindFProperty<FArrayProperty>(Proxy->GetClass(), TEXT("PointLinks"));
    const FStructProperty* Inner = Field ? CastField<FStructProperty>(Field->Inner) : nullptr;
    if (!Inner || Inner->Struct != FNavigationLink::StaticStruct())
        return nullptr;
    FScriptArrayHelper Links(Field, Field->ContainerPtrToValuePtr<void>(Proxy));
    return Links.Num() ? reinterpret_cast<FNavigationLink*>(Links.GetRawPtr(0)) : nullptr;
}

void LinkChanged(AActor* Proxy)
{
    Proxy->MarkComponentsRenderStateDirty();
    FNavigationSystem::UpdateActorData(*Proxy);
}

bool ApplyProxyLink(UChildActorComponent* Child, FBuildPreview& State, const PP::ProxyLinkSpec& Spec)
{
    AActor* Proxy = nullptr;
    FNavigationLink* Found = ProxyLink(Child, Proxy);
    if (!Found)
        return false;
    if (!State.OwnLinks.Contains(Child->GetFName()))
        State.OwnLinks.Add(Child->GetFName(), *Found);
    const FVector From(Spec.Left.X, Spec.Left.Y, Spec.Left.Z);
    const FVector To(Spec.Right.X, Spec.Right.Y, Spec.Right.Z);
    const ENavLinkDirection::Type Dir = static_cast<ENavLinkDirection::Type>(Spec.Dir);
    const FString AreaPath = (PP::NavAreaIsEngine(Spec.Area) ? FString(TEXT("/Script/NavigationSystem."))
                                                             : FString(TEXT(P4_GAME_SCRIPT_PACKAGE "."))) +
        UTF8_TO_TCHAR(PP::NavAreaClassName(Spec.Area));
    UClass* Area = FindObject<UClass>(nullptr, *AreaPath);
    FNavigationLink& Link = *Found;
    const bool bSame = Link.Left.Equals(From, 0.001f) && Link.Right.Equals(To, 0.001f) && Link.Direction == Dir &&
        Link.bUseSnapHeight == Spec.UseSnapHeight && (!Area || Link.GetAreaClass() == Area);
    if (bSame)
        return true;
    Link.Left = From;
    Link.Right = To;
    Link.Direction = Dir;
    Link.bUseSnapHeight = Spec.UseSnapHeight;
    if (Area && Area->IsChildOf(UNavArea::StaticClass()))
        Link.SetAreaClass(Area);
    LinkChanged(Proxy);
    return true;
}

bool SetAllProxyLinks(AActor* Actor, FBuildPreview& State, const PP::ProxyLinkSpec& Spec)
{
    bool bAny = false;
    TInlineComponentArray<UChildActorComponent*> Children(Actor);
    for (UChildActorComponent* Child : Children)
        if (ApplyProxyLink(Child, State, Spec))
            bAny = true;
    return bAny;
}

// The map's own values again, and no pieces of the preview's.
void Restore(AActor* Wall, FBuildPreview& State)
{
    DropPieces(State);
    if (State.OwnLinks.Num())
    {
        TInlineComponentArray<UChildActorComponent*> Children(Wall);
        for (UChildActorComponent* Child : Children)
        {
            AActor* Proxy = nullptr;
            FNavigationLink* Link = ProxyLink(Child, Proxy);
            const FNavigationLink* Own = Link ? State.OwnLinks.Find(Child->GetFName()) : nullptr;
            if (!Own)
                continue;
            *Link = *Own;
            LinkChanged(Proxy);
        }
    }
    if (State.OwnNavLinks.Num())
    {
        TInlineComponentArray<UNavLinkComponent*> NavLinks(Wall);
        for (UNavLinkComponent* NavLink : NavLinks)
        {
            const FNavigationLink* Own = NavLink && NavLink->Links.Num() >= 1
                ? State.OwnNavLinks.Find(NavLink->GetFName())
                : nullptr;
            if (!Own)
                continue;
            NavLink->Links[0] = *Own;
            Moved(NavLink);
        }
    }
    TInlineComponentArray<USceneComponent*> Parts(Wall);
    for (USceneComponent* Part : Parts)
    {
        const FOwn* Own = Part ? State.Own.Find(Part->GetFName()) : nullptr;
        if (!Own)
            continue;
        Part->SetRelativeScale3D(Own->Scale);
        Part->SetRelativeLocation(Own->Location);
        if (Own->Rotation.IsSet())
            Part->SetRelativeRotation(Own->Rotation.GetValue());
        // SetRelativeLocation/Rotation round-trip through world space via MoveComponent and can introduce
        // ~1e-5 drift under rotated parents, causing delta-serialization to emit spurious edits on save.
        // Snap the exact authored relative values back after MoveComponent updates children and transforms.
        Part->SetRelativeScale3D_Direct(Own->Scale);
        Part->SetRelativeLocation_Direct(Own->Location);
        if (Own->Rotation.IsSet())
            Part->SetRelativeRotation_Direct(Own->Rotation.GetValue());
        Part->UpdateComponentToWorld();
        Moved(Part);
    }
    State.bShown = false;
}

bool Show(AActor* Wall, FBuildPreview& State);

// Saves and exports take the preview out and put it back through this.
void Exchange(const TWeakObjectPtr<AActor>& Weak)
{
    AActor* Wall = Weak.Get();
    FBuildPreview* State = Wall ? BuildPreviews().Find(Weak) : nullptr;
    if (!State)
        return;
    if (P4NativePreviewsSuspended())
        Restore(Wall, *State);
    else
        Show(Wall, *State);
}

// The meshes a column draws: the shown static meshes of its actor and of its pieces (child actors), at any depth.
void ColumnMeshes(AActor* Actor, TArray<UStaticMeshComponent*>& Out, int32 Depth = 0)
{
    if (!Actor || Depth > 4)
        return;
    TInlineComponentArray<UActorComponent*> Parts(Actor);
    for (UActorComponent* Part : Parts)
        if (auto* Mesh = Cast<UStaticMeshComponent>(Part))
        {
            if (Mesh->GetVisibleFlag() && !Mesh->bHiddenInGame && Mesh->GetStaticMesh() && Mesh->IsRegistered())
                Out.Add(Mesh);
        }
        else if (auto* Child = Cast<UChildActorComponent>(Part))
            ColumnMeshes(Child->GetChildActor(), Out, Depth + 1);
}

// A piece of a column the game adds: a mesh component of the template piece's kind with its game options and
// materials, at the template piece's place one column or more higher, held by no save (transient) and made again by
// construction (UserConstructionScript). The engine's own fields of the template (its attachments among them) are not
// copied.
UStaticMeshComponent* AddPiece(AActor* Wall, UStaticMeshComponent* Template, USceneComponent* Parent,
    const FTransform& World)
{
    UStaticMeshComponent* Piece = NewObject<UStaticMeshComponent>(Wall, Template->GetClass(),
        MakeUniqueObjectName(Wall, Template->GetClass(), TEXT("KadanBuildObjectPiece")),
        RF_Transient | RF_TextExportTransient | RF_DuplicateTransient | RF_NonPIEDuplicateTransient);
    for (TFieldIterator<FProperty> It(Template->GetClass()); It; ++It)
    {
        const UClass* Owner = It->GetOwnerClass();
        if (!Owner || UStaticMeshComponent::StaticClass()->IsChildOf(Owner) ||
            It->HasAnyPropertyFlags(CPF_Transient | CPF_DuplicateTransient))
            continue;
        It->CopyCompleteValue_InContainer(Piece, Template);
    }
    Piece->OverrideMaterials = Template->OverrideMaterials;
    Piece->bReceivesDecals = Template->bReceivesDecals;
    Piece->CastShadow = Template->CastShadow;
    Piece->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
    Piece->CreationMethod = EComponentCreationMethod::UserConstructionScript;
    Piece->bIsEditorOnly = true;
    Piece->ComponentTags.Reset();
    Piece->SetMobility(EComponentMobility::Movable);
    Piece->SetCanEverAffectNavigation(false);
    Piece->SetStaticMesh(Template->GetStaticMesh());
    Piece->SetupAttachment(Parent);
    Piece->SetRelativeTransform(World.GetRelativeTransform(Parent->GetComponentTransform()));
    Piece->SetVisibility(true);
    Piece->RegisterComponent();
    return Piece;
}

void ShowColumns(AActor* Actor, FBuildPreview& State, USceneComponent* Parent,
    const TArray<UStaticMeshComponent*>& Meshes, const FVector& Step, int32 Count, bool bKeepFirst)
{
    if (Count == 0 || !bKeepFirst)
        for (UStaticMeshComponent* Mesh : Meshes)
            SetPreviewVisibility(State, Mesh, false);
    for (int32 Index = bKeepFirst ? 1 : 0; Index < Count; ++Index)
        for (UStaticMeshComponent* Mesh : Meshes)
        {
            FTransform At = Mesh->GetComponentTransform();
            At.AddToTranslation(Step * Index);
            State.Pieces.Add(AddPiece(Actor, Mesh, Parent, At));
        }
}

void MoveBridgeEnd(AActor* Bridge, FBuildPreview& State, const TInlineComponentArray<USceneComponent*>& Parts, int32 Count)
{
    const FVector Step = Bridge->GetActorRightVector() * B::ColumnHeight;
    const FVector End = Bridge->GetActorLocation() + Step * Count;
    for (USceneComponent* Part : Parts)
    {
        if (Tagged(Part, TEXT("BridgeTo")))
        {
            const auto* Child = Cast<UChildActorComponent>(Part);
            if (AActor* Landing = Child ? Child->GetChildActor() : nullptr)
            {
                Keep(State, Part);
                Part->AddWorldOffset(End - Landing->GetActorLocation());
                Moved(Part);
            }
        }
        else if (Tagged(Part, TEXT("NavBoxTo")) || Tagged(Part, TEXT("NavBoxCenter")))
        {
            // The bridge's initialization (0x01803390) moves these boxes horizontally and
            // stretches the center box along the deck. The authored heights stay in place.
            Keep(State, Part);
            const bool bCenter = Tagged(Part, TEXT("NavBoxCenter"));
            FVector At = bCenter ? End - Step * (Count * 0.5f) : End + Step;
            At.Z = Part->GetComponentLocation().Z;
            Part->SetWorldLocation(At);
            if (bCenter)
                Part->SetRelativeScale3D(FVector(1.f, float(Count), 1.f));
            Moved(Part);
        }
    }
}

bool ShowBridge(AActor* Bridge, UActorComponent* AI, FBuildPreview& State)
{
    UChildActorComponent* Column = nullptr;
    USceneComponent* Parent = nullptr;
    TInlineComponentArray<USceneComponent*> Parts(Bridge);
    for (USceneComponent* Part : Parts)
    {
        if (Tagged(Part, TEXT("ParentSphere")))
            Parent = Part;
        if (auto* Child = Cast<UChildActorComponent>(Part))
            if (Tagged(Child, TEXT("BridgeColmun")) || Child->GetName().StartsWith(TEXT("BP_Bridge_Column")))
                Column = Child;
    }
    if (!Column || !Column->GetChildActor())
        return false;
    if (!Parent)
        Parent = Column->GetAttachParent();
    if (!Parent)
        return false;

    // CreateBuildColumnRecords (1.1.1, 0x01807250) uses the column's world pose plus 40 units along
    // the actor's right vector for each copy. It hangs the copies on ParentSphere and applies the tilt
    // after attachment, so the columns roll about the same pivot.
    Keep(State, Parent);
    FOwn& Own = State.Own[Parent->GetFName()];
    if (!Own.Rotation.IsSet())
        Own.Rotation = Parent->GetRelativeRotation();
    Parent->SetRelativeLocationAndRotation(Bridge->GetActorQuat().RotateVector(Own.Location),
        Own.Rotation.GetValue());
    TArray<UStaticMeshComponent*> Meshes;
    AActor* Template = Column->GetChildActor();
    ColumnMeshes(Template, Meshes);
    // CompleteBuild also reveals each column's main deck mesh, which the template holds hidden.
    if (auto* Deck = Template->FindComponentByClass<UStaticMeshComponent>())
        if (Deck->IsRegistered() && Deck->GetStaticMesh())
            Meshes.AddUnique(Deck);
    if (!Meshes.Num())
        return false;
    const int32 Count = FMath::Clamp(Int(AI, TEXT("NeedColumnNum")), 0, B::MostColumns);
    // The bridge Blueprint hides its template. The runtime spawns column zero too.
    ShowColumns(Bridge, State, Parent, Meshes, Bridge->GetActorRightVector() * B::ColumnHeight, Count, false);

    const FObjectPropertyBase* Property = FindFProperty<FObjectPropertyBase>(AI->GetClass(), TEXT("TiltCurve"));
    const UCurveVector* Curve = Property ? Cast<UCurveVector>(Property->GetObjectPropertyValue_InContainer(AI)) : nullptr;
    const float ActorRoll = Bridge->GetActorRotation().Roll;
    const bool bUsesActorRoll = ActorRoll > 0.f && DerivesNative(AI->GetClass(), TEXT("BuildSlopeAIComponent"));
    const float Tilt = bUsesActorRoll ? ActorRoll : Curve ? Curve->GetVectorValue(0.f).X : 0.f;
    Parent->SetRelativeRotation(FRotator(0.f, 0.f, -Tilt));
    Moved(Parent);
    MoveBridgeEnd(Bridge, State, Parts, Count);
    // BridgeFlexibleAIComponent::UpdateNavLink (1.1.1, 0x01804920): when bEnableAdjustNavLinkPos is set, updates
    // NavLinkForAdjust->Links[0].Right to NavBoxTo's relative location + (0, 120, 0), then copies Links[0] to each
    // child CarrotNavLinkProxy.
    if (UNavLinkComponent* NavLink = Bridge->FindComponentByClass<UNavLinkComponent>())
        if (NavLink->Links.Num() >= 1)
        {
            FVector NavBoxLoc = FVector::ZeroVector;
            bool bHasNavBox = false;
            for (USceneComponent* Part : Parts)
                if (auto* Box = Cast<UBoxComponent>(Part))
                    if (Tagged(Box, TEXT("NavBoxTo")))
                    {
                        NavBoxLoc = Box->GetRelativeLocation();
                        bHasNavBox = true;
                        break;
                    }
            const bool bAdjust = Bool(AI, TEXT("bEnableAdjustNavLinkPos")) && bHasNavBox;
            const FNavigationLink* OwnLink = State.OwnNavLinks.Find(NavLink->GetFName());
            const FNavigationLink BaseLink = OwnLink ? *OwnLink : NavLink->Links[0];
            const PP::ProxyLinkSpec Spec = PP::BridgeFlexibleLink(
                ToVec3(BaseLink.Left), ToVec3(BaseLink.Right), bAdjust, ToVec3(NavBoxLoc));
            if (bAdjust)
            {
                if (!OwnLink)
                    State.OwnNavLinks.Add(NavLink->GetFName(), BaseLink);
                const FVector AdjustedRight(Spec.Right.X, Spec.Right.Y, Spec.Right.Z);
                if (!NavLink->Links[0].Right.Equals(AdjustedRight, 0.001f))
                {
                    NavLink->Links[0].Right = AdjustedRight;
                    Moved(NavLink);
                }
            }
            SetAllProxyLinks(Bridge, State, Spec);
        }
    return true;
}

bool ShowValve(AActor* Valve, FBuildPreview& State)
{
    // ValveAIComponent::CompleteBuild (1.1.1, 0x0185a600) reveals this authored mesh.
    TInlineComponentArray<UStaticMeshComponent*> Parts(Valve);
    for (UStaticMeshComponent* Part : Parts)
        if (Tagged(Part, TEXT("TopMesh")) && Part->GetStaticMesh())
        {
            SetPreviewVisibility(State, Part, true);
            return true;
        }
    return false;
}

bool ShowPieceStation(AActor* Station, UActorComponent* AI, FBuildPreview& State)
{
    const auto* Parameter = FindFProperty<FStructProperty>(AI->GetClass(), TEXT("AIParameter"));
    const auto* PieceNum = FindFProperty<FIntProperty>(AI->GetClass(), TEXT("PieceNum"));
    if (!Parameter || !PieceNum)
        return false;
    const void* Values = Parameter->ContainerPtrToValuePtr<void>(AI);
    const auto* UseChildren = FindFProperty<FBoolProperty>(Parameter->Struct, TEXT("bUseChildActorMesh"));
    if (!UseChildren || UseChildren->GetPropertyValue_InContainer(Values))
        return false;

    TInlineComponentArray<UStaticMeshComponent*> Parts(Station);
    UStaticMeshComponent* Body = nullptr;
    for (UStaticMeshComponent* Part : Parts)
        if (Part && Part->GetFName() == FName(TEXT("BodyMesh")))
            Body = Part;
    if (!Body)
        return false;

    const int32 Count = PieceNum->GetPropertyValue_InContainer(AI);
    SetPreviewVisibility(State, Body, Count > 0);
    const auto* Phases = FindFProperty<FMapProperty>(Parameter->Struct, TEXT("EachPhaseMeshMap"));
    const auto* Key = Phases ? CastField<FByteProperty>(Phases->KeyProp) : nullptr;
    const auto* Mesh = Phases ? CastField<FObjectPropertyBase>(Phases->ValueProp) : nullptr;
    UStaticMesh* Chosen = nullptr;
    if (Count > 0 && Key && Mesh)
    {
        // UpdateAI (1.1.1, 0x0183d270) uses the last phase whose limit covers the count,
        // stopping at the first lower limit in the authored map order.
        FScriptMapHelper Entries(Phases, Phases->ContainerPtrToValuePtr<void>(Values));
        for (int32 Index = 0; Index < Entries.GetMaxIndex(); ++Index)
        {
            if (!Entries.IsValidIndex(Index))
                continue;
            if (Key->GetPropertyValue(Entries.GetKeyPtr(Index)) < Count)
                break;
            Chosen = Cast<UStaticMesh>(Mesh->GetObjectPropertyValue(Entries.GetValuePtr(Index)));
        }
    }
    if (Chosen && Chosen != Body->GetStaticMesh())
    {
        State.ReplacedMeshComponent = Body;
        State.AuthoredMesh.Reset(Body->GetStaticMesh());
        Body->SetStaticMesh(Chosen);
    }
    const auto* Scale = FindFProperty<FObjectPropertyBase>(Parameter->Struct, TEXT("MeshScalingCurve"));
    const auto* Curve = Scale ? Cast<UCurveFloat>(Scale->GetObjectPropertyValue_InContainer(Values)) : nullptr;
    if (Curve)
    {
        Keep(State, Body);
        Body->SetRelativeScale3D(FVector(Curve->GetFloatValue(float(Count))));
        Moved(Body);
    }
    return true;
}

// The wall's two links, where the game's own construction puts them (core/build_wall.h). The level's navigation is
// static in the game: Pikmin climb a wall only by links built into it here. The map's own links are kept by the
// component's name, as the wall's other values are, and come back when the previews are taken out: an import
// compares the level with the game's file without them.
void PlaceClimbLinks(AActor* Wall, UActorComponent* AI, int32 Need, FBuildPreview& State)
{
    const FBoolProperty* Off = FindFProperty<FBoolProperty>(AI->GetClass(), TEXT("bDisableNavLink"));
    const bool bDisabled = Off && Off->GetPropertyValue_InContainer(AI);
    TInlineComponentArray<UChildActorComponent*> Children(Wall);
    for (UChildActorComponent* Child : Children)
    {
        AActor* Proxy = nullptr;
        FNavigationLink* Found = ProxyLink(Child, Proxy);
        if (!Found)
            continue;
        if (!State.OwnLinks.Contains(Child->GetFName()))
            State.OwnLinks.Add(Child->GetFName(), *Found);
        const B::Link Ends = B::ClimbLink(Tagged(Child, TEXT("UpperNavLink")), Need, bDisabled);
        UClass* Area = FindObject<UClass>(nullptr,
            Ends.LowCost ? TEXT(P4_GAME_SCRIPT_PACKAGE ".NavArea_DefaultLowCost") : TEXT(P4_GAME_SCRIPT_PACKAGE ".NavArea_Branch"));
        FNavigationLink& Link = *Found;
        const FVector From(0.f, Ends.FromY, Ends.FromZ), To(0.f, Ends.ToY, Ends.ToZ);
        const bool bSame = Link.Left.Equals(From, 0.001f) && Link.Right.Equals(To, 0.001f) &&
            Link.Direction == ENavLinkDirection::LeftToRight && Link.bUseSnapHeight &&
            (!Area || Link.GetAreaClass() == Area);
        if (bSame)
            continue;
        Link.Left = From;
        Link.Right = To;
        Link.Direction = ENavLinkDirection::LeftToRight;
        Link.bUseSnapHeight = true;
        if (Area && Area->IsChildOf(UNavArea::StaticClass()))
            Link.SetAreaClass(Area);
        LinkChanged(Proxy);
    }
}

G::Frame FrameOf(const FTransform& Transform)
{
    const FVector At = Transform.GetTranslation(), Scale = Transform.GetScale3D();
    const FQuat Turn = Transform.GetRotation();
    return {{At.X, At.Y, At.Z}, {Turn.X, Turn.Y, Turn.Z, Turn.W}, {Scale.X, Scale.Y, Scale.Z}};
}

// The geyser's proxy link from the proxy to the landing of the geyser's first NavLink component. A geyser with no such
// landing, or with no single proxy to give it to, keeps the map's link.
bool ShowGeyser(AActor* Geyser, FBuildPreview& State)
{
    const UNavLinkComponent* NavLink = Geyser->FindComponentByClass<UNavLinkComponent>();
    if (!NavLink || !NavLink->Links.Num())
        return false;
    UChildActorComponent* Holder = nullptr;
    AActor* Proxy = nullptr;
    FNavigationLink* Found = nullptr;
    TInlineComponentArray<UChildActorComponent*> Children(Geyser);
    for (UChildActorComponent* Child : Children)
    {
        AActor* Each = nullptr;
        if (FNavigationLink* Link = ProxyLink(Child, Each))
        {
            if (Found)
                return false;
            Holder = Child;
            Proxy = Each;
            Found = Link;
        }
    }
    if (!Found)
        return false;
    if (!State.OwnLinks.Contains(Holder->GetFName()))
        State.OwnLinks.Add(Holder->GetFName(), *Found);
    const FVector Landing = NavLink->Links[0].Right;
    const G::Link Ends = G::ProxyLink(
        FrameOf(NavLink->GetComponentTransform()), {Landing.X, Landing.Y, Landing.Z}, FrameOf(Proxy->GetActorTransform()));
    const FVector From(Ends.Left.X, Ends.Left.Y, Ends.Left.Z), To(Ends.Right.X, Ends.Right.Y, Ends.Right.Z);
    if (Found->Left.Equals(From, 0.001f) && Found->Right.Equals(To, 0.001f))
        return true;
    Found->Left = From;
    Found->Right = To;
    LinkChanged(Proxy);
    return true;
}

void ShowWall(AActor* Wall, UActorComponent* AI, FBuildPreview& State)
{
    const int32 Need = Int(AI, TEXT("NeedColumnNum"));
    const B::Layout Layout = B::Lay(Need, Float(AI, TEXT("ToOffsetZ")), Int(AI, TEXT("PiecePerPanel"), 1));
    const FVector Up = Wall->GetActorUpVector();
    TInlineComponentArray<USceneComponent*> Parts(Wall);
    UChildActorComponent* Column = nullptr;
    USceneComponent* Parent = nullptr;
    USceneComponent* Top = nullptr;
    for (USceneComponent* Part : Parts)
    {
        if (!Part || OwnPiece(State, Part))
            continue;
        if (Tagged(Part, TEXT("WallColumn")) && Cast<UChildActorComponent>(Part))
            Column = Column ? Column : Cast<UChildActorComponent>(Part);
        else if (Tagged(Part, TEXT("ParentSphere")))
            Parent = Parent ? Parent : Part;
        else if (Tagged(Part, TEXT("WallTo")))
            Top = Top ? Top : Part;
    }
    Parent = Parent ? Parent : Wall->GetRootComponent();

    // The top at ToOffsetZ and the columns' height, its X and Y as the map has them; the navigation box under it.
    if (Top)
    {
        Keep(State, Top);
        const FVector Own = State.Own[Top->GetFName()].Location;
        const float Height = B::ColumnHeight * float(Need);
        const FVector At(Own.X + Up.X * Height, Own.Y + Up.Y * Height, Float(AI, TEXT("ToOffsetZ")) + Up.Z * Height);
        if (!Top->GetRelativeLocation().Equals(At, 0.001f))
            Top->SetRelativeLocation(At);
        Moved(Top);
    }
    for (USceneComponent* Part : Parts)
    {
        if (!Part || OwnPiece(State, Part))
            continue;
        if (Top && Tagged(Part, TEXT("NavBoxTo")))
        {
            Keep(State, Part);
            const FVector At = Top->GetComponentLocation() - Up * B::NavBoxBelowTop;
            if (!Part->GetComponentLocation().Equals(At, 0.001f))
                Part->SetWorldLocation(At);
            Moved(Part);
        }
        else if (Tagged(Part, TEXT("ClimbMesh")))
        {
            Keep(State, Part);
            const FVector Scale(1.f, 1.f, Layout.ClimbScaleZ);
            if (!Part->GetRelativeScale3D().Equals(Scale, 0.0001f))
                Part->SetRelativeScale3D(Scale);
            Moved(Part);
        }
    }

    // The columns: the template is the first; the others are its meshes one column higher each. A wall of no
    // columns hides the template, as the game does.
    TArray<UStaticMeshComponent*> Meshes;
    if (Column)
        ColumnMeshes(Column->GetChildActor(), Meshes);
    if (Parent)
        ShowColumns(Wall, State, Parent, Meshes, Up * B::ColumnHeight, Layout.Columns, true);
    PlaceClimbLinks(Wall, AI, Need, State);
}

bool ShowSlopeBoth(AActor* Actor, UActorComponent* AI, FBuildPreview& State)
{
    return SetAllProxyLinks(Actor, State, PP::SlopeBothLink(ToVec3(Vec(AI, TEXT("NavLinkOffset")))));
}

bool ShowBranch(AActor* Actor, UActorComponent* AI, FBuildPreview& State)
{
    const UScriptStruct* Struct = nullptr;
    const void* Param = StructField(AI, TEXT("BranchAIParameter"), Struct);
    if (!Param)
        return false;
    return SetAllProxyLinks(Actor, State, PP::BranchLink(ToVec3(StructVec(Struct, Param, TEXT("NavLinkRightOffset")))));
}

bool ShowCirculator(AActor* Actor, FBuildPreview& State)
{
    const UNavLinkComponent* NavLink = Actor->FindComponentByClass<UNavLinkComponent>();
    const bool bHasLink = NavLink && NavLink->Links.Num() >= 1;
    return SetAllProxyLinks(
        Actor, State, PP::CirculatorLink(bHasLink, bHasLink ? ToVec3(NavLink->Links[0].Right) : PP::Vec3{}));
}

bool ShowFenceFall(AActor* Actor, FBuildPreview& State)
{
    const UNavLinkComponent* NavLink = Actor->FindComponentByClass<UNavLinkComponent>();
    if (!NavLink || NavLink->Links.Num() < 1)
        return false;
    const FNavigationLink& Src = NavLink->Links[0];
    return SetAllProxyLinks(Actor, State,
        PP::FenceFallLink(ToVec3(Src.Left), ToVec3(Src.Right),
            static_cast<PP::Direction>(uint8(Src.Direction.GetValue())), Src.bUseSnapHeight));
}

bool ShowCopiedOffLink(AActor* Actor, FBuildPreview& State)
{
    const UNavLinkComponent* NavLink = Actor->FindComponentByClass<UNavLinkComponent>();
    if (!NavLink || NavLink->Links.Num() < 1)
        return false;
    const FNavigationLink& Src = NavLink->Links[0];
    return SetAllProxyLinks(Actor, State, PP::CopiedOffLink(ToVec3(Src.Left), ToVec3(Src.Right)));
}

bool ShowWaterBoxNav(AActor* Actor, UActorComponent* AI, FBuildPreview& State)
{
    return SetAllProxyLinks(
        Actor, State, PP::WaterBoxNavLink(ToVec3(Vec(AI, TEXT("RightOffset"))), Bool(AI, TEXT("bUseHappyOnly"))));
}

bool ShowConveyorNav(AActor* Actor, FBuildPreview& State)
{
    const UNavLinkComponent* LinkA = nullptr;
    const UNavLinkComponent* LinkB = nullptr;
    TInlineComponentArray<UNavLinkComponent*> NavLinks(Actor);
    for (const UNavLinkComponent* NavLink : NavLinks)
    {
        if (Tagged(NavLink, TEXT("NavLinkA")))
            LinkA = NavLink;
        else if (Tagged(NavLink, TEXT("NavLinkB")))
            LinkB = NavLink;
    }
    bool bAny = false;
    TInlineComponentArray<UChildActorComponent*> Children(Actor);
    for (UChildActorComponent* Child : Children)
    {
        const UNavLinkComponent* Src = Tagged(Child, TEXT("NavLinkProxyA"))
            ? LinkA
            : (Tagged(Child, TEXT("NavLinkProxyB")) ? LinkB : nullptr);
        const bool bHasLink = Src && Src->Links.Num() >= 1;
        const PP::Vec3 Left = bHasLink ? ToVec3(Src->Links[0].Left) : PP::Vec3{};
        const PP::Vec3 Right = bHasLink ? ToVec3(Src->Links[0].Right) : PP::Vec3{};
        if (ApplyProxyLink(Child, State, PP::ConveyorNavLink(bHasLink, Left, Right)))
            bAny = true;
    }
    return bAny;
}

bool ShowMoveFloor(AActor* Actor, UActorComponent* AI, FBuildPreview& State)
{
    const UScriptStruct* Struct = nullptr;
    const void* Param = StructField(AI, TEXT("MoveFloorAIParameter"), Struct);
    if (!Param || StructBool(Struct, Param, TEXT("bCanMove")))
        return false;
    const UNavLinkComponent* NavLink = Actor->FindComponentByClass<UNavLinkComponent>();
    const bool bHasLink = NavLink && NavLink->Links.Num() >= 1;
    const PP::Vec3 SrcLeft = bHasLink ? ToVec3(NavLink->Links[0].Left) : PP::Vec3{};
    const PP::Vec3 SrcRight = bHasLink ? ToVec3(NavLink->Links[0].Right) : PP::Vec3{};
    bool bAny = false;
    TInlineComponentArray<UChildActorComponent*> Children(Actor);
    for (UChildActorComponent* Child : Children)
    {
        AActor* Proxy = nullptr;
        const FNavigationLink* Current = ProxyLink(Child, Proxy);
        if (!Current)
            continue;
        const FNavigationLink* Own = State.OwnLinks.Find(Child->GetFName());
        const FNavigationLink& Base = Own ? *Own : *Current;
        if (ApplyProxyLink(Child, State,
                PP::MoveFloorLink(bHasLink, SrcLeft, SrcRight, ToVec3(Base.Left), ToVec3(Base.Right))))
            bAny = true;
    }
    return bAny;
}

bool ShowString(AActor* Actor, UActorComponent* AI, FBuildPreview& State)
{
    const UScriptStruct* Struct = nullptr;
    const void* Param = StructField(AI, TEXT("StringAIParameter"), Struct);
    if (!Param)
        return false;
    const float FallHeight = StructFloat(Struct, Param, TEXT("FallHeight"));
    bool bAny = false;
    TInlineComponentArray<UBoxComponent*> Boxes(Actor);
    for (UBoxComponent* Box : Boxes)
    {
        if (!Tagged(Box, TEXT("NavBoxTo")))
            continue;
        Keep(State, Box);
        const PP::Vec3 At = PP::StringNavBoxLocation(ToVec3(State.Own[Box->GetFName()].Location), FallHeight);
        const FVector Target(At.X, At.Y, At.Z);
        if (!Box->GetRelativeLocation().Equals(Target, 0.001f))
            Box->SetRelativeLocation(Target);
        Moved(Box);
        bAny = true;
        break;
    }
    if (SetAllProxyLinks(Actor, State, PP::StringLink(FallHeight)))
        bAny = true;
    return bAny;
}

bool ShowOoAshibaKinoko(AActor* Actor, UActorComponent* AI, FBuildPreview& State)
{
    const UScriptStruct* Struct = nullptr;
    const void* Param = StructField(AI, TEXT("OoAshibaKinokoAIParameter"), Struct);
    if (!Param)
        return false;
    const PP::Vec3 At = PP::OoAshibaKinokoHeadLocation(
        StructFloat(Struct, Param, TEXT("GrowHeight")), StructFloat(Struct, Param, TEXT("CollisionOffset")));
    const FVector Target(At.X, At.Y, At.Z);
    bool bAny = false;
    TInlineComponentArray<UPrimitiveComponent*> Primitives(Actor);
    for (UPrimitiveComponent* Part : Primitives)
    {
        if (!Part || Cast<UCapsuleComponent>(Part) || OwnPiece(State, Part))
            continue;
        if (!Tagged(Part, TEXT("Col_AF_Head")) && !Tagged(Part, TEXT("NavBox")))
            continue;
        Keep(State, Part);
        if (!Part->GetRelativeLocation().Equals(Target, 0.001f))
            Part->SetRelativeLocation(Target);
        Moved(Part);
        bAny = true;
    }
    return bAny;
}

bool ShowXBox(AActor* Actor, FBuildPreview& State)
{
    const USplineComponent* Spline = Actor->FindComponentByClass<USplineComponent>();
    if (!Spline)
        return false;
    const FVector WorldPos = Spline->GetLocationAtSplineInputKey(1.f, ESplineCoordinateSpace::World);
    TInlineComponentArray<UStaticMeshComponent*> Meshes(Actor);
    for (UStaticMeshComponent* Mesh : Meshes)
    {
        if (!Mesh || OwnPiece(State, Mesh) || !Tagged(Mesh, TEXT("NavCollision")))
            continue;
        Keep(State, Mesh);
        if (!Mesh->GetComponentLocation().Equals(WorldPos, 0.001f))
            Mesh->SetWorldLocation(WorldPos);
        Moved(Mesh);
        return true;
    }
    return false;
}

const USplineMeshComponent* FindZiplineTemplate(AActor* Actor, FBuildPreview& State)
{
    const USplineMeshComponent* Found = nullptr;
    TInlineComponentArray<USplineMeshComponent*> Existing(Actor);
    for (USplineMeshComponent* Part : Existing)
    {
        if (!Part || OwnPiece(State, Part))
            continue;
        if (!Found && Part->GetStaticMesh())
            Found = Part;
        SetPreviewVisibility(State, Part, false);
    }
    if (Found)
        return Found;
    for (const UClass* Class = Actor->GetClass(); Class; Class = Class->GetSuperClass())
    {
        const auto* Blueprint = Cast<UBlueprintGeneratedClass>(Class);
        if (!Blueprint)
            continue;
        for (const UActorComponent* Template : Blueprint->ComponentTemplates)
            if (const auto* SplineMesh = Cast<USplineMeshComponent>(Template))
                if (SplineMesh->GetStaticMesh())
                    return SplineMesh;
    }
    return nullptr;
}

USplineMeshComponent* AddSplinePiece(AActor* Actor, const USplineMeshComponent* Template, USceneComponent* Parent,
    const FVector& StartPos, const FVector& StartTan, const FVector& EndPos, const FVector& EndTan)
{
    USplineMeshComponent* Piece = NewObject<USplineMeshComponent>(Actor, Template->GetClass(),
        MakeUniqueObjectName(Actor, Template->GetClass(), TEXT("KadanZiplinePiece")),
        RF_Transient | RF_TextExportTransient | RF_DuplicateTransient | RF_NonPIEDuplicateTransient);
    Piece->OverrideMaterials = Template->OverrideMaterials;
    Piece->bReceivesDecals = Template->bReceivesDecals;
    Piece->CastShadow = Template->CastShadow;
    Piece->ForwardAxis = Template->ForwardAxis;
    Piece->SplineUpDir = Template->SplineUpDir;
    Piece->bSmoothInterpRollScale = Template->bSmoothInterpRollScale;
    Piece->SetStartScale(Template->GetStartScale(), false);
    Piece->SetEndScale(Template->GetEndScale(), false);
    Piece->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
    Piece->CreationMethod = EComponentCreationMethod::UserConstructionScript;
    Piece->bIsEditorOnly = true;
    Piece->ComponentTags.Reset();
    Piece->SetMobility(EComponentMobility::Movable);
    Piece->SetCanEverAffectNavigation(false);
    Piece->SetStaticMesh(Template->GetStaticMesh());
    Piece->SetupAttachment(Parent);
    Piece->SetRelativeTransform(FTransform::Identity);
    Piece->SetStartAndEnd(StartPos, StartTan, EndPos, EndTan, false);
    Piece->SetVisibility(true);
    Piece->RegisterComponent();
    Piece->UpdateMesh();
    return Piece;
}

bool ShowZipline(AActor* Actor, FBuildPreview& State)
{
    const USplineComponent* Spline = Actor->FindComponentByClass<USplineComponent>();
    if (!Spline)
        return false;
    const int32 PointCount = Spline->GetNumberOfSplinePoints();
    const float RelZ = Spline->GetRelativeLocation().Z;
    bool bAny = false;
    if (PointCount >= 2)
        if (const USplineMeshComponent* Template = FindZiplineTemplate(Actor, State))
            if (USceneComponent* Root = Actor->GetRootComponent())
                for (int32 Index = 0; Index + 1 < PointCount; ++Index)
                {
                    FVector StartPos, StartTan, EndPos, EndTan;
                    Spline->GetLocationAndTangentAtSplinePoint(
                        Index, StartPos, StartTan, ESplineCoordinateSpace::Local);
                    Spline->GetLocationAndTangentAtSplinePoint(
                        Index + 1, EndPos, EndTan, ESplineCoordinateSpace::Local);
                    const PP::Vec3 S = PP::ZiplineSegmentPoint(ToVec3(StartPos), RelZ);
                    const PP::Vec3 E = PP::ZiplineSegmentPoint(ToVec3(EndPos), RelZ);
                    State.Pieces.Add(AddSplinePiece(
                        Actor, Template, Root, FVector(S.X, S.Y, S.Z), StartTan, FVector(E.X, E.Y, E.Z), EndTan));
                    bAny = true;
                }
    if (PointCount >= 1)
    {
        const FVector LastLocal =
            Spline->GetLocationAtSplineInputKey(float(PointCount - 1), ESplineCoordinateSpace::Local);
        if (SetAllProxyLinks(Actor, State, PP::ZiplineLink(ToVec3(LastLocal), RelZ)))
            bAny = true;
    }
    return bAny;
}

bool Show(AActor* Actor, FBuildPreview& State)
{
    if (!HasPreview(Actor))
    {
        Restore(Actor, State);
        return false;
    }
    DropPieces(State);
    bool bShown = false;
    if (UActorComponent* AI = PreviewAI(Actor))
    {
        const UClass* Class = AI->GetClass();
        if (DerivesNative(Class, TEXT("BridgeFlexibleAIComponent")))
            bShown = ShowBridge(Actor, AI, State);
        else if (DerivesNative(Class, TEXT("ValveAIComponent")))
            bShown = ShowValve(Actor, State);
        else if (DerivesNative(Class, TEXT("PieceStationAIComponent")))
            bShown = ShowPieceStation(Actor, AI, State);
        else if (DerivesNative(Class, TEXT("GeyserAIComponent")))
            bShown = ShowGeyser(Actor, State);
        else if (DerivesNative(Class, TEXT("BuildWallFlexibleAIComponent")))
        {
            ShowWall(Actor, AI, State);
            bShown = true;
        }
        else if (DerivesNative(Class, TEXT("SlopeBothAIComponent")))
            bShown = ShowSlopeBoth(Actor, AI, State);
        else if (DerivesNative(Class, TEXT("BranchAIComponent")))
            bShown = ShowBranch(Actor, AI, State);
        else if (DerivesNative(Class, TEXT("CirculatorAIComponent")))
            bShown = ShowCirculator(Actor, State);
        else if (DerivesNative(Class, TEXT("FenceFallAIComponent")))
            bShown = ShowFenceFall(Actor, State);
        else if (DerivesNative(Class, TEXT("HandleBoardAIComponent")) ||
            DerivesNative(Class, TEXT("PullNekkoAIComponent")))
            bShown = ShowCopiedOffLink(Actor, State);
        else if (DerivesNative(Class, TEXT("WaterBoxNavAIComponent")))
            bShown = ShowWaterBoxNav(Actor, AI, State);
        else if (DerivesNative(Class, TEXT("ConveyorNavAIComponent")))
            bShown = ShowConveyorNav(Actor, State);
        else if (DerivesNative(Class, TEXT("MoveFloorAIComponent")))
            bShown = ShowMoveFloor(Actor, AI, State);
        else if (DerivesNative(Class, TEXT("StringAIComponent")))
            bShown = ShowString(Actor, AI, State);
        else if (DerivesNative(Class, TEXT("OoAshibaKinokoAIComponent")))
            bShown = ShowOoAshibaKinoko(Actor, AI, State);
    }
    else
    {
        const UClass* ActorClass = Actor->GetClass();
        if (DerivesNative(ActorClass, TEXT("XBoxActor")))
            bShown = ShowXBox(Actor, State);
        else if (DerivesNative(ActorClass, TEXT("YBoxActor")))
            bShown = ShowCopiedOffLink(Actor, State);
        else if (DerivesNative(ActorClass, TEXT("ZiplineActor")))
            bShown = ShowZipline(Actor, State);
    }
    if (!bShown)
        Restore(Actor, State);
    State.bShown = bShown;
    return bShown;
}

AActor* BuildObjectOf(UObject* Object)
{
    AActor* Actor = Cast<AActor>(Object);
    if (!Actor)
        if (UActorComponent* Component = Cast<UActorComponent>(Object))
            Actor = Component->GetOwner();
    return HasPreview(Actor) && !Actor->IsTemplate() ? Actor : nullptr;
}

void TakeOut(UObject* Object)
{
    if (AActor* Wall = BuildObjectOf(Object))
        if (FBuildPreview* State = BuildPreviews().Find(TWeakObjectPtr<AActor>(Wall)))
            if (State->bShown && !P4NativePreviewsSuspended())
                Restore(Wall, *State);
}

void PutBack(UObject* Object)
{
    AActor* Wall = BuildObjectOf(Object);
    if (!Wall)
        return;
    if (Object == Wall)
        P4ApplyBuildObjectPreview(Wall);
    else
        P4QueueBuildPreview(Wall);
}
} // namespace

void FBuildPreviewUndo::Again()
{
    if (GEditor)
        P4ApplyBuildObjectPreviews(GEditor->GetEditorWorldContext().World());
}

bool P4IsPreviewBuildObject(const AActor* Actor)
{
    return BuildAI(Actor) != nullptr;
}

bool P4ApplyBuildObjectPreview(AActor* Wall)
{
    if (!IsValid(Wall) || !HasPreview(Wall) || P4NativePreviewsSuspended() || Wall->IsTemplate())
        return false;
    UWorld* World = Wall->GetWorld();
    if (!World || World->WorldType != EWorldType::Editor)
        return false;
    // A preview is not an edit: the object's level keeps whether it had unsaved changes.
    UPackage* Package = Wall->GetOutermost();
    const bool WasDirty = Package->IsDirty();
    ON_SCOPE_EXIT
    {
        Package->SetDirtyFlag(WasDirty);
    };
    const TWeakObjectPtr<AActor> Weak(Wall);
    FBuildPreview& State = BuildPreviews().FindOrAdd(Weak);
    if (!State.bExchange)
    {
        State.bExchange = true;
        P4RememberNativePreviewExchange(Wall, TEXT("BuildObject"), [Weak]() { Exchange(Weak); });
    }
    return Show(Wall, State);
}

int32 P4ApplyBuildObjectPreviews(UWorld* World)
{
    if (!World || World->WorldType != EWorldType::Editor || P4NativePreviewsSuspended())
        return 0;
    int32 Shown = 0;
    for (ULevel* Level : World->GetLevels())
        if (Level)
            for (AActor* Actor : Level->Actors)
                Shown += HasPreview(Actor) && P4ApplyBuildObjectPreview(Actor);
    return Shown;
}

TArray<UStaticMeshComponent*> P4BuildObjectPreviewPieces(AActor* Wall)
{
    TArray<UStaticMeshComponent*> Out;
    if (const FBuildPreview* State = BuildPreviews().Find(TWeakObjectPtr<AActor>(Wall)))
        for (const TWeakObjectPtr<UStaticMeshComponent>& Piece : State->Pieces)
            if (UStaticMeshComponent* Held = Piece.Get())
                Out.Add(Held);
    return Out;
}

void P4StartBuildObjectPreviews()
{
    // Before an option changes, the actor has the map's values, so the construction that
    // follows and the undo record see the map; after it, the object is drawn again for the new values.
    if (!PreChangeHandle.IsValid())
        PreChangeHandle = FCoreUObjectDelegates::OnPreObjectPropertyChanged.AddLambda(
            [](UObject* Object, const FEditPropertyChain&) { TakeOut(Object); });
    if (!ChangedHandle.IsValid())
        ChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddLambda(
            [](UObject* Object, FPropertyChangedEvent&) { PutBack(Object); });
    if (!CollectedHandle.IsValid())
        CollectedHandle = FCoreUObjectDelegates::GetPostGarbageCollect().AddLambda([]
        {
            // Release the original meshes retained for previews in maps that have been closed.
            for (auto It = BuildPreviews().CreateIterator(); It; ++It)
                if (!It.Key().IsValid())
                    It.RemoveCurrent();
                else if (!It.Value().ReplacedMeshComponent.IsValid())
                    It.Value().AuthoredMesh.Reset();
            for (auto It = PreviewClassCache().CreateIterator(); It; ++It)
                if (!It.Key().IsValid())
                    It.RemoveCurrent();
        });
    if (!GEditor)
        return;
    if (!BeginMoveHandle.IsValid())
        BeginMoveHandle = GEditor->OnBeginObjectMovement().AddLambda([](UObject& Object) { TakeOut(&Object); });
    if (!EndMoveHandle.IsValid())
        EndMoveHandle = GEditor->OnEndObjectMovement().AddLambda([](UObject& Object) { PutBack(&Object); });
    if (!MovedHandle.IsValid())
        MovedHandle = GEditor->OnActorMoved().AddLambda([](AActor* Actor) { P4ApplyBuildObjectPreview(Actor); });
    if (!AddedHandle.IsValid() && GEngine)
        AddedHandle = GEngine->OnLevelActorAdded().AddLambda([](AActor* Actor) { P4ApplyBuildObjectPreview(Actor); });
    if (!Undo)
    {
        Undo = MakeUnique<FBuildPreviewUndo>();
        GEditor->RegisterForUndo(Undo.Get());
    }
}

void P4StopBuildObjectPreviews()
{
    FCoreUObjectDelegates::OnPreObjectPropertyChanged.Remove(PreChangeHandle);
    FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ChangedHandle);
    FCoreUObjectDelegates::GetPostGarbageCollect().Remove(CollectedHandle);
    PreChangeHandle.Reset();
    ChangedHandle.Reset();
    CollectedHandle.Reset();
    if (GEditor)
    {
        GEditor->OnBeginObjectMovement().Remove(BeginMoveHandle);
        GEditor->OnEndObjectMovement().Remove(EndMoveHandle);
        GEditor->OnActorMoved().Remove(MovedHandle);
    }
    if (GEngine)
        GEngine->OnLevelActorAdded().Remove(AddedHandle);
    if (Undo && GEditor)
        GEditor->UnregisterForUndo(Undo.Get());
    Undo.Reset();
    BeginMoveHandle.Reset();
    EndMoveHandle.Reset();
    MovedHandle.Reset();
    AddedHandle.Reset();
    BuildPreviews().Reset();
    PreviewClassCache().Reset();
}
