#pragma once
#include "CoreMinimal.h"
#include "P4StartingPikmin.generated.h"

UENUM()
enum class EP4PikminBloom : uint8
{
    Leaf,
    Bud,
    Flower,
};

// How many Pikmin of each color a player starts a Dandori stage or a Night Expedition with.
USTRUCT()
struct KADAN_API FP4StagePikmin
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 Red = 10;
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 Blue = 0;
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 Yellow = 0;
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 Rock = 0;
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 Winged = 0;
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 Purple = 0;
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 White = 0;
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 Ice = 0;
    UPROPERTY(EditAnywhere, Category = "Pikmin", meta = (ClampMin = "0", ClampMax = "100")) int32 Glow = 0;
    UPROPERTY(EditAnywhere, Category = "Pikmin") EP4PikminBloom Bloom = EP4PikminBloom::Leaf;

    int32 Total() const { return Red + Blue + Yellow + Rock + Winged + Purple + White + Ice + Glow; }
    // From 0 to 100 of each color, and at most 100 in all.
    bool Allowed() const
    {
        for (int32 Count : {Red, Blue, Yellow, Rock, Winged, Purple, White, Ice, Glow})
            if (Count < 0 || Count > 100)
                return false;
        return Total() <= 100;
    }
};
