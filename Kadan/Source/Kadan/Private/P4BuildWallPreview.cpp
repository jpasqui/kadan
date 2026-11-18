// The build wall preview: what the game's wall build does when a wall of columns begins play, drawn in the editor.
#include "P4BuildWallPreview.h"
#include "P4NativeConstructionPreview.h"
#include "P4MapKitCore/build_wall.h"
#include "AI/NavigationSystemBase.h"
#include "Components/ChildActorComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "EditorUndoClient.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Containers/Ticker.h"
#include "Misc/ScopeExit.h"
#include "UObject/UnrealType.h"

namespace
{
namespace B = P4MapKit::BuildWall;

// What the map holds of a component of the wall the preview moves or stretches.
struct FOwn
{
    FVector Location = FVector::ZeroVector, Scale = FVector::OneVector;
};

struct FWall
{
    // By component name: construction makes a wall's components again, and the map's values stay the ones read
    // before the preview first changed them.
    TMap<FName, FOwn> Own;
    TArray<TWeakObjectPtr<UStaticMeshComponent>> Pieces;
    // The template column's meshes the preview hid (a wall of no columns), to be shown again.
    TArray<TWeakObjectPtr<UPrimitiveComponent>> Hidden;
    bool bShown = false;
    bool bExchange = false;
};

TMap<TWeakObjectPtr<AActor>, FWall>& Walls()
{
    static TMap<TWeakObjectPtr<AActor>, FWall> Held;
    return Held;
}

FDelegateHandle PreChangeHandle, ChangedHandle, BeginMoveHandle, EndMoveHandle, MovedHandle, AddedHandle;
FDelegateHandle LaterHandle;
TSet<TWeakObjectPtr<AActor>> Later;

// An undo or redo puts the walls' components back as the transaction recorded them: they are drawn again after.
class FWallUndo final : public FEditorUndoClient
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
TUniquePtr<FWallUndo> Undo;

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
        if (Component && DerivesNative(Component->GetClass(), TEXT("BuildWallFlexibleAIComponent")))
            return Component;
    return nullptr;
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

bool OwnPiece(const FWall& State, const UActorComponent* Component)
{
    return State.Pieces.ContainsByPredicate(
        [&](const TWeakObjectPtr<UStaticMeshComponent>& Piece) { return Piece.Get() == Component; });
}

void Keep(FWall& State, USceneComponent* Component)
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

void DropPieces(FWall& State)
{
    for (const TWeakObjectPtr<UStaticMeshComponent>& Piece : State.Pieces)
        if (UStaticMeshComponent* Held = Piece.Get())
            Held->DestroyComponent();
    State.Pieces.Reset();
    for (const TWeakObjectPtr<UPrimitiveComponent>& Part : State.Hidden)
        if (UPrimitiveComponent* Held = Part.Get())
            Held->SetVisibility(true);
    State.Hidden.Reset();
}

// The map's own values again, and no pieces of the preview's.
void Restore(AActor* Wall, FWall& State)
{
    DropPieces(State);
    TInlineComponentArray<USceneComponent*> Parts(Wall);
    for (USceneComponent* Part : Parts)
    {
        const FOwn* Own = Part ? State.Own.Find(Part->GetFName()) : nullptr;
        if (!Own)
            continue;
        Part->SetRelativeScale3D(Own->Scale);
        Part->SetRelativeLocation(Own->Location);
        Moved(Part);
    }
    State.bShown = false;
}

bool Show(AActor* Wall, FWall& State);

// Saves and exports take the preview out and put it back through this.
void Exchange(const TWeakObjectPtr<AActor>& Weak)
{
    AActor* Wall = Weak.Get();
    FWall* State = Wall ? Walls().Find(Weak) : nullptr;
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
            if (Mesh->IsVisible() && Mesh->GetStaticMesh() && Mesh->IsRegistered())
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
        MakeUniqueObjectName(Wall, Template->GetClass(), TEXT("KadanBuildWallPiece")),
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

bool Show(AActor* Wall, FWall& State)
{
    UActorComponent* AI = BuildAI(Wall);
    if (!AI)
    {
        Restore(Wall, State);
        return false;
    }
    const int32 Need = Int(AI, TEXT("NeedColumnNum"));
    const B::Layout Layout = B::Lay(Need, Float(AI, TEXT("ToOffsetZ")), Int(AI, TEXT("PiecePerPanel"), 1));
    DropPieces(State);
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
    if (Layout.Columns == 0)
        for (UStaticMeshComponent* Mesh : Meshes)
        {
            Mesh->SetVisibility(false);
            State.Hidden.Add(Mesh);
        }
    for (int32 Index = 1; Index < Layout.Columns; ++Index)
        for (UStaticMeshComponent* Mesh : Meshes)
        {
            FTransform At = Mesh->GetComponentTransform();
            At.AddToTranslation(Up * Layout.ColumnHeights[Index]);
            State.Pieces.Add(AddPiece(Wall, Mesh, Parent, At));
        }
    State.bShown = true;
    return true;
}

AActor* WallOf(UObject* Object)
{
    AActor* Actor = Cast<AActor>(Object);
    if (!Actor)
        if (UActorComponent* Component = Cast<UActorComponent>(Object))
            Actor = Component->GetOwner();
    return P4IsBuildWall(Actor) && !Actor->IsTemplate() ? Actor : nullptr;
}

void TakeOut(UObject* Object)
{
    if (AActor* Wall = WallOf(Object))
        if (FWall* State = Walls().Find(TWeakObjectPtr<AActor>(Wall)))
            if (State->bShown && !P4NativePreviewsSuspended())
                Restore(Wall, *State);
}

// A change of one of the wall's components (its AI's height among them) runs the wall's construction again after
// the change is told (UActorComponent::ConsolidatedPostEditChange), which takes the preview's pieces away: the wall
// is drawn on the next frame, after it. A change of the wall itself runs construction before it is told.
void PutBack(UObject* Object)
{
    AActor* Wall = WallOf(Object);
    if (!Wall)
        return;
    if (Object == Wall)
    {
        P4ApplyBuildWallPreview(Wall);
        return;
    }
    Later.Add(Wall);
    if (!LaterHandle.IsValid())
        LaterHandle = FTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
            [](float)
            {
                LaterHandle.Reset();
                const TSet<TWeakObjectPtr<AActor>> Walls = MoveTemp(Later);
                Later.Reset();
                for (const TWeakObjectPtr<AActor>& Wall : Walls)
                    P4ApplyBuildWallPreview(Wall.Get());
                return false;
            }));
}
} // namespace

void FWallUndo::Again()
{
    if (GEditor)
        P4ApplyBuildWallPreviews(GEditor->GetEditorWorldContext().World());
}

bool P4IsBuildWall(const AActor* Actor)
{
    return BuildAI(Actor) != nullptr;
}

bool P4ApplyBuildWallPreview(AActor* Wall)
{
    if (!IsValid(Wall) || !P4IsBuildWall(Wall) || P4NativePreviewsSuspended() || Wall->IsTemplate())
        return false;
    UWorld* World = Wall->GetWorld();
    if (!World || World->WorldType != EWorldType::Editor)
        return false;
    // A preview is not an edit: the wall's level keeps whether it had unsaved changes.
    UPackage* Package = Wall->GetOutermost();
    const bool WasDirty = Package->IsDirty();
    ON_SCOPE_EXIT
    {
        Package->SetDirtyFlag(WasDirty);
    };
    const TWeakObjectPtr<AActor> Weak(Wall);
    FWall& State = Walls().FindOrAdd(Weak);
    if (!State.bExchange)
    {
        State.bExchange = true;
        P4RememberNativePreviewExchange(Wall, TEXT("BuildWall"), [Weak]() { Exchange(Weak); });
    }
    return Show(Wall, State);
}

int32 P4ApplyBuildWallPreviews(UWorld* World)
{
    if (!World || World->WorldType != EWorldType::Editor || P4NativePreviewsSuspended())
        return 0;
    int32 Shown = 0;
    for (ULevel* Level : World->GetLevels())
        if (Level)
            for (AActor* Actor : Level->Actors)
                Shown += P4IsBuildWall(Actor) && P4ApplyBuildWallPreview(Actor);
    return Shown;
}

TArray<UStaticMeshComponent*> P4BuildWallPreviewPieces(AActor* Wall)
{
    TArray<UStaticMeshComponent*> Out;
    if (const FWall* State = Walls().Find(TWeakObjectPtr<AActor>(Wall)))
        for (const TWeakObjectPtr<UStaticMeshComponent>& Piece : State->Pieces)
            if (UStaticMeshComponent* Held = Piece.Get())
                Out.Add(Held);
    return Out;
}

void P4StartBuildWallPreviews()
{
    // Before an option of the wall or of its AI changes, the wall has the map's values, so the construction that
    // follows and the undo record see the map; after it, the wall is drawn again for the new values.
    if (!PreChangeHandle.IsValid())
        PreChangeHandle = FCoreUObjectDelegates::OnPreObjectPropertyChanged.AddLambda(
            [](UObject* Object, const FEditPropertyChain&) { TakeOut(Object); });
    if (!ChangedHandle.IsValid())
        ChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddLambda(
            [](UObject* Object, FPropertyChangedEvent&) { PutBack(Object); });
    if (!GEditor)
        return;
    if (!BeginMoveHandle.IsValid())
        BeginMoveHandle = GEditor->OnBeginObjectMovement().AddLambda([](UObject& Object) { TakeOut(&Object); });
    if (!EndMoveHandle.IsValid())
        EndMoveHandle = GEditor->OnEndObjectMovement().AddLambda([](UObject& Object) { PutBack(&Object); });
    if (!MovedHandle.IsValid())
        MovedHandle = GEditor->OnActorMoved().AddLambda([](AActor* Actor) { P4ApplyBuildWallPreview(Actor); });
    if (!AddedHandle.IsValid() && GEngine)
        AddedHandle = GEngine->OnLevelActorAdded().AddLambda([](AActor* Actor) { P4ApplyBuildWallPreview(Actor); });
    if (!Undo)
    {
        Undo = MakeUnique<FWallUndo>();
        GEditor->RegisterForUndo(Undo.Get());
    }
}

void P4StopBuildWallPreviews()
{
    if (LaterHandle.IsValid())
        FTicker::GetCoreTicker().RemoveTicker(LaterHandle);
    LaterHandle.Reset();
    Later.Reset();
    FCoreUObjectDelegates::OnPreObjectPropertyChanged.Remove(PreChangeHandle);
    FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ChangedHandle);
    PreChangeHandle.Reset();
    ChangedHandle.Reset();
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
}
