#pragma once
// What Kadan's New level puts in a creator's level for each kind of level, and what Set up adds to a level that
// lacks it: the levels and their names, the game's actors with the values the game's own levels give them, and the
// world settings. Read from the game's 1.1.1 files (docs/internals/game-levels.md has the evidence): Area001_P for an area,
// Cave003_F00_P (Dandori Day Care) for a Dandori Challenge, DDB_AI001_P and DDB_AI002_P for the battles,
// Cave033_F00_P for a cave's floor, and the game's placement lists for nights and for what each floor of a cave has.
#include "dandori_stage.h"
#include "new_area.h"
#include <algorithm>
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
inline constexpr const char* kNightPart = "Objects_Night";
inline constexpr const char* kNavBounds = "/Script/NavigationSystem.NavMeshBoundsVolume";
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
    if (K == Kind::NightArea) R.Sublevels.push_back(kNightPart);
    const bool Battle = K == Kind::HubBattle || K == Kind::TitleBattle;
    // The environment and sky the game's own level of the kind uses.
    std::string EnvDay, EnvNight, SkyMaterial;
    if (IsCave(K)) {
        EnvDay = Object("/Game/Carrot4/Core/Graphics/GraphicsEnv/Cave/Cave_Soil/EP_Cave_Soil_Bright");
        SkyMaterial = Object("/Game/Carrot4/MasterMaterial/Unique/Black/M_Black_Master");
    } else if (IsArea(K)) {
        EnvDay = Object("/Game/Carrot4/Core/Graphics/GraphicsEnv/Area/Area001/EP_Area001_Day");
        EnvNight = Object("/Game/Carrot4/Core/Graphics/GraphicsEnv/Area/Area001/EP_Area001_Night");
        SkyMaterial = Object("/Game/Carrot4/Terrain/Sky/Area_Common/MI_stg_Area_Common_Day_Sky_Panning_Clouds2");
    } else {
        EnvDay = Object(Battle ? "/Game/Carrot4/Core/Graphics/GraphicsEnv/Cave/Cave_Blocks/DDB/EP_Cave_VS_Blocks_Bright"
                               : "/Game/Carrot4/Core/Graphics/GraphicsEnv/Cave/Cave_Blocks/Base/EP_Cave_Blocks_Bright");
        SkyMaterial = Object("/Game/Carrot4/Terrain/Cave/Type/Blocks/Common/Materials/MI_stg_Blocks_Panorama01_Day");
    }
    std::vector<std::pair<std::string, std::string>> Env{{"EnvParamSceneDay", EnvDay}};
    if (!EnvNight.empty()) Env.push_back({"EnvParamSceneNight", EnvNight});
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
        R.Actors.push_back(Make(kOnionCamp, "Objects", -700, 0, kGround, -90, {}, "first team's camp"));
        R.Actors.push_back(Make(kOnionCamp, "Objects", 700, 0, kGround, 90, {}, "second team's camp"));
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
    // World settings: the game's player camera for an area; the starting preset's name for a stage. A cave's floor
    // sets neither (its preset's name is its own, and the game has no such row).
    if (IsArea(K))
        R.WorldSettings = {{"CameraClassOverride", "/Game/Carrot4/Core/Camera/BP_CarrotPlayerCamera_Dither.BP_CarrotPlayerCamera_Dither_C"}};
    else if (!IsCave(K))
        R.WorldSettings = {{"PresetStartName", Battle ? "YYB2" : "Poko2"}};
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
// floor (grotto: Grotto_F00_P, Grotto_F00_Ground). Folder is a package path in the mod.
struct Names {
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

// Taken holds the area numbers the mod's other areas are built for, so a new area gets the first free one. Floor is
// a cave's floor, from 0 at the top.
inline bool Plan(Kind K, const std::string& Folder, const std::string& Id, const std::vector<unsigned>& Taken,
    Names& Out, unsigned& Area, Refusal& E, unsigned Floor = 0) {
    E = {};
    Area = 0;
    if (!DandoriStage::Id(Id))
        return Fail(E, "level-id", "Give the level a short ID of lowercase letters and digits, such as riverbank.");
    if (!Export::PackageName(Folder))
        return Fail(E, "level-folder", "Choose a folder in the mod's content for the level.");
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
    N.World = Folder + "/" + N.Base + "_P";
    for (const std::string& Part : RecipeFor(K).Sublevels)
        N.Sublevels.push_back(Folder + "/Sublevels/" + N.Base + "_" + Part);
    N.Form = Folder + "/" + (IsArea(K) ? "NA_" : IsCave(K) ? "NC_" : "DS_") + DandoriStage::Leaf(Capital(Id));
    for (const std::string& P : N.Sublevels)
        if (!Export::PackageName(P)) return Fail(E, "level-folder", "Choose a folder in the mod's content for the level.");
    Out = std::move(N);
    return true;
}

} } // namespace P4MapKit::NewLevel
