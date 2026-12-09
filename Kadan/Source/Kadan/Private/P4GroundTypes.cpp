#include "P4GroundTypes.h"
#include "P4GameNames.h"
#include "P4StockEngineFields.h"
#include "LandscapeProxy.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "P4CreatorSource.h"
#include "P4KadanReadOnly.h"
#include "P4OriginalRecord.h"
#include "P4PlacementExport.h"
#include "P4MapKitCore/terrain_tags.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "PhysicsEngine/BodySetup.h"
#include "Materials/MaterialInterface.h"
#include "ScopedTransaction.h"
#include "UObject/UObjectIterator.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace
{
struct FGroundFields
{
    FStructProperty* Container = nullptr;
    FArrayProperty* Tags = nullptr;
    FStructProperty* Row = nullptr;
    FUInt32Property* Value = nullptr;
    explicit FGroundFields(UClass* Class)
    {
        Container = FindFProperty<FStructProperty>(Class, TEXT("C4TerrainTagContainer"));
        Tags = Container ? FindFProperty<FArrayProperty>(Container->Struct, TEXT("TerrainTags")) : nullptr;
        Row = Tags ? CastField<FStructProperty>(Tags->Inner) : nullptr;
        Value = Row ? FindFProperty<FUInt32Property>(Row->Struct, TEXT("TerrainTag")) : nullptr;
    }
    bool IsValid() const { return Container && Tags && Row && Value; }
    void* Array(UObject* Object) const
    {
        return Tags->ContainerPtrToValuePtr<void>(Container->ContainerPtrToValuePtr<void>(Object));
    }
};

FString SurfaceName(FString Slot)
{
    if (Slot.StartsWith(TEXT("MI_Tag_")))
        Slot = Slot.Mid(7);
    TArray<FString> Parts;
    Slot.ParseIntoArray(Parts, TEXT("_"));
    if (Parts.Num() < 2 || Parts[0] != TEXT("G"))
        return FString();
    FString Name;
    for (int32 Index = 0; Index < Parts[1].Len(); ++Index)
    {
        const TCHAR Letter = Parts[1][Index];
        if (Index && FChar::IsUpper(Letter) && FChar::IsLower(Parts[1][Index - 1]))
            Name += TEXT(' ');
        Name += Letter;
    }
    return Name;
}

bool WriteTagsArray(UStaticMeshComponent* Component, const TArray<uint32>& SlotTags)
{
    FGroundFields Fields(Component->GetClass());
    UStaticMesh* Mesh = Component->GetStaticMesh();
    if (!Fields.IsValid() || !Mesh || !Mesh->StaticMaterials.Num() || SlotTags.Num() != Mesh->StaticMaterials.Num())
        return false;
    FScriptArrayHelper Rows(Fields.Tags, Fields.Array(Component));
    Rows.EmptyAndAddValues(SlotTags.Num());
    for (int32 Index = 0; Index < SlotTags.Num(); ++Index)
        Fields.Value->SetPropertyValue_InContainer(Rows.GetRawPtr(Index), SlotTags[Index]);
    return true;
}

bool SetUniformTag(UStaticMeshComponent* Component, uint32 Tag)
{
    UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
    if (!Mesh || !Mesh->StaticMaterials.Num())
        return false;
    TArray<uint32> Uniform;
    Uniform.Init(Tag, Mesh->StaticMaterials.Num());
    return WriteTagsArray(Component, Uniform);
}

bool ImportedAsset(UObject* Asset)
{
    if (!Asset || P4HasCreatorSource(Asset))
        return false;
    const auto Status = P4QueryOriginalAsset(Asset);
    return Status.IsOriginal() && Status.Error.IsEmpty() && Status.Record.Package == Asset->GetOutermost()->GetName();
}

bool ImportedComponent(UStaticMeshComponent* Component)
{
    if (const AActor* Owner = Component->GetOwner())
    {
        if (!Owner->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
            return P4Kadan::GameActorOf(Owner) != nullptr;
        UObject* Blueprint = Owner->GetClass()->ClassGeneratedBy;
        return ImportedAsset(Blueprint);
    }
    // Blueprint SCS templates do not yet have an actor owner. Their original asset owns them.
    for (UObject* Outer = Component->GetOuter(); Outer && !Outer->IsA<UPackage>(); Outer = Outer->GetOuter())
    {
        if (UClass* Class = Cast<UClass>(Outer))
            if (Class->ClassGeneratedBy)
                return ImportedAsset(Class->ClassGeneratedBy);
        if (Outer->IsAsset())
            return ImportedAsset(Outer);
    }
    return false;
}

bool ValidateCollisionMesh(UStaticMesh* Mesh, const UStaticMeshComponent* TargetComponent, bool& bNeedsTriangleBake,
    FString& Error)
{
    bNeedsTriangleBake = false;
    if (!IsValid(Mesh))
    {
        Error = TEXT("Choose a static mesh before configuring collision.");
        return false;
    }
    if (Mesh->StaticMaterials.Num() < 1 || Mesh->StaticMaterials.Num() > 256)
    {
        Error = TEXT("Give the mesh material slots before configuring collision tags.");
        return false;
    }
    const bool Shapes = Mesh->BodySetup && Mesh->BodySetup->AggGeom.GetElementCount() > 0;
    const bool TerrainCube = Shapes && Mesh->GetPathName() == P4TerrainCubePath;
    if (!TerrainCube && !P4HasIntrinsicGameSource(Mesh) && !P4IsCreatorAsset(Mesh))
    {
        Error = TEXT("Import the surface mesh from your own source file first.");
        return false;
    }
    const bool Triangles = Mesh->ContainsPhysicsTriMeshData(false);
    const bool UsesTriangles =
        Mesh->BodySetup && Mesh->BodySetup->GetCollisionTraceFlag() == CTF_UseComplexAsSimple;
    if ((UsesTriangles && !Triangles) || (!Shapes && !Triangles))
    {
        Error = TEXT(
            "This mesh has no usable collision surface. Enable collision on its mesh sections or import a collision mesh first.");
        return false;
    }
    if (!Shapes && !UsesTriangles)
    {
        if (!P4IsCreatorAsset(Mesh))
        {
            Error = TEXT(
                "This game mesh has no simple collision. Use its game collision mesh or import your own surface mesh.");
            return false;
        }
        if (TargetComponent && TargetComponent->IsSimulatingPhysics())
        {
            Error = TEXT("Turn off Simulate Physics before using this mesh's triangles as terrain collision.");
            return false;
        }
        // The collision change is the mesh's, so it reaches every object using the mesh. A simulating
        // body cannot use triangle collision.
        for (TObjectIterator<UStaticMeshComponent> Other; Other; ++Other)
        {
            if (*Other == TargetComponent || !IsValid(*Other) || Other->GetStaticMesh() != Mesh ||
                !Other->BodyInstance.bSimulatePhysics)
            {
                continue;
            }
            const AActor* Owner = Other->GetOwner();
            Error = (Owner ? Owner->GetName() : Other->GetName()) +
                TEXT(
                    " simulates physics with this mesh. Its triangles cannot be terrain collision while another object simulates with it. Use a copy of the mesh for the terrain.");
            return false;
        }
        bNeedsTriangleBake = true;
    }
    return true;
}

void BakeTriangleCollision(UStaticMesh* Mesh)
{
    // An ordinary file import can have BodySetup but no shapes. Use its
    // actual triangles for static terrain rather than reporting empty collision.
    Mesh->Modify();
    Mesh->CreateBodySetup();
    Mesh->BodySetup->Modify();
    Mesh->BodySetup->CollisionTraceFlag = CTF_UseComplexAsSimple;
    Mesh->BodySetup->InvalidatePhysicsData();
    Mesh->BodySetup->CreatePhysicsMeshes();
    Mesh->CreateNavCollision(true);
    Mesh->MarkPackageDirty();
}

bool ValidateProfileForCollisionComponent(
    FName CollisionProfile, const P4MapKit::TerrainTags::CollisionProfileInfo*& OutInfo, FString& Error)
{
    OutInfo = nullptr;
    if (CollisionProfile == NAME_None)
    {
        Error = TEXT("Choose a Pikmin 4 collision profile.");
        return false;
    }
    const std::string ProfileUtf8(TCHAR_TO_UTF8(*CollisionProfile.ToString()));
    const auto* Info = P4MapKit::TerrainTags::FindCollisionProfile(ProfileUtf8);
    if (!Info)
    {
        Error = FString::Printf(TEXT("Unknown Pikmin 4 collision profile '%s'."), *CollisionProfile.ToString());
        return false;
    }
    if (Info->ForVisualMesh)
    {
        Error = FString::Printf(
            TEXT("'%s' belongs on a visible StaticMeshComponent, not a hidden StaticCollisionComponent."),
            *CollisionProfile.ToString());
        return false;
    }
    FCollisionResponseTemplate Template;
    if (!UCollisionProfile::Get()->GetProfileTemplate(CollisionProfile, Template))
    {
        Error = FString::Printf(
            TEXT("This project does not have the game's '%s' collision profile. Complete game setup first."),
            *CollisionProfile.ToString());
        return false;
    }
    OutInfo = Info;
    return true;
}

bool ValidateCreatorSceneryActor(AActor* Actor, FString& Error)
{
    if (!IsInGameThread() || !IsValid(Actor) || !Actor->GetLevel() ||
        Actor->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || P4IsGameplayActor(Actor))
    {
        Error = TEXT("Select a scenery actor in the editor.");
        return false;
    }
    if (P4Kadan::GameActorOf(Actor))
    {
        Error = TEXT("Collision on original game actors cannot be edited directly. Use scenery you added to the map.");
        return false;
    }
    return true;
}

bool ValidateTags(const TArray<uint32>& SlotTags, int32 ExpectedSlots, FString& Error)
{
    if (SlotTags.Num() != ExpectedSlots)
    {
        Error = FString::Printf(TEXT("Expected %d terrain tag%s (one per material slot), got %d."), ExpectedSlots,
            ExpectedSlots == 1 ? TEXT("") : TEXT("s"), SlotTags.Num());
        return false;
    }
    for (int32 Index = 0; Index < SlotTags.Num(); ++Index)
    {
        if (SlotTags[Index] == 0u || (SlotTags[Index] & P4MapKit::TerrainTags::kCategoryMask) == 0u)
        {
            Error = FString::Printf(
                TEXT("Material slot %d must have a Ground, Wall, or Ceiling category tag (non-zero)."), Index);
            return false;
        }
    }
    return true;
}
} // namespace

UClass* P4StaticCollisionComponentClass()
{
    return LoadClass<UStaticMeshComponent>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".StaticCollisionComponent"));
}

bool P4IsStaticCollisionComponent(const UStaticMeshComponent* Component)
{
    UClass* Class = P4StaticCollisionComponentClass();
    return IsValid(Component) && Class && Component->IsA(Class);
}

bool P4ReadGroundTags(UStaticMeshComponent* Component, TArray<uint32>& Out)
{
    if (!IsInGameThread() || !IsValid(Component))
        return false;
    const FGroundFields Fields(Component->GetClass());
    if (!Fields.IsValid())
        return false;
    FScriptArrayHelper Rows(Fields.Tags, Fields.Array(Component));
    if (Rows.Num() > 256)
        return false;
    TArray<uint32> Values;
    for (int32 Index = 0; Index < Rows.Num(); ++Index)
        Values.Add(Fields.Value->GetPropertyValue_InContainer(Rows.GetRawPtr(Index)));
    Out = MoveTemp(Values);
    return true;
}

bool P4AutoDetectMeshSlotTags(UStaticMesh* Mesh, TArray<uint32>& OutTags, int32& OutMatchedCount)
{
    OutTags.Reset();
    OutMatchedCount = 0;
    if (!IsInGameThread() || !IsValid(Mesh) || !Mesh->StaticMaterials.Num())
        return false;
    OutTags.SetNumZeroed(Mesh->StaticMaterials.Num());
    for (int32 Index = 0; Index < Mesh->StaticMaterials.Num(); ++Index)
    {
        uint32 Parsed = 0u;
        const FString SlotName = Mesh->StaticMaterials[Index].MaterialSlotName.ToString();
        bool Matched = P4MapKit::TerrainTags::ParseSlotName(TCHAR_TO_UTF8(*SlotName), Parsed);
        if (!Matched)
        {
            if (UMaterialInterface* Mat = Mesh->StaticMaterials[Index].MaterialInterface)
                Matched = P4MapKit::TerrainTags::ParseSlotName(TCHAR_TO_UTF8(*Mat->GetName()), Parsed);
        }
        if (Matched)
        {
            OutTags[Index] = Parsed;
            ++OutMatchedCount;
        }
    }
    return OutMatchedCount > 0;
}

TArray<FP4GroundType> P4ImportedGroundTypes()
{
    struct FChoice
    {
        FP4GroundType Type;
        int32 Count = 0;
    };
    TMap<uint32, TMap<uint32, FChoice>> Surfaces;
    if (!IsInGameThread())
        return {};
    for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
    {
        UStaticMeshComponent* Component = *It;
        if (!IsValid(Component))
            continue;
        UStaticMesh* Mesh = Component->GetStaticMesh();
        if (!IsValid(Mesh) || !P4HasIntrinsicGameSource(Mesh) || !ImportedComponent(Component))
            continue;
        TArray<uint32> Tags;
        if (!P4ReadGroundTags(Component, Tags) || Tags.Num() != Mesh->StaticMaterials.Num())
            continue;
        for (int32 Index = 0; Index < Tags.Num(); ++Index)
        {
            const uint32 Tag = Tags[Index];
            if ((Tag & 0xc0000000u) != 0x80000000u)
                continue;
            FString Name = SurfaceName(Mesh->StaticMaterials[Index].MaterialSlotName.ToString());
            if (Name.IsEmpty())
                if (UMaterialInterface* Material = Mesh->StaticMaterials[Index].MaterialInterface)
                    Name = SurfaceName(Material->GetName());
            if (Name.IsEmpty())
                continue;
            FChoice& Choice = Surfaces.FindOrAdd(Tag & 0xffc00000u).FindOrAdd(Tag);
            Choice.Type.Name = Name;
            Choice.Type.Tag = Tag;
            ++Choice.Count;
        }
    }
    // Landscapes use the same captured ground tags; their collision material names the surface.
    for (TObjectIterator<ALandscapeProxy> It; It; ++It)
    {
        ALandscapeProxy* Landscape = *It;
        if (!IsValid(Landscape) || !P4Kadan::GameActorOf(Landscape))
            continue;
        FString Name;
        for (const auto& Field : P4GetStockEngineFields(Landscape))
            if (Field.Name == TEXT("C4CollisionMaterial") && Field.Material)
                Name = SurfaceName(Field.Material->GetName());
        if (Name.IsEmpty())
            Name = TEXT("Ground from ") + Landscape->GetActorLabel();
        TInlineComponentArray<ULandscapeHeightfieldCollisionComponent*> Parts(Landscape);
        for (const auto* Part : Parts)
            for (const auto& Field : P4GetStockEngineFields(Part))
                if (Field.Name == TEXT("C4TerrainTagContainer"))
                    for (uint32 Tag : Field.Tags)
                    {
                        if ((Tag & 0xc0000000u) != 0x80000000u)
                            continue;
                        FChoice& Choice = Surfaces.FindOrAdd(Tag & 0xffc00000u).FindOrAdd(Tag);
                        if (Choice.Type.Name.IsEmpty())
                            Choice.Type.Name = Name;
                        Choice.Type.Tag = Tag;
                        ++Choice.Count;
                    }
    }
    TArray<FP4GroundType> Result;
    for (const auto& Surface : Surfaces)
    {
        const FChoice* Best = nullptr;
        for (const auto& Variant : Surface.Value)
            if (!Best || Variant.Value.Count > Best->Count ||
                (Variant.Value.Count == Best->Count && Variant.Value.Type.Tag < Best->Type.Tag))
                Best = &Variant.Value;
        if (Best)
            Result.Add(Best->Type);
    }
    Result.Sort([](const FP4GroundType& A, const FP4GroundType& B) { return A.Name < B.Name; });
    return Result;
}

bool P4ReadLandscapeTags(ALandscapeProxy* Landscape, TArray<uint32>& OutTags)
{
    OutTags.Reset();
    if (!IsInGameThread() || !IsValid(Landscape))
        return false;
    TInlineComponentArray<ULandscapeHeightfieldCollisionComponent*> Collision(Landscape);
    for (const auto* Part : Collision)
    {
        for (const auto& Field : P4GetStockEngineFields(Part))
        {
            if (Field.Name == TEXT("C4TerrainTagContainer") && Field.Tags.Num() > 0)
            {
                OutTags = Field.Tags;
                return true;
            }
        }
    }
    return false;
}

bool P4SetLandscapeTags(ALandscapeProxy* Landscape, const TArray<uint32>& Tags, FString& Error)
{
    if (!ValidateCreatorSceneryActor(Landscape, Error))
        return false;
    if (!Tags.Num())
    {
        Error = TEXT("Provide at least one ground tag for the landscape.");
        return false;
    }
    for (uint32 Tag : Tags)
    {
        if ((Tag & P4MapKit::TerrainTags::kCategoryMask) != 0x80000000u)
        {
            Error = TEXT("Landscape terrain tags must use the Ground category.");
            return false;
        }
    }
    TInlineComponentArray<ULandscapeHeightfieldCollisionComponent*> Collision(Landscape);
    if (!Collision.Num())
    {
        Error = TEXT("Build the landscape's collision before choosing its ground type.");
        return false;
    }
    for (const auto* Part : Collision)
        if (!P4CanStoreStockEngineField(Part, TEXT("C4TerrainTagContainer")))
        {
            Error = TEXT("This landscape collision cannot hold the game's ground tags.");
            return false;
        }
    const FScopedTransaction Transaction(NSLOCTEXT("Kadan", "LandscapeGroundTags", "Set landscape terrain tags"));
    Landscape->Modify();
    for (auto* Part : Collision)
    {
        FP4StockEngineField Field;
        Field.Name = TEXT("C4TerrainTagContainer");
        if (Tags.Num() == 1)
        {
            int32 Count = 1;
            for (const auto& Existing : P4GetStockEngineFields(Part))
                if (Existing.Name == Field.Name)
                    Count = FMath::Max(1, Existing.Tags.Num());
            Field.Tags.Init(Tags[0], Count);
        }
        else
        {
            Field.Tags = Tags;
        }
        if (!P4SetStockEngineField(Part, Field, Error))
            return false;
    }
    Landscape->MarkPackageDirty();
    Error.Reset();
    return true;
}

bool P4SetComponentCollisionTags(
    UStaticMeshComponent* Component, const TArray<uint32>& SlotTags, FName CollisionProfile, FString& Error)
{
    if (!IsInGameThread() || !IsValid(Component) || !P4IsStaticCollisionComponent(Component))
    {
        Error = TEXT("Select a StaticCollisionComponent to edit its collision tags.");
        return false;
    }
    AActor* Owner = Component->GetOwner();
    if (Owner && P4Kadan::GameActorOf(Owner))
    {
        Error = TEXT("Collision tags on original game actors cannot be edited here.");
        return false;
    }
    UStaticMesh* Mesh = Component->GetStaticMesh();
    if (!IsValid(Mesh))
    {
        Error = TEXT("Assign a static mesh to the collision component first.");
        return false;
    }
    if (!ValidateTags(SlotTags, Mesh->StaticMaterials.Num(), Error))
        return false;

    const P4MapKit::TerrainTags::CollisionProfileInfo* ProfileInfo = nullptr;
    if (CollisionProfile != NAME_None)
    {
        if (!ValidateProfileForCollisionComponent(CollisionProfile, ProfileInfo, Error))
            return false;
    }

    bool bNeedsTriangleBake = false;
    if (!ValidateCollisionMesh(Mesh, Component, bNeedsTriangleBake, Error))
        return false;

    const FScopedTransaction Transaction(
        NSLOCTEXT("Kadan", "SetCollisionTags", "Set Pikmin 4 collision tags and profile"));
    if (Owner)
        Owner->Modify();
    if (bNeedsTriangleBake)
        BakeTriangleCollision(Mesh);
    Component->Modify();
    if (ProfileInfo)
    {
        Component->SetCollisionProfileName(CollisionProfile);
        Component->SetCanEverAffectNavigation(ProfileInfo->AffectsNavigation);
        Component->BodyInstance.FixupData(Component);
    }
    if (!WriteTagsArray(Component, SlotTags))
    {
        Error = TEXT("The game's terrain tags could not be written.");
        return false;
    }
    const bool bRefreshPhysics = Component->IsRegistered() && bNeedsTriangleBake;
    if (!Component->IsRegistered() && Owner && Owner->GetWorld())
        Component->RegisterComponent();
    if (bRefreshPhysics)
        Component->RecreatePhysicsState();
    Component->MarkRenderStateDirty();
    if (Owner)
        Owner->MarkPackageDirty();
    Error.Reset();
    return true;
}

bool P4SetComponentCollisionMesh(UStaticMeshComponent* Component, UStaticMesh* CollisionMesh, FString& Error)
{
    if (!IsInGameThread() || !IsValid(Component) || !P4IsStaticCollisionComponent(Component))
    {
        Error = TEXT("Select a StaticCollisionComponent to change its collision mesh.");
        return false;
    }
    AActor* Owner = Component->GetOwner();
    if (Owner && P4Kadan::GameActorOf(Owner))
    {
        Error = TEXT("Collision on original game actors cannot be edited here.");
        return false;
    }
    bool bNeedsTriangleBake = false;
    if (!ValidateCollisionMesh(CollisionMesh, Component, bNeedsTriangleBake, Error))
        return false;

    // Auto-detect slot tags from the new mesh, preserving existing slot tags or falling back to profile default.
    TArray<uint32> OldTags;
    P4ReadGroundTags(Component, OldTags);
    const std::string ProfileUtf8(TCHAR_TO_UTF8(*Component->GetCollisionProfileName().ToString()));
    const auto* ProfileInfo = P4MapKit::TerrainTags::FindCollisionProfile(ProfileUtf8);
    const uint32 FallbackTag =
        ProfileInfo && ProfileInfo->DefaultTag ? ProfileInfo->DefaultTag : P4SoilGroundTag;

    TArray<uint32> Detected;
    int32 Matched = 0;
    P4AutoDetectMeshSlotTags(CollisionMesh, Detected, Matched);
    TArray<uint32> NewTags;
    NewTags.SetNum(CollisionMesh->StaticMaterials.Num());
    for (int32 Index = 0; Index < NewTags.Num(); ++Index)
    {
        if (Index < Detected.Num() && Detected[Index] != 0u)
            NewTags[Index] = Detected[Index];
        else if (Index < OldTags.Num() && OldTags[Index] != 0u)
            NewTags[Index] = OldTags[Index];
        else
            NewTags[Index] = FallbackTag;
    }

    const FScopedTransaction Transaction(
        NSLOCTEXT("Kadan", "SetCollisionMesh", "Set Pikmin 4 collision mesh"));
    if (Owner)
        Owner->Modify();
    if (bNeedsTriangleBake)
        BakeTriangleCollision(CollisionMesh);
    Component->Modify();
    Component->SetStaticMesh(CollisionMesh);
    if (!WriteTagsArray(Component, NewTags))
    {
        Error = TEXT("The collision component's terrain tags could not be updated for the new mesh.");
        return false;
    }
    if (Component->IsRegistered())
        Component->RecreatePhysicsState();
    Component->MarkRenderStateDirty();
    if (Owner)
        Owner->MarkPackageDirty();
    Error.Reset();
    return true;
}

bool P4AttachCreatorCollisionComponent(AActor* Actor, UStaticMesh* CollisionMesh, FName CollisionProfile,
    const TArray<uint32>& SlotTags, UStaticMeshComponent*& OutComponent, FString& Error)
{
    OutComponent = nullptr;
    if (!ValidateCreatorSceneryActor(Actor, Error))
        return false;
    if (Actor->IsA<ALandscapeProxy>())
    {
        Error = TEXT("Landscapes store terrain tags directly on their landscape collision instead of StaticCollisionComponent.");
        return false;
    }

    UClass* Class = P4StaticCollisionComponentClass();
    if (!Class || !FGroundFields(Class).IsValid())
    {
        Error = TEXT("The game's collision component class is not available. Complete game setup first.");
        return false;
    }

    if (CollisionProfile == NAME_None)
        CollisionProfile = FName(TEXT("CP_Terrain"));
    const P4MapKit::TerrainTags::CollisionProfileInfo* ProfileInfo = nullptr;
    if (!ValidateProfileForCollisionComponent(CollisionProfile, ProfileInfo, Error))
        return false;

    TInlineComponentArray<UStaticMeshComponent*> Parts(Actor);
    TArray<UStaticMeshComponent*> Visual;
    for (UStaticMeshComponent* Part : Parts)
    {
        if (Part && Part->GetClass() == UStaticMeshComponent::StaticClass() && Part->GetStaticMesh())
            Visual.Add(Part);
    }
    if (!CollisionMesh)
    {
        if (Visual.Num() > 0)
            CollisionMesh = Visual[0]->GetStaticMesh();
        else
        {
            Error = TEXT("Choose a collision mesh or select an actor with a static mesh.");
            return false;
        }
    }

    bool bNeedsTriangleBake = false;
    if (!ValidateCollisionMesh(CollisionMesh, nullptr, bNeedsTriangleBake, Error))
        return false;

    TArray<uint32> ResolvedTags;
    if (SlotTags.Num() > 0)
    {
        if (!ValidateTags(SlotTags, CollisionMesh->StaticMaterials.Num(), Error))
            return false;
        ResolvedTags = SlotTags;
    }
    else
    {
        TArray<uint32> Detected;
        int32 Matched = 0;
        P4AutoDetectMeshSlotTags(CollisionMesh, Detected, Matched);
        const uint32 FallbackTag = ProfileInfo->DefaultTag ? ProfileInfo->DefaultTag : P4SoilGroundTag;
        ResolvedTags.SetNum(CollisionMesh->StaticMaterials.Num());
        for (int32 Index = 0; Index < ResolvedTags.Num(); ++Index)
            ResolvedTags[Index] = (Index < Detected.Num() && Detected[Index] != 0u) ? Detected[Index] : FallbackTag;
    }

    USceneComponent* AttachParent =
        Actor->GetRootComponent() ? Actor->GetRootComponent() : (Visual.Num() ? Visual[0] : nullptr);
    const EComponentMobility::Type Mobility = AttachParent ? AttachParent->Mobility : EComponentMobility::Static;

    const FScopedTransaction Transaction(
        NSLOCTEXT("Kadan", "AttachCollisionComponent", "Add Pikmin 4 collision component"));
    Actor->Modify();
    if (bNeedsTriangleBake)
        BakeTriangleCollision(CollisionMesh);

    const FName CompName = MakeUniqueObjectName(Actor, Class, CollisionProfile);
    auto* Collision = NewObject<UStaticMeshComponent>(Actor, Class, CompName, RF_Transactional);
    if (!Collision)
    {
        Error = TEXT("The editor could not create the game's collision component.");
        return false;
    }
    Actor->AddInstanceComponent(Collision);
    Collision->SetMobility(Mobility);
    if (AttachParent)
        Collision->SetupAttachment(AttachParent);
    else
        Actor->SetRootComponent(Collision);
    Collision->SetRelativeTransform(FTransform::Identity);
    Collision->SetStaticMesh(CollisionMesh);
    Collision->SetCollisionProfileName(CollisionProfile);
    Collision->SetCanEverAffectNavigation(ProfileInfo->AffectsNavigation);
    Collision->BodyInstance.FixupData(Collision);
    Collision->SetVisibility(false);
    Collision->SetHiddenInGame(true);
    Collision->CastShadow = false;
    if (!WriteTagsArray(Collision, ResolvedTags))
    {
        Actor->RemoveInstanceComponent(Collision);
        Collision->DestroyComponent();
        Error = TEXT("The game's terrain tags could not be written.");
        return false;
    }

    // Turn off collision on visual meshes when adding a physical collision profile (not query-only profiles like
    // CP_DroneWall), unless the creator explicitly configured CP_Dither on them.
    if (ProfileInfo->Mode != P4MapKit::TerrainTags::CollisionMode::QueryOnly)
    {
        for (UStaticMeshComponent* Vis : Visual)
        {
            if (Vis->GetCollisionProfileName() != FName(TEXT("CP_Dither")) &&
                Vis->GetCollisionEnabled() != ECollisionEnabled::NoCollision)
            {
                Vis->Modify();
                Vis->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            }
        }
    }

    Collision->RegisterComponent();
    if (bNeedsTriangleBake)
        Collision->RecreatePhysicsState();
    Collision->MarkRenderStateDirty();
    Actor->MarkPackageDirty();
    OutComponent = Collision;
    Error.Reset();
    return true;
}

bool P4RemoveCreatorCollisionComponent(UStaticMeshComponent* Component, FString& Error)
{
    if (!IsInGameThread() || !IsValid(Component) || !P4IsStaticCollisionComponent(Component))
    {
        Error = TEXT("Select a StaticCollisionComponent to remove.");
        return false;
    }
    AActor* Owner = Component->GetOwner();
    if (!Owner || P4Kadan::GameActorOf(Owner))
    {
        Error = TEXT("Collision components on original game actors cannot be removed here.");
        return false;
    }
    if (Component->CreationMethod != EComponentCreationMethod::Instance)
    {
        Error = TEXT("Only instance-added collision components can be removed here.");
        return false;
    }
    const FScopedTransaction Transaction(
        NSLOCTEXT("Kadan", "RemoveCollisionComponent", "Remove Pikmin 4 collision component"));
    Owner->Modify();
    Component->Modify();
    // Adding a physical collision component turned the visual meshes' collision off. A query-only one such as
    // CP_DroneWall did not, so removing it has nothing to give back.
    const auto* RemovedInfo = P4MapKit::TerrainTags::FindCollisionProfile(
        TCHAR_TO_UTF8(*Component->GetCollisionProfileName().ToString()));
    const bool bRemovedPhysical =
        !RemovedInfo || RemovedInfo->Mode != P4MapKit::TerrainTags::CollisionMode::QueryOnly;
    Owner->RemoveInstanceComponent(Component);
    Component->DestroyComponent();
    // When the last physical StaticCollisionComponent goes, the visual meshes block again. Only the meshes the
    // add turned off: SetCollisionEnabled leaves the Custom profile, so a mesh on the NoCollision profile (the
    // creator's choice, or camera dither switched off) and a CP_Dither mesh stay as they are.
    bool bKeepMeshesOff = !bRemovedPhysical;
    TInlineComponentArray<UStaticMeshComponent*> Remaining(Owner);
    for (UStaticMeshComponent* Part : Remaining)
    {
        if (!IsValid(Part) || !P4IsStaticCollisionComponent(Part))
            continue;
        const auto* Info = P4MapKit::TerrainTags::FindCollisionProfile(
            TCHAR_TO_UTF8(*Part->GetCollisionProfileName().ToString()));
        if (!Info || Info->Mode != P4MapKit::TerrainTags::CollisionMode::QueryOnly)
        {
            bKeepMeshesOff = true;
            break;
        }
    }
    if (!bKeepMeshesOff)
    {
        for (UStaticMeshComponent* Part : Remaining)
        {
            if (IsValid(Part) && Part->GetClass() == UStaticMeshComponent::StaticClass() &&
                Part->GetCollisionProfileName() == UCollisionProfile::CustomCollisionProfileName &&
                Part->GetCollisionEnabled() == ECollisionEnabled::NoCollision)
            {
                Part->Modify();
                Part->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
            }
        }
    }
    Owner->MarkPackageDirty();
    Error.Reset();
    return true;
}

bool P4SetCreatorVisualDither(UStaticMeshComponent* VisualComponent, bool bEnableDither, FString& Error)
{
    if (!IsInGameThread() || !IsValid(VisualComponent) ||
        VisualComponent->GetClass() != UStaticMeshComponent::StaticClass())
    {
        Error = TEXT("Select a visible StaticMeshComponent to configure CP_Dither.");
        return false;
    }
    AActor* Owner = VisualComponent->GetOwner();
    if (!ValidateCreatorSceneryActor(Owner, Error))
        return false;

    const FName DitherProfile(TEXT("CP_Dither"));
    if (bEnableDither)
    {
        FCollisionResponseTemplate Template;
        if (!UCollisionProfile::Get()->GetProfileTemplate(DitherProfile, Template))
        {
            Error = TEXT("This project does not have the game's 'CP_Dither' collision profile. Complete game setup first.");
            return false;
        }
    }

    const FScopedTransaction Transaction(
        NSLOCTEXT("Kadan", "SetVisualDither", "Toggle Pikmin 4 camera dither (CP_Dither)"));
    Owner->Modify();
    VisualComponent->Modify();
    if (bEnableDither)
    {
        VisualComponent->SetCollisionProfileName(DitherProfile);
        VisualComponent->SetCanEverAffectNavigation(false);
        VisualComponent->BodyInstance.FixupData(VisualComponent);
    }
    else
    {
        VisualComponent->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
        VisualComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        VisualComponent->SetCanEverAffectNavigation(false);
    }
    VisualComponent->MarkRenderStateDirty();
    Owner->MarkPackageDirty();
    Error.Reset();
    return true;
}

bool P4SetCreatorGroundType(AActor* Actor, const FP4GroundType& Type, FString& Error)
{
    if (!IsInGameThread() || !IsValid(Actor) || !Actor->GetLevel() ||
        Actor->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || P4IsGameplayActor(Actor))
    {
        Error = TEXT("Select a scenery actor in the editor.");
        return false;
    }
    if ((Type.Tag & 0xc0000000u) != 0x80000000u)
    {
        Error = TEXT("Choose a ground type from the game's collision.");
        return false;
    }
    if (P4Kadan::GameActorOf(Actor))
    {
        Error = TEXT("Use this ground type on scenery you added to the map.");
        return false;
    }
    if (ALandscapeProxy* Landscape = Cast<ALandscapeProxy>(Actor))
    {
        return P4SetLandscapeTags(Landscape, TArray<uint32>{Type.Tag}, Error);
    }
    UClass* Class = P4StaticCollisionComponentClass();
    if (!Class || !FGroundFields(Class).IsValid())
    {
        Error = TEXT("The game's ground collision class is not available. Complete game setup first.");
        return false;
    }
    TInlineComponentArray<UStaticMeshComponent*> Parts(Actor);
    TArray<UStaticMeshComponent*> Native, Visual;
    for (UStaticMeshComponent* Part : Parts)
        if (Part && Part->GetStaticMesh())
        {
            if (Part->IsA(Class))
                Native.Add(Part);
            else if (Part->GetClass() == UStaticMeshComponent::StaticClass())
                Visual.Add(Part);
        }
    if (!Native.Num() && !Visual.Num())
    {
        Error = TEXT("The selected actor has no supported static mesh surface.");
        return false;
    }
    FCollisionResponseTemplate Profile;
    if (!UCollisionProfile::Get()->GetProfileTemplate(FName(TEXT("CP_Terrain")), Profile))
    {
        Error = TEXT("This project needs the game's terrain collision profile. Complete game setup first.");
        return false;
    }
    TArray<UStaticMesh*> TriangleSurfaces;
    for (UStaticMeshComponent* Part : Native.Num() ? Native : Visual)
    {
        UStaticMesh* Mesh = Part->GetStaticMesh();
        if (Part->IsA(Class) && Part->GetCollisionEnabled() == ECollisionEnabled::NoCollision)
        {
            Error = TEXT("Enable collision on the existing terrain component before choosing its ground type.");
            return false;
        }
        bool bNeedsTriangleBake = false;
        if (!ValidateCollisionMesh(Mesh, Part, bNeedsTriangleBake, Error))
            return false;
        if (bNeedsTriangleBake)
            TriangleSurfaces.AddUnique(Mesh);
    }
    const FScopedTransaction Transaction(NSLOCTEXT("Kadan", "GroundType", "Set game ground type"));
    Actor->Modify();
    for (UStaticMesh* Mesh : TriangleSurfaces)
        BakeTriangleCollision(Mesh);
    if (!Native.Num())
        for (UStaticMeshComponent* Part : Visual)
        {
            const FName Name = MakeUniqueObjectName(Actor, Class, TEXT("GameGroundCollision"));
            auto* Collision = NewObject<UStaticMeshComponent>(Actor, Class, Name, RF_Transactional);
            if (!Collision)
            {
                Error = TEXT("The editor could not create the game's collision component.");
                return false;
            }
            Actor->AddInstanceComponent(Collision);
            Collision->SetMobility(Part->Mobility);
            Collision->SetupAttachment(Part);
            Collision->SetRelativeTransform(FTransform::Identity);
            Collision->SetStaticMesh(Part->GetStaticMesh());
            Collision->SetCollisionProfileName(FName(TEXT("CP_Terrain")));
            if (Collision->GetCollisionObjectType() != ECC_WorldStatic)
                Collision->SetCollisionObjectType(ECC_WorldStatic);
            Collision->SetCanEverAffectNavigation(true);
            Collision->SetVisibility(false);
            Collision->SetHiddenInGame(true);
            Collision->CastShadow = false;
            if (Part->GetCollisionProfileName() != FName(TEXT("CP_Dither")))
            {
                Part->Modify();
                Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            }
            Native.Add(Collision);
        }
    for (UStaticMeshComponent* Part : Native)
    {
        Part->Modify();
        if (!SetUniformTag(Part, Type.Tag))
        {
            Error = TEXT("The game's ground tags could not be written.");
            return false;
        }
        const bool RefreshPhysics = Part->IsRegistered() && TriangleSurfaces.Contains(Part->GetStaticMesh());
        Part->RegisterComponent();
        if (RefreshPhysics)
            Part->RecreatePhysicsState();
        Part->MarkRenderStateDirty();
    }
    Actor->MarkPackageDirty();
    Error.Reset();
    return true;
}
