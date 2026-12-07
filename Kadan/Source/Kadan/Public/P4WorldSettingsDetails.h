// Native World Settings panel integration for Pikmin 4 Stage (UP4DandoriStage), Cave (UP4NewCave),
// and Area (UP4NewArea) settings backed by the level's DataAsset form.
#pragma once
#include "CoreMinimal.h"

class UObject;
class UWorld;

// Finds the UP4DandoriStage, UP4NewCave, or UP4NewArea asset linked to World (or nullptr if none / stock map).
KADAN_API UObject* P4FindLevelSettingsForm(const UWorld* World);

void P4RegisterWorldSettingsDetails();
void P4UnregisterWorldSettingsDetails();
