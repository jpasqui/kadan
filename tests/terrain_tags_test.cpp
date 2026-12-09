#include "core/terrain_tags.h"
#include <cassert>
#include <cstdio>

using namespace P4MapKit::TerrainTags;

int main() {
    // 1. Lossless encode/decode round-trip across stock 1.1.1 tags and unknown bits.
    const std::uint32_t Samples[] = {
        0x00000000u,
        0x80400022u, // G_Soil_cx
        0x83c00022u, // G_Sand_cx
        0x84000002u, // G_Grass_c
        0xc0c0000au, // W_WoodThick_cs
        0xc5800024u, // W_OtherHard + barrier + x
        0xc0000000u, // CP_DroneWall
        0xc0000040u, // W_IgnoreRadar
        0x41c00102u, // C_Rock_co
        0x82400011u, // Unknown surface #9 + unknown low bits 0x11
        0xffffffffu,
    };
    for (std::uint32_t Raw : Samples) {
        const DecodedTag D = Decode(Raw);
        assert(Encode(D) == Raw);
    }

    // 2. Spot-check verified 1.1.1 bit decoding.
    {
        const DecodedTag Soil = Decode(0x80400022u);
        assert(Soil.Cat == Category::Ground);
        assert(Soil.SurfaceId == 1);
        assert(Soil.Flags == (kFlagStandard | kFlagCaveOrNoRadar));
        assert(FindSurfaceById(Soil.SurfaceId) != nullptr);
        assert(std::string(FindSurfaceById(Soil.SurfaceId)->Token) == "Soil");
        assert(FormatTag(0x80400022u) == "Ground: Soil (c, x)");
    }
    {
        const DecodedTag Barrier = Decode(0xc5800024u);
        assert(Barrier.Cat == Category::Wall);
        assert(Barrier.SurfaceId == 22);
        assert(Barrier.Flags == (kFlagBarrier | kFlagCaveOrNoRadar));
        assert(std::string(FindSurfaceById(Barrier.SurfaceId)->Token) == "OtherHard");
        assert(FormatTag(0xc5800024u) == "Wall: Other (Hard) (x, barrier)");
    }
    {
        // Unknown surface IDs and unknown flag bits are displayed honestly, never guessed.
        const std::string Unknown = FormatTag(0x82400012u);
        assert(Unknown == "Ground: Unknown (#9) (c, +0x10)");
    }

    // 3. Slot-name parsing for stock MI_Tag_* and creator-friendly names.
    std::uint32_t Parsed = 0;
    assert(ParseSlotName("MI_Tag_G_Soil_cx", Parsed) && Parsed == 0x80400022u);
    assert(ParseSlotName("MI_Tag_G_Soil_c", Parsed) && Parsed == 0x80400002u);
    assert(ParseSlotName("MI_Tag_W_WoodThick_cs", Parsed) && Parsed == 0xc0c0000au);
    assert(ParseSlotName("MI_Tag_W_WoodThick_csx", Parsed) && Parsed == 0xc0c0002au);
    assert(ParseSlotName("MI_Tag_C_Rock_c", Parsed) && Parsed == 0x41c00002u);
    assert(ParseSlotName("MI_Tag_W_OtherSoft_o", Parsed) && Parsed == 0xc5c00100u);
    assert(ParseSlotName("MI_Tag_G_SoilWet_cx_0", Parsed) && Parsed == 0x87000022u);
    assert(ParseSlotName("G_Grass", Parsed) && Parsed == 0x84000022u);
    assert(ParseSlotName("W_IronThin", Parsed) && Parsed == 0xc3000002u);
    assert(ParseSlotName("W_IgnoreRadar", Parsed) && Parsed == 0xc0000040u);
    assert(ParseSlotName("MI_IgnoreRadar", Parsed) && Parsed == 0xc0000040u);
    assert(ParseSlotName("CP_DroneWall", Parsed) && Parsed == 0xc0000000u);
    assert(ParseSlotName("/Game/Carrot4/Test/MI_Tag_G_Sand_cx.MI_Tag_G_Sand_cx", Parsed) && Parsed == 0x83c00022u);

    // Unrecognized slot names must be refused, never guessed.
    assert(!ParseSlotName("", Parsed));
    assert(!ParseSlotName("M_CustomBrick", Parsed));
    assert(!ParseSlotName("MI_Tag_G_ImaginarySurface_c", Parsed));
    assert(!ParseSlotName("MI_Tag_G_Soil_z", Parsed));
    assert(!ParseSlotName("MI_Tag_X_Soil_c", Parsed));

    // 4. Collision profile catalog checks.
    assert(CollisionProfiles().size() == 9);
    const auto* Terrain = FindCollisionProfile("CP_Terrain");
    assert(Terrain && Terrain->Mode == CollisionMode::QueryAndPhysics && Terrain->AffectsNavigation && !Terrain->ForVisualMesh);
    const auto* Drone = FindCollisionProfile("CP_DroneWall");
    assert(Drone && Drone->Mode == CollisionMode::QueryOnly && !Drone->AffectsNavigation && Drone->DefaultTag == 0xc0000000u);
    const auto* Dither = FindCollisionProfile("CP_Dither");
    assert(Dither && Dither->ForVisualMesh && !Dither->AffectsNavigation);
    const auto* IgnorePikmin = FindCollisionProfile("CP_TerrainIgnorePikmin");
    assert(IgnorePikmin && !IgnorePikmin->ForVisualMesh && IgnorePikmin->AffectsNavigation);
    assert(FindCollisionProfile("CP_DoesNotExist") == nullptr);

    // 5. All 23 verified surfaces have unique IDs and round-trip through token lookup.
    const auto Surfaces = VerifiedSurfaces();
    assert(Surfaces.size() == 23);
    for (const auto& S : Surfaces) {
        assert(FindSurfaceById(S.Id) != nullptr);
        assert(FindSurfaceByToken(S.Token) != nullptr);
        assert(FindSurfaceByToken(S.Token)->Id == S.Id);
    }

    std::printf("terrain_tags_test: ok\n");
    return 0;
}
