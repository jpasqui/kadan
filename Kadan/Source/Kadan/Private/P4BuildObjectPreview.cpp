// The editor preview of geometry the game builds when a work object begins play.
#include "P4BuildObjectPreview.h"
#include "P4GameNames.h"
#include "P4NativeConstructionPreview.h"
#include "P4MapKitCore/build_wall.h"
#include "P4MapKitCore/geyser_link.h"
#include "AI/Navigation/NavLinkDefinition.h"
#include "AI/NavigationSystemBase.h"
#include "Components/ChildActorComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Curves/CurveFloat.h"
#include "Curves/CurveVector.h"
#include "Editor.h"
#include "EditorUndoClient.h"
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

bool DerivesNative(const UClass* Class, const TCHAR* Name)
{
    for (; Class; Class = Class->GetSuperClass())
        if (Class->HasAnyClassFlags(CLASS_Native) && Class->GetName() == Name)
            return true;
    return false;
}

UActorComponent* BuildAI(const AActor* Actor)
{
    if (!Actor)
        return nullptr;
    for (UActorComponent* Component : Actor->GetComponents())
        if (Component && (DerivesNative(Component->GetClass(), TEXT("BuildWallFlexibleAIComponent")) ||
            DerivesNative(Component->GetClass(), TEXT("BridgeFlexibleAIComponent")) ||
            DerivesNative(Component->GetClass(), TEXT("ValveAIComponent")) ||
            DerivesNative(Component->GetClass(), TEXT("PieceStationAIComponent"))))
            return Component;
    return nullptr;
}

// A geyser is no build object, but the game's editor saved its link where the preview puts it (core/geyser_link.h).
UActorComponent* GeyserAI(const AActor* Actor)
{
    if (!Actor)
        return nullptr;
    for (UActorComponent* Component : Actor->GetComponents())
        if (Component && DerivesNative(Component->GetClass(), TEXT("GeyserAIComponent")))
            return Component;
    return nullptr;
}

UActorComponent* PreviewAI(const AActor* Actor)
{
    UActorComponent* AI = BuildAI(Actor);
    return AI ? AI : GeyserAI(Actor);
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

bool Show(AActor* Actor, FBuildPreview& State)
{
    UActorComponent* AI = PreviewAI(Actor);
    if (!AI)
    {
        Restore(Actor, State);
        return false;
    }
    DropPieces(State);
    const UClass* Class = AI->GetClass();
    bool bShown = true;
    if (DerivesNative(Class, TEXT("BridgeFlexibleAIComponent")))
        bShown = ShowBridge(Actor, AI, State);
    else if (DerivesNative(Class, TEXT("ValveAIComponent")))
        bShown = ShowValve(Actor, State);
    else if (DerivesNative(Class, TEXT("PieceStationAIComponent")))
        bShown = ShowPieceStation(Actor, AI, State);
    else if (DerivesNative(Class, TEXT("GeyserAIComponent")))
        bShown = ShowGeyser(Actor, State);
    else
        ShowWall(Actor, AI, State);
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
    return PreviewAI(Actor) && !Actor->IsTemplate() ? Actor : nullptr;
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
    if (!IsValid(Wall) || !PreviewAI(Wall) || P4NativePreviewsSuspended() || Wall->IsTemplate())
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
                Shown += PreviewAI(Actor) && P4ApplyBuildObjectPreview(Actor);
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
}
