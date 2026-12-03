#pragma once
// The fields of a placement row's blobs that the game's serializers take from the actor's components (a sound
// emitter's place, a nav link component's links, a spline's points, a trigger box's extent), filled the same way.
// A field names its kind in the layout data ("fill", with "fill_class", "fill_tag" or "fill_name" for the component
// it reads). P4MapKit.Editor.PlacementBlobsFromActors compares these values from imported actors with the fields
// of the game's original rows.
#include "P4PlacementInternal.h"

namespace P4PlacementDetail
{
// A filler finds its components on From.Actor and reads them through From: their values with From.Values, their world
// transforms with From.World.
using FFiller = bool (*)(const FFillView& From, UObject* Owner, const P::Field& Field, P::Value& Out, FString& Error);
struct FFillerKind
{
    const TCHAR* Kind;
    FFiller Fill;
};
// Every kind: the ones of each file below, in one list.
TArrayView<const FFillerKind> FillerKinds();
// Fills Out, of Field's type, from the actor's components, or with ClassValues from what its class makes them (the
// value the game has for the field when the row has no blob); false with Error when the actor does not have what the
// game's serializer reads, or the kind is not known.
bool FillFromActor(
    AActor* Actor, UObject* Owner, const P::Field& Field, P::Value& Out, FString& Error, bool ClassValues = false);

// The components of the actor the fillers look in: of the class (native or Blueprint, by name, its subclasses too),
// with the tag, or of the name, in the actor's component order.
TArray<UActorComponent*> ComponentsFor(AActor* Actor, const P::Field& Field);

// Kinds, by file. Each file lists its own in a FFillerKind array returned here.
TArrayView<const FFillerKind> NavFillers();    // P4PlacementFillNav.cpp: places and nav links
TArrayView<const FFillerKind> ShapeFillers();  // P4PlacementFillShapes.cpp: splines, boxes and the rest
TArrayView<const FFillerKind> LastFillers();   // P4PlacementFillLast.cpp: a nav link component's link ends
} // namespace P4PlacementDetail
