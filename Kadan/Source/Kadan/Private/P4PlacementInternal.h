// What the placement export files share: the helpers more than one of them uses.
#pragma once
#include "P4PlacementExport.h"
#include "P4GamePaths.h"
#include "P4GameNames.h"
#include "P4AddedContent.h"
#include "P4LevelChanges.h"
#include "P4MapKitCore/explore_counts.h"
#include "P4MapKitCore/placement_params.h"
#include "P4MapKitCore/property_decoder.h"
#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Level.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/EnumProperty.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UnrealType.h"

namespace P4PlacementDetail
{
namespace P = P4MapKit::Placement;
using P4MapKit::FDecodedValue;
UClass* GameClass(const TCHAR* Name);
std::string Utf8(const FString& Text);
FString Wide(const std::string& Text);
bool Derives(const UClass* Class, const TCHAR* Native);
UObject* OwnerOf(AActor* Actor, const P::SlotName& Slot);
UActorComponent* ChainComponentOf(AActor* Actor);
bool Writable(UObject* Owner, const P::SlotName& Slot, const P::Context& Context);
// The property of Object a field's path starts with, by the rules Resolve follows; null for a path through the actor's
// components (PlacedActor) or one Object has no property for.
FProperty* TopOption(UObject* Object, const FString& Path);
// The properties of one of the actor's objects (the actor or a component) that the blobs of its placement row hold,
// with whether Kadan can write each one's blob. New placements also require a writer for the fields the game
// takes from the actor's components.
TArray<TPair<FProperty*, bool>> HeldOptions(
    AActor* Actor, UObject* Object, const P::Context& Context, bool bNewPlacement = false);
// A property of the game's (its native classes' or its Blueprints'), not the engine's.
bool GameProperty(const FProperty* Property);
// A setting of the actor that Kadan writes into a row of its own: its generator settings, team and versions.
bool RowSetting(const FProperty* Property);
bool NotAProperty(const P::Field& Field);
std::vector<P::Field> LayoutFields(P::Slot Slot, const P::Context& Context, int Variant = 0);
const P::Field* FieldNamed(const std::vector<P::Field>& Fields, const std::string& Name);
bool Resolve(UObject* Object, const FString& Path, FProperty*& Leaf, void*& Data, FString& Error);
// ClassDefaults: a PlacedActor path names the class's value, in the template the class makes the component from.
bool ResolvePlacementField(UObject* Owner, AActor* Actor, const FString& Path, FProperty*& Leaf, void*& Data,
    FString& Error, bool ClassDefaults = false);
const FNumericProperty* Numeric(const FProperty* Field);
bool ToValue(const FProperty* Field, const void* Data, const P::Type& Type, P::Value& Out, FString& Error);
int32 CountOf(UObject* Owner, const TCHAR* Path);
// How a field the game takes from the actor's components reads them: as placed, or (Class) as the actor's class makes
// them where the actor is, which is what the game gives a placed object whose row has no blob.
struct FFillView
{
    AActor* Actor = nullptr;
    bool Class = false;
    // The object that holds a component's own values: the component, or the template the class makes it from.
    UActorComponent* Values(UActorComponent* Part) const;
    // A scene component's world transform: where it is, or where the templates' relative transforms put it.
    FTransform World(const USceneComponent* Part) const;
};
USceneComponent* SceneComponentTagged(AActor* Actor, const FName Tag);
bool ComponentValue(AActor* Actor, const P::Field& Field, P::Value& Out, FString& Error, bool ClassValues = false);
bool TaggedRun(
    AActor* Actor, const std::string& Tag, uint64 Count, std::vector<P::Value>& Out, bool ClassValues = false);
// Whether the actor has a scene component with the tag, as TaggedRun counts them.
bool HasTagged(AActor* Actor, const std::string& Tag);
bool FromValue(const FProperty* Field, void* Data, const P::Type& Type, const P::Value& In, FString& Error);
std::vector<std::string> Canonical(const P::Value& Value, const std::string& Path);
P::Context ContextOf(AActor* Actor);
FString SlotKey(const P::SlotName& Slot);
const P::SlotName* SlotNamed(const FString& Key);
bool ReadRowBlob(
    const FP4GamePlacementRow& Row, const FString& Key, const P::Context& Context, P::Blob& Out, FString& Why);
bool NotAnOption(const FString& Key);
uint64 PlacementNumber(const AActor* Actor);
FString LevelLeaf(const AActor* Actor);
FString ActorKey(const AActor* Actor);
} // namespace P4PlacementDetail
