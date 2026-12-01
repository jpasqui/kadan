#pragma once
#include "CoreMinimal.h"

// The packages of the forms in a mod's folder (New area, New cave, Dandori stage) that declare the level: the form
// names it as its level or one of its floors, or names a level that streams it. A level with such a form ships whole
// and the game opens it through the form, so the form belongs to every selection that has the level.
KADAN_API TArray<FString> P4FormsOfLevel(const FString& LevelPackage, const FString& PackageRoot);
