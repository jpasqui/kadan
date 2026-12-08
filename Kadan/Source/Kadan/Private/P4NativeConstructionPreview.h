#pragma once
#include "CoreMinimal.h"
class AActor;
class UWorld;
class UMaterial;
class FProperty;
class UObject;
class USceneComponent;
class USkyLightComponent;
class UTextureCube;
// What the game's native classes do when they are constructed, which their editor stand-ins (declarations only)
// cannot: Kadan's record of those steps (DefaultKadan.ini, [NativeConstruction], read from the game's code), applied
// to a map's actors on transient instances, which a save leaves out as the game's own editor leaves its instances out.
// Returns how many steps were applied. Steps already applied are not applied again.
KADAN_API int32 P4ApplyNativeConstructionPreviews(UWorld*);
// Component edits can reconstruct their owner after the property-changed notification.
void P4QueueBuildPreview(AActor* Actor);
void P4CancelQueuedBuildPreviews();
// The editor's drawing of a decal master in the game's water box decal mode (DBM_DBuffer_C4_WaterBox): a transient
// copy of the master whose outputs carry the game's wet look as a stock color decal. The master itself when it has
// another mode; null when the copy cannot be built.
KADAN_API UMaterial* P4WaterBoxDecalPreview(UMaterial* Master, FString& Error);
// Gates and build objects (P4GateWallPreview.h and P4BuildObjectPreview.h) are included in the call above.
// Only those, the previews that change the navigation: for a navigation build in a copy of a level
// (FP4ExportNavigationWorld), which makes the copy's child actors again from their templates.
KADAN_API int32 P4ApplyNavigationPreviews(UWorld*);
// The previews' values of the objects of such a copy are no longer kept, so that no later save or export swaps values
// of a world that has been thrown away. The copy keeps what it has.
KADAN_API void P4ForgetNativePreviews(const UWorld*);
// The environment controllers' step of the same (P4NativeEnvironmentRecord.inl); part of the call above.
KADAN_API int32 P4ApplyNativeEnvironmentPreviews(UWorld*);
// The same step again from the map's own values, for a controller whose environment changed: a value the new
// environment does not give is the map's again, not the last environment's.
KADAN_API int32 P4RefreshNativeEnvironmentPreviews(UWorld*);
// Whether a change of this object changes what an environment controller shows: a controller, or one of the game's
// environments or their sections.
KADAN_API bool P4IsNativeEnvironmentSource(const UObject* Object);
// Before a preview changes a saved value: the map's own value is kept, once per object and property.
KADAN_API void P4RememberNativePreviewValue(UObject* Object, FProperty* Property);
// The map's own value is put back and no longer kept, so a preview can be applied to it afresh.
KADAN_API void P4RestoreNativePreviewValue(UObject* Object, FProperty* Property);
// The same for a value a property copy cannot hold: Exchange swaps the map's own value and the preview's each time it
// is called. Once per object and key.
KADAN_API void P4RememberNativePreviewExchange(UObject* Object, FName Key, TFunction<void()> Exchange);
// While one is alive, every remembered value is the map's own again, so a save or an export sees the map as it is;
// the previews come back when the last one ends.
struct KADAN_API FP4SuspendNativePreviews
{
    FP4SuspendNativePreviews();
    ~FP4SuspendNativePreviews();
};
// While one is alive inside such a suspension, the previews are in again: the level's navigation is built with the
// game's objects standing as the game builds them (a gate's wall as long as its options make it, a climbing wall as
// high, its links at its foot and top). Outside a suspension it does nothing.
struct KADAN_API FP4ResumeNativePreviews
{
    FP4ResumeNativePreviews();
    ~FP4ResumeNativePreviews();
    FP4ResumeNativePreviews(const FP4ResumeNativePreviews&) = delete;
    FP4ResumeNativePreviews& operator=(const FP4ResumeNativePreviews&) = delete;

private:
    int32 Depth = 0;
};
// The same as a pair of calls, for an engine event's begin and end.
KADAN_API void P4SetNativePreviewsSuspended(bool Suspended);
// Whether the previews are out at the moment, and whether Object's Property is one of the remembered values. While
// both hold, the object has the map's own value and gets the preview back by an exchange when the previews return.
KADAN_API bool P4NativePreviewsSuspended();
KADAN_API bool P4IsNativePreviewValue(const UObject* Object, const FProperty* Property);

// While one is alive, the root of each actor in the world's own level whose class says so (bMobilityMovable, on gate
// pillars) is Movable, for a cook of the level. All 32 such pillars in the game's object levels are saved that way;
// the editor's stand-in leaves the root Static. A Static pillar cannot hang on its gate, whose components
// are Movable: the engine lets go of it when the level loads, and it is drawn at the world's origin. Each root has
// its own value again afterwards. Make one after FP4LeaveOutOfSave, whose actors it leaves alone.
class KADAN_API FP4CookMovableRoots
{
public:
    explicit FP4CookMovableRoots(UWorld* World);
    ~FP4CookMovableRoots();
    FP4CookMovableRoots(const FP4CookMovableRoots&) = delete;
    FP4CookMovableRoots& operator=(const FP4CookMovableRoots&) = delete;

private:
    TArray<TPair<TWeakObjectPtr<USceneComponent>, uint8>> Roots;
};

// Reads EnvParamSceneDay.EnvParamLighting.{SkyLightSourceType, SkyLightCubemap} from an environment controller.
KADAN_API bool P4EnvSceneSkyLightDefaults(AActor* Controller, uint8& OutSourceType, UTextureCube*& OutCubemap);

// While one is alive, each BP_EnvController in the world's persistent level whose SkyLight was left at the
// Blueprint default (SLS_SpecifiedCubemap with no cubemap) gets the SkyLight source (or cubemap) its
// EnvParamSceneDay specifies, for a cook of the level. The game builds its arrival sky-light cache before
// ApplyLevelEnvironment reads EnvParamSceneDay, so an unset sky light produces empty snapshots and black shadows.
// Each sky light has its own value again afterwards, with no edit or dirty flag.
class KADAN_API FP4CookEnvSkyLightSource
{
public:
    explicit FP4CookEnvSkyLightSource(UWorld* World);
    ~FP4CookEnvSkyLightSource();
    FP4CookEnvSkyLightSource(const FP4CookEnvSkyLightSource&) = delete;
    FP4CookEnvSkyLightSource& operator=(const FP4CookEnvSkyLightSource&) = delete;

private:
    struct FSavedSkyLight
    {
        TWeakObjectPtr<USkyLightComponent> Light;
        uint8 SourceType = 0;
        TWeakObjectPtr<UTextureCube> Cubemap;
    };
    TArray<FSavedSkyLight> Lights;
};
