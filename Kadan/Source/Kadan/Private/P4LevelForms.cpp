#include "P4LevelForms.h"
#include "P4DandoriStage.h"
#include "P4NewArea.h"
#include "P4NewCave.h"
#include "AssetRegistryModule.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"

TArray<FString> P4FormsOfLevel(const FString& LevelPackage, const FString& PackageRoot)
{
    TArray<FString> Out;
    if (!IsInGameThread() || LevelPackage.IsEmpty() || PackageRoot.IsEmpty())
        return Out;
    // Whether Named is the level, or a level that streams it.
    const auto Holds = [&](const TSoftObjectPtr<UWorld>& Named)
    {
        const FSoftObjectPath Path = Named.ToSoftObjectPath();
        if (Path.IsNull())
            return false;
        if (Path.GetLongPackageName() == LevelPackage)
            return true;
        const UWorld* World = Named.Get() ? Named.Get() : Named.LoadSynchronous();
        if (World)
            for (const ULevelStreaming* Streaming : World->GetStreamingLevels())
                if (Streaming && Streaming->GetWorldAssetPackageName() == LevelPackage)
                    return true;
        return false;
    };
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    TArray<FAssetData> Assets;
    Registry.GetAssetsByPath(FName(*PackageRoot), Assets, true);
    for (const FAssetData& Data : Assets)
    {
        bool Held = false;
        if (Data.AssetClass == UP4DandoriStage::StaticClass()->GetFName())
        {
            if (const UP4DandoriStage* Stage = Cast<UP4DandoriStage>(Data.GetAsset()))
                Held = Holds(Stage->Level);
        }
        else if (Data.AssetClass == UP4NewArea::StaticClass()->GetFName())
        {
            if (const UP4NewArea* Area = Cast<UP4NewArea>(Data.GetAsset()))
                Held = Holds(Area->Level);
        }
        else if (Data.AssetClass == UP4NewCave::StaticClass()->GetFName())
        {
            if (const UP4NewCave* Cave = Cast<UP4NewCave>(Data.GetAsset()))
                for (const TSoftObjectPtr<UWorld>& Floor : Cave->Floors)
                    Held = Held || Holds(Floor);
        }
        if (Held)
            Out.AddUnique(Data.PackageName.ToString());
    }
    Out.Sort();
    return Out;
}
