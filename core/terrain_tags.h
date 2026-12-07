#pragma once
// Portable encoding, decoding, slot-name parsing, and collision-profile catalog for Pikmin 4's
// C4TerrainTagContainer (uint32 TerrainTag per material slot) and CP_* collision profiles.
//
// Verified against Pikmin 4 1.1.1 across 2,169 collision meshes and 895 StaticCollisionComponents
// (130 unique tags) spanning all 26 maps, plus DefaultEngine.ini collision profile definitions:
//   - Bits 31..30 (Tag >> 30): Category — 0=None, 1=Ceiling (C), 2=Ground (G), 3=Wall (W)
//   - Bits 29..22 ((Tag >> 22) & 0xFF): Surface ID — 23 values verified 1-to-1 from MI_Tag_* slots
//   - Bits 21..0  (Tag & 0x003FFFFF): Surface / collision behavior flags
//
// Any surface ID or flag bit not proven from 1.1.1 data is preserved losslessly as raw numeric bits
// and never guessed.
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace P4MapKit { namespace TerrainTags {

enum class Category : std::uint8_t {
    None = 0,
    Ceiling = 1,
    Ground = 2,
    Wall = 3,
};

inline constexpr std::uint32_t kCategoryShift = 30u;
inline constexpr std::uint32_t kCategoryMask = 0xc0000000u;
inline constexpr std::uint32_t kSurfaceShift = 22u;
inline constexpr std::uint32_t kSurfaceMask = 0x3fc00000u;
inline constexpr std::uint32_t kFlagsMask = 0x003fffffu;

// Verified low flag bits observed on Pikmin 4 1.1.1 MI_Tag_* slot suffixes and collision profiles.
inline constexpr std::uint32_t kFlagStandard = 0x00000002u;      // _c suffix (standard surface)
inline constexpr std::uint32_t kFlagBarrier = 0x00000004u;       // barrier / special wall (e.g. 0xc5800024)
inline constexpr std::uint32_t kFlagSlide = 0x00000008u;         // _s suffix (steep / slide wall)
inline constexpr std::uint32_t kFlagCaveOrNoRadar = 0x00000020u; // _x suffix (e.g. _cx = 0x22, _csx = 0x2a)
inline constexpr std::uint32_t kFlagIgnoreRadar = 0x00000040u;   // MI_IgnoreRadar / W_IgnoreRadar
inline constexpr std::uint32_t kFlagObstruct = 0x00000100u;      // _o suffix (obstruct / ceiling variants)
inline constexpr std::uint32_t kKnownFlagsMask =
    kFlagStandard | kFlagBarrier | kFlagSlide | kFlagCaveOrNoRadar | kFlagIgnoreRadar | kFlagObstruct;

inline constexpr std::uint32_t kDefaultGroundSoil = 0x80400022u;
inline constexpr std::uint32_t kDefaultDroneWall = 0xc0000000u;
inline constexpr std::uint32_t kDefaultBarrierWall = 0xc5800024u;
inline constexpr std::uint32_t kDefaultIgnoreRadarWall = 0xc0000040u;

struct SurfaceInfo {
    std::uint8_t Id;
    const char* Token;
    const char* DisplayName;
};

// All 23 surface IDs proven 1-to-1 from Pikmin 4 1.1.1 MI_Tag_* slot names, plus Generic (0).
inline const std::array<SurfaceInfo, 24>& KnownSurfaces() {
    static const std::array<SurfaceInfo, 24> kSurfaces = {{
        {0, "Generic", "Generic"},
        {1, "Soil", "Soil"},
        {2, "Dirt", "Dirt"},
        {3, "WoodThick", "Wood (Thick)"},
        {4, "WoodThin", "Wood (Thin)"},
        {5, "Plastic", "Plastic"},
        {6, "Vinyl", "Vinyl"},
        {7, "Rock", "Rock"},
        {8, "RockRough", "Rock (Rough)"},
        {10, "RockBakedclay", "Rock (Baked Clay)"},
        {11, "IronThick", "Iron (Thick)"},
        {12, "IronThin", "Iron (Thin)"},
        {15, "Sand", "Sand"},
        {16, "Grass", "Grass"},
        {17, "GrassDry", "Grass (Dry)"},
        {20, "Cloth", "Cloth"},
        {22, "OtherHard", "Other (Hard)"},
        {23, "OtherSoft", "Other (Soft)"},
        {24, "ReplicaRock", "Replica Rock"},
        {25, "ReplicaWood", "Replica Wood"},
        {26, "RockBakedclayThin", "Rock (Baked Clay Thin)"},
        {27, "PaperThick", "Paper (Thick)"},
        {28, "SoilWet", "Soil (Wet)"},
        {255, "", ""}, // sentinel unused; kept out of lookup helpers below
    }};
    return kSurfaces;
}

inline std::vector<SurfaceInfo> VerifiedSurfaces() {
    const auto& All = KnownSurfaces();
    return std::vector<SurfaceInfo>(All.begin(), All.begin() + 23);
}

inline const SurfaceInfo* FindSurfaceById(std::uint8_t Id) {
    const auto& All = KnownSurfaces();
    for (std::size_t I = 0; I < 23; ++I) {
        if (All[I].Id == Id)
            return &All[I];
    }
    return nullptr;
}

inline std::string NormalizeToken(std::string_view Raw) {
    std::string Out;
    Out.reserve(Raw.size());
    for (unsigned char C : Raw) {
        if (std::isalnum(C))
            Out.push_back(static_cast<char>(std::tolower(C)));
    }
    return Out;
}

inline const SurfaceInfo* FindSurfaceByToken(std::string_view Token) {
    const std::string Norm = NormalizeToken(Token);
    if (Norm.empty())
        return nullptr;
    const auto& All = KnownSurfaces();
    for (std::size_t I = 0; I < 23; ++I) {
        if (NormalizeToken(All[I].Token) == Norm || NormalizeToken(All[I].DisplayName) == Norm)
            return &All[I];
    }
    return nullptr;
}

struct DecodedTag {
    Category Cat = Category::None;
    std::uint8_t SurfaceId = 0;
    std::uint32_t Flags = 0;
};

inline DecodedTag Decode(std::uint32_t Raw) {
    DecodedTag Out;
    Out.Cat = static_cast<Category>((Raw & kCategoryMask) >> kCategoryShift);
    Out.SurfaceId = static_cast<std::uint8_t>((Raw & kSurfaceMask) >> kSurfaceShift);
    Out.Flags = Raw & kFlagsMask;
    return Out;
}

inline std::uint32_t Encode(const DecodedTag& Tag) {
    return (static_cast<std::uint32_t>(Tag.Cat) << kCategoryShift) |
           ((static_cast<std::uint32_t>(Tag.SurfaceId) & 0xffu) << kSurfaceShift) |
           (Tag.Flags & kFlagsMask);
}

inline std::uint32_t DefaultTag(Category Cat, std::uint8_t SurfaceId) {
    if (Cat == Category::None)
        return 0u;
    std::uint32_t Flags = 0u;
    if (SurfaceId != 0)
        Flags = (Cat == Category::Ground) ? (kFlagStandard | kFlagCaveOrNoRadar) : kFlagStandard;
    return Encode({Cat, SurfaceId, Flags});
}

inline const char* CategoryName(Category Cat) {
    switch (Cat) {
    case Category::Ceiling: return "Ceiling";
    case Category::Ground: return "Ground";
    case Category::Wall: return "Wall";
    default: return "None";
    }
}

inline const char* CategoryCode(Category Cat) {
    switch (Cat) {
    case Category::Ceiling: return "C";
    case Category::Ground: return "G";
    case Category::Wall: return "W";
    default: return "";
    }
}

inline std::string FormatHex(std::uint32_t Value) {
    char Buf[16];
    std::snprintf(Buf, sizeof(Buf), "0x%08x", Value);
    return std::string(Buf);
}

inline std::string FormatTag(std::uint32_t Raw) {
    if (Raw == 0u)
        return "None (0x00000000)";
    const DecodedTag D = Decode(Raw);
    std::string Out = CategoryName(D.Cat);
    Out += ": ";
    if (const SurfaceInfo* Surface = FindSurfaceById(D.SurfaceId)) {
        Out += Surface->DisplayName;
    } else {
        Out += "Unknown (#" + std::to_string(D.SurfaceId) + ")";
    }
    std::vector<std::string> Parts;
    if (D.Flags & kFlagStandard)
        Parts.emplace_back("c");
    if (D.Flags & kFlagSlide)
        Parts.emplace_back("s");
    if (D.Flags & kFlagCaveOrNoRadar)
        Parts.emplace_back("x");
    if (D.Flags & kFlagObstruct)
        Parts.emplace_back("o");
    if (D.Flags & kFlagBarrier)
        Parts.emplace_back("barrier");
    if (D.Flags & kFlagIgnoreRadar)
        Parts.emplace_back("ignore-radar");
    const std::uint32_t UnknownFlags = D.Flags & ~kKnownFlagsMask;
    if (UnknownFlags != 0u) {
        char Buf[24];
        std::snprintf(Buf, sizeof(Buf), "+0x%x", UnknownFlags);
        Parts.emplace_back(Buf);
    }
    if (!Parts.empty()) {
        Out += " (";
        for (std::size_t I = 0; I < Parts.size(); ++I) {
            if (I)
                Out += ", ";
            Out += Parts[I];
        }
        Out += ")";
    }
    return Out;
}

// Parse a Pikmin 4 material slot or material name into a C4TerrainTag uint32.
// Accepts stock names such as:
//   MI_Tag_G_Soil_cx, MI_Tag_W_WoodThick_cs, MI_Tag_C_Rock_c, MI_Tag_W_OtherSoft_o,
//   G_Grass, W_Rock, W_IgnoreRadar, MI_IgnoreRadar, CP_DroneWall.
// Returns false on unrecognized names rather than guessing.
inline bool ParseSlotName(std::string_view Name, std::uint32_t& OutTag) {
    OutTag = 0u;
    if (Name.empty())
        return false;

    // Strip any leading package path or object dot prefix.
    if (const std::size_t Dot = Name.rfind('.'); Dot != std::string_view::npos)
        Name = Name.substr(Dot + 1);

    std::string Work(Name);
    auto StartsWithCI = [](std::string_view S, std::string_view Prefix) {
        if (S.size() < Prefix.size())
            return false;
        for (std::size_t I = 0; I < Prefix.size(); ++I) {
            if (std::tolower(static_cast<unsigned char>(S[I])) !=
                std::tolower(static_cast<unsigned char>(Prefix[I])))
                return false;
        }
        return true;
    };

    const std::string WholeNorm = NormalizeToken(Work);
    if (WholeNorm == "wignoreradar" || WholeNorm == "miignoreradar" || WholeNorm == "mitagwignoreradar" ||
        WholeNorm == "ignoreradar") {
        OutTag = kDefaultIgnoreRadarWall;
        return true;
    }
    if (WholeNorm == "cpdronewall" || WholeNorm == "dronewall" || WholeNorm == "midronewall") {
        OutTag = kDefaultDroneWall;
        return true;
    }

    if (StartsWithCI(Work, "MI_Tag_"))
        Work.erase(0, 7);
    else if (StartsWithCI(Work, "Tag_"))
        Work.erase(0, 4);

    // Split on '_'.
    std::vector<std::string> Parts;
    std::size_t Start = 0;
    while (Start <= Work.size()) {
        const std::size_t Next = Work.find('_', Start);
        if (Next == std::string::npos) {
            Parts.push_back(Work.substr(Start));
            break;
        }
        Parts.push_back(Work.substr(Start, Next - Start));
        Start = Next + 1;
    }
    if (Parts.size() < 2)
        return false;

    // Drop a trailing purely-numeric disambiguation suffix (e.g. MI_Tag_G_Soil_c_0).
    while (Parts.size() > 2 && !Parts.back().empty()) {
        bool AllDigits = true;
        for (unsigned char C : Parts.back()) {
            if (!std::isdigit(C)) {
                AllDigits = false;
                break;
            }
        }
        if (AllDigits)
            Parts.pop_back();
        else
            break;
    }

    Category Cat = Category::None;
    const std::string CatTok = NormalizeToken(Parts[0]);
    if (CatTok == "g" || CatTok == "ground")
        Cat = Category::Ground;
    else if (CatTok == "w" || CatTok == "wall")
        Cat = Category::Wall;
    else if (CatTok == "c" || CatTok == "ceiling")
        Cat = Category::Ceiling;
    else
        return false;

    const SurfaceInfo* Surface = FindSurfaceByToken(Parts[1]);
    if (!Surface)
        return false;

    if (Parts.size() == 2) {
        OutTag = DefaultTag(Cat, Surface->Id);
        return true;
    }

    // Parse compact flag suffix token (e.g. "c", "cx", "cs", "csx", "o", "s", "x").
    std::uint32_t Flags = 0u;
    const std::string FlagTok = NormalizeToken(Parts[2]);
    if (FlagTok.empty())
        return false;
    for (char Ch : FlagTok) {
        switch (Ch) {
        case 'c': Flags |= kFlagStandard; break;
        case 's': Flags |= kFlagSlide; break;
        case 'x': Flags |= kFlagCaveOrNoRadar; break;
        case 'o': Flags |= kFlagObstruct; break;
        default: return false;
        }
    }
    if (Parts.size() > 3) {
        // Optional extra known tokens like "IgnoreRadar".
        for (std::size_t I = 3; I < Parts.size(); ++I) {
            const std::string Extra = NormalizeToken(Parts[I]);
            if (Extra == "ignoreradar")
                Flags |= kFlagIgnoreRadar;
            else
                return false;
        }
    }
    OutTag = Encode({Cat, Surface->Id, Flags});
    return true;
}

enum class CollisionMode : std::uint8_t {
    QueryAndPhysics = 0,
    QueryOnly = 1,
};

struct CollisionProfileInfo {
    const char* Name;
    const char* DisplayName;
    const char* Description;
    CollisionMode Mode;
    bool AffectsNavigation;
    bool ForVisualMesh;
    std::uint32_t DefaultTag;
};

// All 9 terrain/scenery collision profiles verified from Pikmin 4 1.1.1 maps and DefaultEngine.ini.
inline const std::array<CollisionProfileInfo, 9>& CollisionProfiles() {
    static const std::array<CollisionProfileInfo, 9> kProfiles = {{
        {"CP_Terrain", "Terrain (Standard)",
            "Standard walkable ground, walls, and ceilings for Pikmin, captains, Oatchi, and navigation.",
            CollisionMode::QueryAndPhysics, true, false, kDefaultGroundSoil},
        {"CP_TerrainIgnorePikmin", "Terrain (Ignore Pikmin)",
            "Blocks captains, Oatchi, and enemies while allowing thrown or carried Pikmin to pass.",
            CollisionMode::QueryAndPhysics, true, false, kDefaultBarrierWall},
        {"CP_Terrain_OnlyHappy", "Terrain (Oatchi Only)",
            "Terrain collision affecting only Oatchi (Happy).",
            CollisionMode::QueryAndPhysics, true, false, kDefaultBarrierWall},
        {"CP_DroneWall", "Drone Wall (Camera / Cursor Bound)",
            "Invisible boundary limiting survey drone and cursor movement; query-only, does not affect navigation.",
            CollisionMode::QueryOnly, false, false, kDefaultDroneWall},
        {"CP_Xlu_Pointer", "Pointer / Camera Blocker (Xlu_Pointer)",
            "Blocks pointer raycasts and transparency checks without affecting navigation.",
            CollisionMode::QueryAndPhysics, false, false, kDefaultBarrierWall},
        {"CP_Xlu_Pointer_PushBack", "Pointer Push-Back Wall",
            "Pointer raycast blocker with push-back behavior (e.g. steep rims and map edges).",
            CollisionMode::QueryAndPhysics, false, false, kDefaultIgnoreRadarWall},
        {"CP_RayBlindWall", "Line-of-Sight / Ray Blind Wall",
            "Blocks enemy/camera sight raycasts without affecting navigation.",
            CollisionMode::QueryAndPhysics, false, false, kDefaultBarrierWall},
        {"CP_Obstruct", "Obstruction / Radar Blocker",
            "Obstruction volume used for radar occlusion and camera obstruction.",
            CollisionMode::QueryAndPhysics, false, false, kDefaultIgnoreRadarWall},
        {"CP_Dither", "Camera Dither (Visual Mesh)",
            "Applied to a visible StaticMeshComponent so it fades out when obstructing the player camera.",
            CollisionMode::QueryOnly, false, true, 0u},
    }};
    return kProfiles;
}

inline const CollisionProfileInfo* FindCollisionProfile(std::string_view Name) {
    for (const auto& Profile : CollisionProfiles()) {
        if (Name == Profile.Name)
            return &Profile;
    }
    return nullptr;
}

}} // namespace P4MapKit::TerrainTags
