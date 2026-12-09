#pragma once
// What Kadan's New level puts in a creator's level for each kind of level, and what Set up adds to a level that
// lacks it: the levels and their names, the game's actors with the values the game's own levels give them, and the
// world settings. Read from the game's 1.1.1 files (docs/internals/game-levels.md has the evidence): Area001_P for an area,
// Cave003_F00_P (Dandori Day Care) for a Dandori Challenge, DDB_AI001_P and DDB_AI002_P for the battles,
// Cave033_F00_P for a cave's floor, and the game's placement lists for nights and for what each floor of a cave has.
#include "dandori_stage.h"
#include "new_area.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace P4MapKit { namespace NewLevel {

// A NightArea is an area with a Night Expedition. A cave is a CaveFloor for each floor but the last, which has a hole
// to the next, and a CaveLastFloor, which has the way out.
enum class Kind { Area, Challenge, HubBattle, TitleBattle, NightArea, CaveFloor, CaveLastFloor };
inline bool IsArea(Kind K) { return K == Kind::Area || K == Kind::NightArea; }
inline bool IsCave(Kind K) { return K == Kind::CaveFloor || K == Kind::CaveLastFloor; }
inline constexpr unsigned kMostFloors = 16;

// One of the game's actors in a new level. Sublevel is the part of the sublevel's name after the level's base
// ("Player" for Area005_Player), or empty for the persistent level. Properties are the actor's own property values,
// each as Unreal's property text ("(GameRule=StoryCaveOtakaraCollection,Minutes=5.000000)" for a struct). A name
// with a dot is a component's ("PortalTrigger.PortalType").
struct Actor {
    std::string Class;                                // object path of the class
    std::string Sublevel;
    double X = 0, Y = 0, Z = 0, Yaw = 0;
    std::vector<std::pair<std::string, std::string>> Properties;
    std::string Label;                                // what Set up calls it when it adds it
};

struct Recipe {
    std::vector<std::string> Sublevels;              // name parts, in streaming order
    std::vector<Actor> Actors;
    std::vector<std::pair<std::string, std::string>> WorldSettings;
    double FloorSize = 2000;                          // the starter floor covers this many centimeters square
};

inline constexpr const char* kGameRule = "/Game/Carrot4/Placeables/GameRule/";
inline constexpr const char* kEnv = "/Game/Carrot4/Core/Graphics/System/BP_EnvController.BP_EnvController_C";
inline constexpr const char* kSky = "/Game/Carrot4/Terrain/Sky/BP_CarrotSkySphere.BP_CarrotSkySphere_C";
inline constexpr const char* kCaptain = "/Game/Carrot4/Placeables/Player/GAvatar.GAvatar_C";
inline constexpr const char* kOlimar = "/Game/Carrot4/Placeables/Player/GAvatarOlimar.GAvatarOlimar_C";
inline constexpr const char* kShip = "/Game/Carrot4/Placeables/Pod/GPod.GPod_C";
inline constexpr const char* kShipCamp = "/Game/Carrot4/Placeables/Objects/Camp/GPodCampSimple.GPodCampSimple_C";
inline constexpr const char* kOnion = "/Game/Carrot4/Placeables/Onyon/GOnyonVS.GOnyonVS_C";
inline constexpr const char* kOnionCamp = "/Game/Carrot4/Placeables/Objects/Camp/GOnyonCampSimple.GOnyonCampSimple_C";
inline constexpr const char* kHole = "/Game/Carrot4/Placeables/Gimmicks/Portal/GDownPortal.GDownPortal_C";
inline constexpr const char* kExit = "/Game/Carrot4/Placeables/Gimmicks/Portal/GDungeonExit.GDungeonExit_C";
inline constexpr const char* kLumiknoll = "/Game/Carrot4/Placeables/Objects/Wasurena/GWasurenagusa.GWasurenagusa_C";
inline constexpr const char* kGlow = "/Game/Carrot4/Placeables/Objects/Wasurena/GHikariStation.GHikariStation_C";
inline constexpr const char* kDayPart = "Objects_Day";
inline constexpr const char* kNightPart = "Objects_Night";
inline constexpr const char* kNavBounds = "/Script/NavigationSystem.NavMeshBoundsVolume";

// Whether a sublevel part (the suffix after "<Base>_", e.g. "Objects", "Objects_Night", "Teki", "NPC", "Demo",
// "Sound") uses LevelStreamingDynamic in stock maps (never auto-loaded at runtime; its gameplay objects are
// spawned from AP_* placement lists instead). Visual/structural sublevels ("Ground", "GameArea", "Background",
// "Foliage", "Plants", "Effects", "Player", "SoundOption") use LevelStreamingAlwaysLoaded.
inline bool IsDynamicSublevelPart(const std::string& Part) {
    std::string Tail = Part;
    if (Tail.compare(0, 5, "Hero_") == 0) Tail.erase(0, 5);
    const auto Matches = [&](const char* Prefix) {
        const std::size_t Len = std::strlen(Prefix);
        return Tail == Prefix || (Tail.size() > Len && Tail.compare(0, Len, Prefix) == 0 && Tail[Len] == '_');
    };
    return Matches("Objects") || Matches("Teki") || Matches("NPC") || Matches("Demo") || Matches("Sound") ||
           Tail == "LVS_Objects" || Tail == "LVS_Demo";
}
// The height of a new level's ground: the top of the starter floor, where the base, the holes and a night's objects
// stand. A captain starts this far above the camp.
inline constexpr double kGround = 0;
inline constexpr double kCaptainAboveCamp = 10;

inline std::string Rule(const char* Name) { return std::string(kGameRule) + Name + "." + Name + "_C"; }
inline std::string Object(const std::string& Package) { return Package + "." + DandoriStage::Leaf(Package); }

inline Actor Make(std::string Class, std::string Sublevel, double X, double Y, double Z, double Yaw,
    std::vector<std::pair<std::string, std::string>> Properties, std::string Label) {
    Actor A;
    A.Class = std::move(Class);
    A.Sublevel = std::move(Sublevel);
    A.X = X, A.Y = Y, A.Z = Z, A.Yaw = Yaw;
    A.Properties = std::move(Properties);
    A.Label = std::move(Label);
    return A;
}

inline Recipe RecipeFor(Kind K) {
    Recipe R;
    R.Sublevels = {"Ground", "Objects", "Player"};
    if (K == Kind::NightArea) {
        R.Sublevels.push_back(kDayPart);
        R.Sublevels.push_back(kNightPart);
    }
    const bool Battle = K == Kind::HubBattle || K == Kind::TitleBattle;
    // The environment and sky the game's own level of the kind uses.
    std::string EnvDay, EnvNight, SkyMaterial, SkyLightSourceType, SkyLightCubemap;
    if (IsCave(K)) {
        EnvDay = Object("/Game/Carrot4/Core/Graphics/GraphicsEnv/Cave/Cave_Soil/EP_Cave_Soil_Bright");
        SkyMaterial = Object("/Game/Carrot4/MasterMaterial/Unique/Black/M_Black_Master");
        SkyLightCubemap = Object("/Game/Carrot4/Terrain/Cave/Type/Common/HDRI/Textures/TC_stg_Common_Panorama02_Small_HDR");
    } else if (IsArea(K)) {
        EnvDay = Object("/Game/Carrot4/Core/Graphics/GraphicsEnv/Area/Area001/EP_Area001_Day");
        EnvNight = Object("/Game/Carrot4/Core/Graphics/GraphicsEnv/Area/Area001/EP_Area001_Night");
        SkyMaterial = Object("/Game/Carrot4/Terrain/Sky/Area_Common/MI_stg_Area_Common_Day_Sky_Panning_Clouds2");
        SkyLightSourceType = "SLS_CapturedScene";
    } else {
        EnvDay = Object(Battle ? "/Game/Carrot4/Core/Graphics/GraphicsEnv/Cave/Cave_Blocks/DDB/EP_Cave_VS_Blocks_Bright"
                               : "/Game/Carrot4/Core/Graphics/GraphicsEnv/Cave/Cave_Blocks/Base/EP_Cave_Blocks_Bright");
        SkyMaterial = Object("/Game/Carrot4/Terrain/Cave/Type/Blocks/Common/Materials/MI_stg_Blocks_Panorama01_Day");
        SkyLightSourceType = "SLS_CapturedScene";
    }
    std::vector<std::pair<std::string, std::string>> Env{{"EnvParamSceneDay", EnvDay}};
    if (!EnvNight.empty()) Env.push_back({"EnvParamSceneNight", EnvNight});
    // BP_EnvController's class default is SLS_SpecifiedCubemap with no cubemap. On arrival the game builds its
    // sky-light cache before ApplyLevelEnvironment reads EnvParamSceneDay, so captured-scene levels must save
    // SkyLight.SourceType = SLS_CapturedScene (and cubemap caves save SkyLight.Cubemap), as the stock maps do.
    if (!SkyLightSourceType.empty()) Env.push_back({"SkyLight.SourceType", SkyLightSourceType});
    if (!SkyLightCubemap.empty()) Env.push_back({"SkyLight.Cubemap", SkyLightCubemap});
    R.Actors.push_back(Make(kEnv, "", 0, 0, 0, 0, Env, "environment controller"));
    R.Actors.push_back(Make(kSky, "", 0, 0, 0, 0, {{"SkyMaterial", SkyMaterial}}, "sky"));
    // The game rule, with the settings the game's own level gives it.
    if (IsCave(K))
        R.Actors.push_back(Make(Rule("BP_CarrotGameRuleStory"), "", 0, 0, 0, 0,
            {{"GameSettings", "(bDisableTimer=True,CaveThemeType=Soil)"}}, "game rule"));
    else if (IsArea(K))
        R.Actors.push_back(Make(Rule("BP_CarrotGameRuleStory"), "", 0, 0, 0, 0,
            {{"GameSettings", "(bSuckWasurena=True)"}}, "game rule"));
    else if (K == Kind::Challenge)
        R.Actors.push_back(Make(Rule("BP_CarrotGameRuleStoryCaveOtakaraCollect"), "", 0, 0, 0, 0,
            {{"GameSettings", "(GameRule=StoryCaveOtakaraCollection,Minutes=5.000000,Seconds=0.000000,"
                              "CaveThemeType=Blocks,CaveLightMode=Bright)"}},
            "game rule"));
    else
        R.Actors.push_back(Make(Rule("BP_CarrotGameRuleVsYYB"), "", 0, 0, 0, 0,
            {{"GameSettings", "(Minutes=5.000000,CaveThemeType=Blocks,CaveLightMode=Bright,bSeijinAiTeamB=True,"
                              "GenseiVSDifficulty=Easy)"}},
            "game rule"));
    // Where the player starts: a captain on the ship and its camp, or in a battle each team's captain on its
    // Onion and camp. A camp's own ground is at its origin, and the game's levels put the camp on their ground and
    // the captain 10 cm above it (Day Care: ground, ship and camp at 50, captain at 60; DDB_AI001: each team's Onion
    // and camp at 25, its captain at 35). The starter floor's top is kGround, so the base stands on it. With the Day
    // Care's own heights the base hung 50 cm above the floor.
    if (!Battle) {
        R.Actors.push_back(Make(kCaptain, "Player", 0, 0, kGround + kCaptainAboveCamp, -90, {}, "captain"));
        R.Actors.push_back(Make(kShip, "Objects", 0, 0, kGround, -90, {}, "ship"));
        R.Actors.push_back(Make(kShipCamp, "Objects", 0, 0, kGround, -90, {}, "ship's camp"));
    } else {
        const double Captain = kGround + kCaptainAboveCamp;
        R.Actors.push_back(Make(kCaptain, "Player", -700, 0, Captain, -90, {{"TeamIdEditor", "A"}}, "first team's captain"));
        R.Actors.push_back(Make(kOlimar, "Player", 700, 0, Captain, 90, {{"TeamIdEditor", "B"}}, "second team's captain"));
        R.Actors.push_back(Make(kOnion, "Objects", -700, 0, kGround, -90, {{"TeamIdEditor", "A"}}, "first team's Onion"));
        R.Actors.push_back(Make(kOnion, "Objects", 700, 0, kGround, 90, {{"TeamIdEditor", "B"}, {"DemoBindName", "GOnyon2"}},
            "second team's Onion"));
        // The game's battles number their camps: 0 under the first team's Onion, 1 under the second's. The class
        // gives 0, and with two camps 0 the game started both teams at one camp.
        R.Actors.push_back(Make(kOnionCamp, "Objects", -700, 0, kGround, -90, {}, "first team's camp"));
        R.Actors.push_back(Make(kOnionCamp, "Objects", 700, 0, kGround, 90, {{"AreaBaseCamp.BaseCampId", "1"}},
            "second team's camp"));
    }
    // A cave's floor leads on: a hole on each floor but the last, and the way out on the last.
    if (K == Kind::CaveFloor)
        R.Actors.push_back(Make(kHole, "Objects", 700, 0, 0, 180,
            {{"PortalTrigger.PortalType", "DownPortal"}, {"PortalTrigger.PortalNumber", "1"}}, "hole to the next floor"));
    else if (K == Kind::CaveLastFloor)
        R.Actors.push_back(Make(kExit, "Objects", 700, 0, 0, 180, {}, "way out of the cave"));
    // What a night needs besides the base: a Lumiknoll to keep safe and glow to gather, there at night only.
    if (K == Kind::NightArea) {
        R.Actors.push_back(Make(kLumiknoll, kNightPart, 0, 600, 0, -90, {}, "Lumiknoll"));
        const double Glow[4][2] = {{-700, -700}, {700, -700}, {-700, 700}, {700, 700}};
        for (const auto& At : Glow) R.Actors.push_back(Make(kGlow, kNightPart, At[0], At[1], 0, 0, {}, "glow source"));
    }
    // The area the game builds its navigation in, around the starter floor.
    R.Actors.push_back(Make(kNavBounds, "", 0, 0, 0, 0, {}, "navigation bounds"));
    // World settings: the game's player camera for an area; the starting preset's name (and split-screen + VS pop
    // table for Dandori Battles, as in DDB_AI001_P..DDB_AI006_P) for a stage; and MaxUndilatedFrameTime = 0.03 on
    // caves, challenges and battles (matching all 110 stock indoor maps). A cave's floor sets no PresetStartName
    // (its preset's name is its own, and the game has no such row).
    if (IsArea(K))
        R.WorldSettings = {{"CameraClassOverride", "/Game/Carrot4/Core/Camera/BP_CarrotPlayerCamera_Dither.BP_CarrotPlayerCamera_Dither_C"}};
    else if (Battle)
        R.WorldSettings = {
            {"PresetStartName", "YYB2"},
            {"bSplitScreen", "True"},
            {"VsPopParameterAsset", "/Game/Carrot4/Core/VS/Pop/VPP_AI01.VPP_AI01"},
            {"MaxUndilatedFrameTime", "0.03"},
        };
    else if (IsCave(K))
        R.WorldSettings = {{"MaxUndilatedFrameTime", "0.03"}};
    else
        R.WorldSettings = {{"PresetStartName", "Poko2"}, {"MaxUndilatedFrameTime", "0.03"}};
    return R;
}

// The game's objects the recipe's values name: the environments, the sky's material and the player camera's class.
// Unreal sets a value that names an object the project lacks to nothing, without an error, and the game then runs
// the level without it: an environment controller without its environment draws Unreal's own fog and focus
// (docs/internals/game-levels.md).
inline bool NamesObject(const std::string& Text) { return Text.rfind("/Game/", 0) == 0; }
inline std::vector<std::string> Assets(const Recipe& R) {
    std::vector<std::string> Out;
    const auto Take = [&](const std::string& Text) {
        if (NamesObject(Text) && std::find(Out.begin(), Out.end(), Text) == Out.end()) Out.push_back(Text);
    };
    for (const Actor& A : R.Actors)
        for (const auto& Value : A.Properties) Take(Value.second);
    for (const auto& Value : R.WorldSettings) Take(Value.second);
    return Out;
}

// The names of a new level. An area is named for its number (Area005_P, Area005_Ground); a stage for its ID
// with a capital first letter (riverbank: Riverbank_P, Riverbank_Ground), and a cave's floor for the cave's and the
// floor (grotto: Grotto_F00_P, Grotto_F00_Ground). Every path is a package path in the mod's content folder.
struct Names {
    std::string Folder;                               // the level's own folder (Folder below)
    std::string World;                                // package path of the persistent level
    std::vector<std::string> Sublevels;               // package paths, in the recipe's order
    std::string Form;                                 // package path of the form: NA_<id>, DS_<id> or NC_<id>
    std::string Base;                                 // Area005 or Riverbank
};

using DandoriStage::Refusal;
using DandoriStage::Fail;

inline std::string Capital(const std::string& Id) {
    std::string Out;
    bool Up = true;
    for (char C : Id) {
        if (C == '.' || C == '_' || C == '-') { Up = true; continue; }
        Out += Up && C >= 'a' && C <= 'z' ? char(C - 32) : C;
        Up = false;
    }
    return Out;
}

// The folder of a new level in the mod's content folder (Root), where the game keeps its own levels of the kind
// (its 1.1.1 containers): each level in a folder named for it, with its sublevels in Sublevels there.
//   area, with or without a night   Maps/Main/Area/Area005           Carrot4/Maps/Main/Area/Area001
//   cave floor                      Maps/Madori/Cave/Grotto/Grotto_F00  Carrot4/Maps/Madori/Cave/Cave033/Cave033_F00
//   Dandori Challenge               Maps/Madori/Cave/Riverbank       Carrot4/Maps/Madori/Cave/Cave003/Cave003_F00
//   Dandori Battle, either menu     Maps/Madori/Ddb/Arena            Carrot4/Maps/Madori/Ddb/DDB_AI001
// The game's challenges are one-floor caves (SD_CaveSP001_F00 opens Cave003_F00_P), but a stage's level is named
// without a floor, so it has no cave's folder around it. Cave is a cave's name (Grotto); Base is the level's name
// without _P. Levels made before this layout stay where they are: nothing finds a level by its folder.
inline std::string Folder(Kind K, const std::string& Root, const std::string& Cave, const std::string& Base) {
    if (IsArea(K)) return Root + "/Maps/Main/Area/" + Base;
    if (IsCave(K)) return Root + "/Maps/Madori/Cave/" + Cave + "/" + Base;
    if (K == Kind::Challenge) return Root + "/Maps/Madori/Cave/" + Base;
    return Root + "/Maps/Madori/Ddb/" + Base;
}
// Where the form goes: beside the level, and for a cave beside its floors' folders.
inline std::string FormFolder(Kind K, const std::string& Root, const std::string& Cave, const std::string& Base) {
    return IsCave(K) ? Root + "/Maps/Madori/Cave/" + Cave : Folder(K, Root, Cave, Base);
}

// The area number a level of that name is built for (Area005_P: 5), or 0 when the name is no area's.
inline unsigned AreaOf(const std::string& Leaf) {
    if (Leaf.size() != 9 || Leaf.compare(0, 4, "Area") != 0 || Leaf.compare(7, 2, "_P") != 0) return 0;
    unsigned Number = 0;
    for (std::size_t At = 4; At < 7; ++At) {
        if (Leaf[At] < '0' || Leaf[At] > '9') return 0;
        Number = Number * 10 + unsigned(Leaf[At] - '0');
    }
    return Number;
}

// Root is the mod's content folder. Taken holds the area numbers the mod's other areas and area levels are built for,
// so a new area gets the first free one. Floor is a cave's floor, from 0 at the top.
inline bool Plan(Kind K, const std::string& Root, const std::string& Id, const std::vector<unsigned>& Taken,
    Names& Out, unsigned& Area, Refusal& E, unsigned Floor = 0) {
    E = {};
    Area = 0;
    if (!DandoriStage::Id(Id))
        return Fail(E, "level-id", "Give the level a short ID of lowercase letters and digits, such as riverbank.");
    if (!Export::PackageName(Root))
        return Fail(E, "level-folder", "The mod's content folder has no usable path.");
    Names N;
    if (Floor >= kMostFloors) return Fail(E, "level-floors", "A cave has from 1 to 16 floors.");
    if (IsArea(K)) {
        for (unsigned Number = 5; Number <= 31 && !Area; ++Number)
            if (NewArea::FreeNumber(Number) && std::find(Taken.begin(), Taken.end(), Number) == Taken.end())
                Area = Number;
        if (!Area) return Fail(E, "level-area-number", "The mod's areas use every number an added area can have.");
        N.Base = "Area" + NewArea::Three(Area);
    } else {
        N.Base = Capital(Id);
        if (N.Base.empty() || N.Base.size() > 40)
            return Fail(E, "level-id", "Give the level a short ID of lowercase letters and digits, such as riverbank.");
        if (IsCave(K)) N.Base += std::string("_F") + char('0' + Floor / 10) + char('0' + Floor % 10);
    }
    const std::string Named = Capital(Id);
    N.Folder = Folder(K, Root, Named, N.Base);
    N.World = N.Folder + "/" + N.Base + "_P";
    for (const std::string& Part : RecipeFor(K).Sublevels)
        N.Sublevels.push_back(N.Folder + "/Sublevels/" + N.Base + "_" + Part);
    N.Form = FormFolder(K, Root, Named, N.Base) + "/" + (IsArea(K) ? "NA_" : IsCave(K) ? "NC_" : "DS_") + Named;
    std::vector<std::string> All{N.World, N.Form};
    All.insert(All.end(), N.Sublevels.begin(), N.Sublevels.end());
    for (const std::string& P : All)
        if (!Export::PackageName(P)) return Fail(E, "level-folder", "The mod's content folder has no usable path.");
    Out = std::move(N);
    return true;
}

} } // namespace P4MapKit::NewLevel
