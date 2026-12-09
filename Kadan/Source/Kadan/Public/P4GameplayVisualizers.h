// Native UE4 viewport gizmos (FComponentVisualizer) for Pikmin 4 gameplay volumes:
// enemy Territory cylinders (TekiAIComponent) and GroupDropManager grouping spheres.
#pragma once
#include "CoreMinimal.h"

class UActorComponent;

// Reads an enemy AI component's Territory cylinder in world coordinates. Returns false if unset or Radius <= 0.
KADAN_API bool P4ReadTekiTerritory(
    const UActorComponent* Component, FVector& OutWorldCenter, float& OutRadius, float& OutHalfHeight);

// Reads a GroupDropManagerComponent's GroupingRadius in world coordinates. Returns false if unset or Radius <= 0.
KADAN_API bool P4ReadGroupDropRadius(const UActorComponent* Component, FVector& OutWorldCenter, float& OutRadius);

KADAN_API void P4RegisterGameplayVisualizers();
KADAN_API void P4UnregisterGameplayVisualizers();
