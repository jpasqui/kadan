// The gate wall preview: what the game's wall build does when a gate begins play, drawn in the editor.
#include "P4GateWallPreview.h"
#include "P4NativeConstructionPreview.h"
#include "P4StockEngineFields.h"
#include "P4MapKitCore/gate_wall.h"
#include "AI/NavigationSystemBase.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "EditorUndoClient.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"

namespace
{
namespace G = P4MapKit::GateWall;

// What the map holds of a component the preview moves, hides or stretches.
struct FOwn
{
    FVector Location = FVector::ZeroVector, Scale = FVector::OneVector, Extent = FVector::ZeroVector;
    bool bVisible = true;
};

struct FGate
{
    // By component name: construction makes a gate's components again, and the map's values stay the ones read
    // before the preview first changed them.
    TMap<FName, FOwn> Own;
    TArray<TWeakObjectPtr<UStaticMeshComponent>> Pieces;
    bool bShown = false;
    bool bExchange = false;
};

TMap<TWeakObjectPtr<AActor>, FGate>& Gates()
{
    static TMap<TWeakObjectPtr<AActor>, FGate> Held;
    return Held;
}

FDelegateHandle PreChangeHandle, ChangedHandle, BeginMoveHandle, EndMoveHandle, MovedHandle, AddedHandle;

// An undo or redo puts the gates' components back as the transaction recorded them: they are drawn again after.
class FGateUndo final : public FEditorUndoClient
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
TUniquePtr<FGateUndo> Undo;

bool DerivesNative(const UClass* Class, const TCHAR* Name)
{
    for (; Class; Class = Class->GetSuperClass())
        if (Class->HasAnyClassFlags(CLASS_Native) && Class->GetName() == Name)
            return true;
    return false;
}

template <class TProperty> TProperty* Field(const AActor* Actor, const TCHAR* Name)
{
    return FindFProperty<TProperty>(Actor->GetClass(), Name);
}

int32 Int(const AActor* Actor, const TCHAR* Name)
{
    const FIntProperty* Property = Field<FIntProperty>(Actor, Name);
    return Property ? Property->GetPropertyValue_InContainer(Actor) : 0;
}

float Float(const AActor* Actor, const TCHAR* Name)
{
    const FFloatProperty* Property = Field<FFloatProperty>(Actor, Name);
    return Property ? Property->GetPropertyValue_InContainer(Actor) : 0.f;
}

bool Bool(const AActor* Actor, const TCHAR* Name)
{
    const FBoolProperty* Property = Field<FBoolProperty>(Actor, Name);
    return Property && Property->GetPropertyValue_InContainer(Actor);
}

// A mesh list of the gate's class, as the game reads it: a TArray of static meshes.
TArray<UStaticMesh*> Meshes(const AActor* Actor, const TCHAR* Name)
{
    TArray<UStaticMesh*> Out;
    const FArrayProperty* Property = Field<FArrayProperty>(Actor, Name);
    const FObjectPropertyBase* Inner = Property ? CastField<FObjectPropertyBase>(Property->Inner) : nullptr;
    if (!Inner)
        return Out;
    FScriptArrayHelper Items(Property, Property->ContainerPtrToValuePtr<void>(Actor));
    for (int32 Index = 0; Index < Items.Num(); ++Index)
        Out.Add(Cast<UStaticMesh>(Inner->GetObjectPropertyValue(Items.GetRawPtr(Index))));
    return Out;
}

bool Tagged(const UActorComponent* Component, const TCHAR* Tag)
{
    return Component && Component->ComponentHasTag(FName(Tag));
}

bool OwnPiece(const FGate& State, const UActorComponent* Component)
{
    return State.Pieces.ContainsByPredicate(
        [&](const TWeakObjectPtr<UStaticMeshComponent>& Piece) { return Piece.Get() == Component; });
}

// The map's values of a component, read the first time the preview touches it.
void Keep(FGate& State, USceneComponent* Component)
{
    if (State.Own.Contains(Component->GetFName()))
        return;
    FOwn& Own = State.Own.Add(Component->GetFName());
    Own.Location = Component->GetRelativeLocation();
    Own.Scale = Component->GetRelativeScale3D();
    // Effective visibility also includes HiddenInGame and the visibility of the streaming level.
    Own.bVisible = Component->GetVisibleFlag();
    if (const UBoxComponent* Box = Cast<UBoxComponent>(Component))
        Own.Extent = Box->GetUnscaledBoxExtent();
}

void Moved(USceneComponent* Component)
{
    Component->MarkRenderStateDirty();
    FNavigationSystem::UpdateComponentData(*Component);
}

void Place(FGate& State, USceneComponent* Component, const FVector& Location)
{
    Keep(State, Component);
    if (!Component->GetRelativeLocation().Equals(Location, 0.001f))
        Component->SetRelativeLocation(Location);
    Moved(Component);
}

void Stretch(FGate& State, UBoxComponent* Box, const FVector& Location, const FVector& Extent)
{
    Keep(State, Box);
    Box->SetBoxExtent(Extent, false);
    Place(State, Box, Location);
}

void DropPieces(FGate& State)
{
    for (const TWeakObjectPtr<UStaticMeshComponent>& Piece : State.Pieces)
        if (UStaticMeshComponent* Held = Piece.Get())
            Held->DestroyComponent();
    State.Pieces.Reset();
}

// The map's own values again, and no pieces of the preview's.
void Restore(AActor* Gate, FGate& State)
{
    DropPieces(State);
    TInlineComponentArray<USceneComponent*> Parts(Gate);
    for (USceneComponent* Part : Parts)
    {
        const FOwn* Own = Part ? State.Own.Find(Part->GetFName()) : nullptr;
        if (!Own)
            continue;
        if (UBoxComponent* Box = Cast<UBoxComponent>(Part))
            Box->SetBoxExtent(Own->Extent, false);
        Part->SetRelativeScale3D(Own->Scale);
        Part->SetRelativeLocation(Own->Location);
        // SetRelativeLocation round-trips through world space via MoveComponent and can introduce ~1e-5
        // drift under rotated parents, breaking delta-serialization against the Blueprint template.
        Part->SetRelativeScale3D_Direct(Own->Scale);
        Part->SetRelativeLocation_Direct(Own->Location);
        Part->UpdateComponentToWorld();
        Part->SetVisibility(Own->bVisible);
        Moved(Part);
    }
    State.bShown = false;
}

bool Show(AActor* Gate, FGate& State);

// Saves and exports take the preview out and put it back through this.
void Exchange(const TWeakObjectPtr<AActor>& Weak)
{
    AActor* Gate = Weak.Get();
    FGate* State = Gate ? Gates().Find(Weak) : nullptr;
    if (!State)
        return;
    if (P4NativePreviewsSuspended())
        Restore(Gate, *State);
    else
        Show(Gate, *State);
}

UStaticMeshComponent* Template(AActor* Gate)
{
    TInlineComponentArray<UStaticMeshComponent*> Meshes(Gate);
    for (UStaticMeshComponent* Mesh : Meshes)
        if (Mesh && Mesh->GetName().Contains(TEXT("Mesh_Inside_00"), ESearchCase::IgnoreCase))
            return Mesh;
    for (UStaticMeshComponent* Mesh : Meshes)
        if (Tagged(Mesh, TEXT("PostureMesh")))
            return Mesh;
    return nullptr;
}

// What a gate's class and options make of its wall.
struct FWall
{
    UStaticMeshComponent* Inside = nullptr;
    G::Layout Layout;
    TArray<UStaticMesh*> Lists[3], Ground;

    UStaticMesh* MeshOf(const G::Piece& Spec) const
    {
        if (Spec.Ground)
            return Ground.IsValidIndex(Spec.Bucket) ? Ground[Spec.Bucket] : nullptr;
        return Lists[Spec.Bucket].Num() ? Lists[Spec.Bucket].Last() : nullptr;
    }
};

// False when the gate's class adds no walls (bAddWall).
bool ReadWall(AActor* Gate, FWall& Out)
{
    Out.Inside = Bool(Gate, TEXT("bAddWall")) ? Template(Gate) : nullptr;
    if (!Out.Inside)
        return false;
    G::Options In;
    In.AddWallNum = Int(Gate, TEXT("AddWallNum"));
    In.WallWidth = Float(Gate, TEXT("WallWidth"));
    In.OutSideLWidth = Float(Gate, TEXT("OutSideLWidth"));
    In.OutSideRWidth = Float(Gate, TEXT("OutSideRWidth"));
    In.PillarWidth = Float(Gate, TEXT("PillarWidth"));
    In.UseHigherNavBox = Bool(Gate, TEXT("bUseHigherNavBox"));
    Out.Ground = Meshes(Gate, TEXT("GroundMeshList"));
    In.GroundMeshes = Out.Ground.Num();
    Out.Layout = G::Lay(In);
    Out.Lists[0] = Meshes(Gate, TEXT("AddWallMesh05"));
    Out.Lists[1] = Meshes(Gate, TEXT("AddWallMesh02"));
    Out.Lists[2] = Meshes(Gate, TEXT("AddWallMesh01"));
    return true;
}

// What the game's wall build moves (gate_wall.h): the preview and a cook place these parts. False for another part.
bool BuiltPlace(const USceneComponent* Part, const G::Layout& Wall, FVector& Location)
{
    if (Tagged(Part, TEXT("OutSideR")) || Tagged(Part, TEXT("GroundOutSideR")))
        Location.X = Wall.OutSideRX;
    else if (Tagged(Part, TEXT("PillarL")))
        Location.X = Wall.PillarLX;
    else if (Tagged(Part, TEXT("PillarR")))
        Location.X = Wall.PillarRX;
    else
        return false;
    return true;
}

// The boxes the wall build stretches.
bool BuiltBox(const UBoxComponent* Box, const G::Layout& Wall, FVector& Location, FVector& Extent)
{
    const auto Vector = [](const G::Vec& In) { return FVector(In.X, In.Y, In.Z); };
    if (Tagged(Box, TEXT("Nav_Box")))
    {
        Location = Vector(Wall.NavBoxLocation);
        Extent = Vector(Wall.NavBoxExtent);
    }
    else if (Tagged(Box, TEXT("LaterTaskTrigger")))
    {
        Location = Vector(Wall.LaterTaskLocation);
        Extent = Vector(Wall.LaterTaskExtent);
    }
    else
        return false;
    return true;
}

// A piece as the game adds one: a mesh component of the template's kind with the template's game options and
// materials, the bucket's last mesh and the piece's tags, made by construction (UserConstructionScript). The engine's
// own fields of the template (its attachments among them) are not copied. It is not registered.
UStaticMeshComponent* MakePiece(
    AActor* Gate, const FWall& Wall, const G::Piece& Spec, const FVector& InsideAt, FName Name, EObjectFlags Flags)
{
    UStaticMeshComponent* Template = Wall.Inside;
    UStaticMeshComponent* Piece = NewObject<UStaticMeshComponent>(Gate, Template->GetClass(), Name, Flags);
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
    Piece->ComponentTags.Reset();
    for (const std::string& Tag : Spec.Tags)
        Piece->ComponentTags.Add(FName(UTF8_TO_TCHAR(Tag.c_str())));
    Piece->SetMobility(EComponentMobility::Movable);
    Piece->SetCanEverAffectNavigation(false);
    Piece->SetStaticMesh(Wall.MeshOf(Spec));
    const FVector Location =
        Spec.Ground ? FVector(InsideAt.X + Spec.X, InsideAt.Y, InsideAt.Z) : FVector(Spec.X, 0.f, 0.f);
    Piece->SetRelativeTransform(FTransform(FQuat::Identity, Location, FVector::OneVector));
    Piece->SetVisibility(true);
    Piece->SetupAttachment(Spec.Ground ? Gate->GetRootComponent() : Template);
    return Piece;
}

// A piece of the preview's, which no save holds (transient).
UStaticMeshComponent* AddPiece(AActor* Gate, const FWall& Wall, const G::Piece& Spec, const FVector& InsideAt)
{
    UStaticMeshComponent* Piece = MakePiece(Gate, Wall, Spec, InsideAt,
        MakeUniqueObjectName(Gate, Wall.Inside->GetClass(), TEXT("KadanGateWallPiece")),
        RF_Transient | RF_TextExportTransient | RF_DuplicateTransient | RF_NonPIEDuplicateTransient);
    Piece->bIsEditorOnly = true;
    Piece->RegisterComponent();
    return Piece;
}

// Whether the gate's saved pieces are the ones its length builds: each with its tags and a mesh.
bool HasBuiltPieces(const TArray<USceneComponent*>& Saved, const G::Layout& Wall)
{
    const auto Line = [](TArray<FString> Tags)
    {
        Tags.Sort();
        return FString::Join(Tags, TEXT(","));
    };
    TArray<FString> Has, Needs;
    for (const USceneComponent* Part : Saved)
    {
        const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Part);
        if (!Mesh || !Mesh->GetStaticMesh())
            return false;
        TArray<FString> Tags;
        for (const FName& Tag : Part->ComponentTags)
            Tags.Add(Tag.ToString());
        Has.Add(Line(MoveTemp(Tags)));
    }
    for (const G::Piece& Spec : Wall.Pieces)
    {
        TArray<FString> Tags;
        for (const std::string& Tag : Spec.Tags)
            Tags.Add(UTF8_TO_TCHAR(Tag.c_str()));
        Needs.Add(Line(MoveTemp(Tags)));
    }
    Has.Sort();
    Needs.Sort();
    return Has == Needs;
}

bool Show(AActor* Gate, FGate& State)
{
    FWall Built;
    if (!ReadWall(Gate, Built))
    {
        Restore(Gate, State);
        return false;
    }
    UStaticMeshComponent* Inside = Built.Inside;
    const G::Layout& Wall = Built.Layout;

    DropPieces(State);
    TInlineComponentArray<USceneComponent*> Parts(Gate);
    // The physics component's place, before the preview moves it: the inside collision follows it.
    USceneComponent* Physics = nullptr;
    for (USceneComponent* Part : Parts)
        if (Tagged(Part, TEXT("Physics")))
        {
            Physics = Part;
            break;
        }
    const FOwn* PhysicsOwn = Physics ? State.Own.Find(Physics->GetFName()) : nullptr;
    const float PhysicsX = PhysicsOwn ? PhysicsOwn->Location.X : Physics ? Physics->GetRelativeLocation().X : 0.f;
    const float InsideX = PhysicsX + Wall.Middle;
    USceneComponent* FarSide = nullptr;
    USceneComponent* InsideCollision = nullptr;
    for (USceneComponent* Part : Parts)
    {
        if (!Part || OwnPiece(State, Part))
            continue;
        FVector At = State.Own.Contains(Part->GetFName()) ? State.Own[Part->GetFName()].Location
                                                          : Part->GetRelativeLocation();
        if (BuiltPlace(Part, Wall, At))
        {
            Place(State, Part, At);
            if (Tagged(Part, TEXT("OutSideR")))
                FarSide = Part;
        }
        else if (Part == Physics)
            Place(State, Part, FVector(InsideX, At.Y, At.Z));
        // The gate's ground mesh ends at the wall's middle too (gate_wall.h: seen in the game, not read from its code).
        else if (Tagged(Part, TEXT("FixedGroundMesh")))
            Place(State, Part, FVector(InsideX, At.Y, At.Z));
        else if (Tagged(Part, TEXT("AddWall")) || Tagged(Part, TEXT("AddGround")))
        {
            // The pieces the map's level holds give way to the preview's.
            Keep(State, Part);
            Part->SetVisibility(false);
        }
        if (UBoxComponent* Box = Cast<UBoxComponent>(Part))
        {
            FVector Location, Extent;
            if (BuiltBox(Box, Wall, Location, Extent))
                Stretch(State, Box, Location, Extent);
        }
        if (Tagged(Part, TEXT("Col_Inside")))
        {
            Keep(State, Part);
            const FOwn& Own = State.Own[Part->GetFName()];
            Part->SetRelativeScale3D(FVector(Wall.InsideScaleX, 1.f, 1.f));
            Place(State, Part, FVector(InsideX, Own.Location.Y, Own.Location.Z));
            InsideCollision = Part;
        }
    }
    // The ground collision takes the inside one's scale and place, the far side's collision the far side's place.
    for (USceneComponent* Part : Parts)
    {
        if (!Part || OwnPiece(State, Part))
            continue;
        if (InsideCollision && Tagged(Part, TEXT("Col_Ground")))
        {
            Keep(State, Part);
            Part->SetRelativeScale3D(InsideCollision->GetRelativeScale3D());
            Place(State, Part, InsideCollision->GetRelativeLocation());
        }
        else if (FarSide && Tagged(Part, TEXT("Col_OutsideR")))
            Place(State, Part, FarSide->GetRelativeLocation());
    }

    const FOwn* InsideOwn = State.Own.Find(Inside->GetFName());
    const FVector InsideAt = InsideOwn ? InsideOwn->Location : Inside->GetRelativeLocation();
    for (const G::Piece& Spec : Wall.Pieces)
        State.Pieces.Add(AddPiece(Gate, Built, Spec, InsideAt));
    State.bShown = true;
    return true;
}

AActor* GateOf(UObject* Object)
{
    AActor* Actor = Cast<AActor>(Object);
    if (UActorComponent* Component = Cast<UActorComponent>(Object))
        Actor = Component->GetOwner();
    return P4IsGateWall(Actor) && !Actor->IsTemplate() ? Actor : nullptr;
}

void TakeOut(UObject* Object)
{
    if (AActor* Gate = GateOf(Object))
        if (FGate* State = Gates().Find(TWeakObjectPtr<AActor>(Gate)))
            if (State->bShown && !P4NativePreviewsSuspended())
                Restore(Gate, *State);
}

void PutBack(UObject* Object)
{
    AActor* Gate = GateOf(Object);
    if (!Gate)
        return;
    if (Object == Gate)
        P4ApplyGateWallPreview(Gate);
    else
        P4QueueBuildPreview(Gate);
}
} // namespace

void FGateUndo::Again()
{
    if (GEditor)
        P4ApplyGateWallPreviews(GEditor->GetEditorWorldContext().World());
}

bool P4IsGateWall(const AActor* Actor)
{
    return Actor && DerivesNative(Actor->GetClass(), TEXT("VarGateBaseActor"));
}

bool P4ApplyGateWallPreview(AActor* Gate)
{
    if (!IsValid(Gate) || !P4IsGateWall(Gate) || P4NativePreviewsSuspended() || Gate->IsTemplate())
        return false;
    UWorld* World = Gate->GetWorld();
    if (!World || World->WorldType != EWorldType::Editor)
        return false;
    // A preview is not an edit: the gate's level keeps whether it had unsaved changes.
    UPackage* Package = Gate->GetOutermost();
    const bool WasDirty = Package->IsDirty();
    ON_SCOPE_EXIT
    {
        Package->SetDirtyFlag(WasDirty);
    };
    const TWeakObjectPtr<AActor> Weak(Gate);
    FGate& State = Gates().FindOrAdd(Weak);
    if (!State.bExchange)
    {
        State.bExchange = true;
        P4RememberNativePreviewExchange(Gate, TEXT("GateWall"), [Weak]() { Exchange(Weak); });
    }
    return Show(Gate, State);
}

int32 P4ApplyGateWallPreviews(UWorld* World)
{
    if (!World || World->WorldType != EWorldType::Editor || P4NativePreviewsSuspended())
        return 0;
    int32 Shown = 0;
    for (ULevel* Level : World->GetLevels())
        if (Level)
            for (AActor* Actor : Level->Actors)
                Shown += P4IsGateWall(Actor) && P4ApplyGateWallPreview(Actor);
    return Shown;
}

TArray<UStaticMeshComponent*> P4GateWallPreviewPieces(AActor* Gate)
{
    TArray<UStaticMeshComponent*> Out;
    if (const FGate* State = Gates().Find(TWeakObjectPtr<AActor>(Gate)))
        for (const TWeakObjectPtr<UStaticMeshComponent>& Piece : State->Pieces)
            if (UStaticMeshComponent* Held = Piece.Get())
                Out.Add(Held);
    return Out;
}

FP4CookGateWalls::FP4CookGateWalls(UWorld* World)
{
    if (!World || !World->PersistentLevel)
        return;
    for (AActor* Gate : World->PersistentLevel->Actors)
    {
        // A gate left out of the cooked level is in a placement list, and the game builds its wall.
        FWall Wall;
        if (!IsValid(Gate) || Gate->HasAnyFlags(RF_Transient) || Gate->IsEditorOnly() || !P4IsGateWall(Gate) ||
            !ReadWall(Gate, Wall))
            continue;
        UPackage* Package = Gate->GetOutermost();
        const bool WasDirty = Package->IsDirty();
        const FVector InsideAt = Wall.Inside->GetRelativeLocation();
        FBuilt& Built = Gates.AddDefaulted_GetRef();
        Built.Gate = Gate;
        TInlineComponentArray<USceneComponent*> Parts(Gate);
        TArray<USceneComponent*> Saved;
        // The values alone are written: nothing of the level's lighting, drawing or navigation is made again.
        for (USceneComponent* Part : Parts)
        {
            if (!Part || Part->HasAnyFlags(RF_Transient))
                continue;
            if (Tagged(Part, TEXT("AddWall")) || Tagged(Part, TEXT("AddGround")))
            {
                Saved.Add(Part);
                continue;
            }
            UBoxComponent* Box = Cast<UBoxComponent>(Part);
            FPart Own{Part, Part->GetRelativeLocation(), Box ? Box->GetUnscaledBoxExtent() : FVector::ZeroVector};
            FVector Location = Own.Location, Extent = Own.Extent;
            const bool bMoved = BuiltPlace(Part, Wall.Layout, Location);
            const bool bStretched = Box && BuiltBox(Box, Wall.Layout, Location, Extent);
            if (!bMoved && !bStretched)
                continue;
            Built.Parts.Add(Own);
            Part->SetRelativeLocation_Direct(Location);
            if (bStretched)
                Box->InitBoxExtent(Extent);
        }
        if (!HasBuiltPieces(Saved, Wall.Layout))
        {
            for (USceneComponent* Part : Saved)
            {
                // Nothing else may hold it while it is out of the gate's list.
                Built.LeftOut.Emplace(Part);
                TArray<UObject*> Objects;
                GetObjectsWithOuter(Part, Objects, true);
                Objects.Add(Part);
                for (UObject* Object : Objects)
                    if (!Object->HasAnyFlags(RF_Transient))
                    {
                        Object->SetFlags(RF_Transient);
                        Built.Marked.Add(Object);
                    }
            }
            for (UActorComponent* Component : Gate->BlueprintCreatedComponents)
                Built.Created.Add(Component);
            Gate->BlueprintCreatedComponents.RemoveAll([&](UActorComponent* Component)
                { return Saved.Contains(Cast<USceneComponent>(Component)); });
            const TArray<FP4StockEngineField> Fields = P4GetStockEngineFields(Wall.Inside);
            for (const G::Piece& Spec : Wall.Layout.Pieces)
            {
                // The same name in every export.
                FName Name(*FString::Printf(
                    TEXT("KadanBuilt%s_%d_%d"), Spec.Ground ? TEXT("Ground") : TEXT("Wall"), Spec.Bucket, Spec.Index));
                if (StaticFindObjectFast(nullptr, Gate, Name))
                    Name = MakeUniqueObjectName(Gate, Wall.Inside->GetClass(), Name);
                UStaticMeshComponent* Piece = MakePiece(Gate, Wall, Spec, InsideAt, Name, RF_NoFlags);
                Built.Pieces.Add(Piece);
                // A save of the gate reaches its construction's components through this list.
                Gate->BlueprintCreatedComponents.AddUnique(Piece);
                // The game's own fields of the engine's classes, which the editor keeps beside a component.
                for (const FP4StockEngineField& Field : Fields)
                {
                    FString Error;
                    if (!P4SetStockEngineField(Piece, Field, Error))
                        UE_LOG(LogTemp, Warning, TEXT("Kadan could not give %s its %s: %s"), *Piece->GetPathName(),
                            *Field.Name.ToString(), *Error);
                }
            }
            Built.bPieces = true;
        }
        Package->SetDirtyFlag(WasDirty);
    }
}

FP4CookGateWalls::~FP4CookGateWalls()
{
    for (FBuilt& Built : Gates)
    {
        AActor* Gate = Built.Gate.Get();
        UPackage* Package = Gate ? Gate->GetOutermost() : nullptr;
        const bool WasDirty = Package && Package->IsDirty();
        for (const TWeakObjectPtr<UStaticMeshComponent>& Weak : Built.Pieces)
            if (UStaticMeshComponent* Piece = Weak.Get())
            {
                Piece->DestroyComponent();
                // Its name is free for the next export.
                Piece->Rename(nullptr, GetTransientPackage(),
                    REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
            }
        for (const TWeakObjectPtr<UObject>& Object : Built.Marked)
            if (Object.IsValid())
                Object->ClearFlags(RF_Transient);
        if (Gate && Built.bPieces)
        {
            Gate->BlueprintCreatedComponents.Reset();
            for (const TWeakObjectPtr<UActorComponent>& Component : Built.Created)
                Gate->BlueprintCreatedComponents.Add(Component.Get());
        }
        for (const FPart& Own : Built.Parts)
            if (USceneComponent* Part = Own.Part.Get())
            {
                Part->SetRelativeLocation_Direct(Own.Location);
                if (UBoxComponent* Box = Cast<UBoxComponent>(Part))
                    Box->InitBoxExtent(Own.Extent);
            }
        if (Package)
            Package->SetDirtyFlag(WasDirty);
    }
}

void P4StartGateWallPreviews()
{
    // Before an option changes, the gate has the map's values, so the construction that follows and the undo
    // record see the map; after it, the wall is drawn again for the new values.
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
        MovedHandle = GEditor->OnActorMoved().AddLambda([](AActor* Actor) { P4ApplyGateWallPreview(Actor); });
    if (!AddedHandle.IsValid() && GEngine)
        AddedHandle = GEngine->OnLevelActorAdded().AddLambda([](AActor* Actor) { P4ApplyGateWallPreview(Actor); });
    if (!Undo)
    {
        Undo = MakeUnique<FGateUndo>();
        GEditor->RegisterForUndo(Undo.Get());
    }
}

void P4StopGateWallPreviews()
{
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
