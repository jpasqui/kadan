#pragma once
// What Kadan's New level puts in a creator's level for each kind of level, and what Set up adds to a level that
// lacks it: the levels and their names, the game's actors with the values the game's own levels give them, and the
// world settings. Read from the game's 1.1.1 files (core/new_level.md has the evidence): Area001_P for an area,
// Cave003_F00_P (Dandori Day Care) for a Dandori Challenge, DDB_AI001_P and DDB_AI002_P for the battles.
#include "dandori_stage.h"
#include "new_area.h"
#include <string>
#include <utility>
#include <vector>

namespace P4MapKit { namespace NewLevel {

enum class Kind { Area, Challenge, HubBattle, TitleBattle };

// One of the game's actors in a new level. Sublevel is the part of the sublevel's name after the level's base
// ("Player" for Area005_Player), or empty for the persistent level. Properties are the actor's own property values,
// each as Unreal's property text ("(GameRule=StoryCaveOtakaraCollection,Minutes=5.000000)" for a struct).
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
    std::string Floor;                                // class of the starter floor's tile, placed in the Ground sublevel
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
inline constexpr const char* kFloor = "/Game/Carrot4/Terrain/Cave/Type/Soil/BlueprintActor/CMA_T02_CF_1x1_001.CMA_T02_CF_1x1_001_C";
inline constexpr const char* kNavBounds = "/Script/NavigationSystem.NavMeshBoundsVolume";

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
    R.Floor = kFloor;
    const bool Battle = K == Kind::HubBattle || K == Kind::TitleBattle;
    // The environment and sky the game's own level of the kind uses.
    std::string EnvDay, EnvNight, SkyMaterial;
    if (K == Kind::Area) {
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
    if (K == Kind::Area)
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
    // Onion and camp, as the game's levels place them (Day Care: captain 10 cm above the camp; DDB_AI001: each
    // team's captain, Onion and camp at one spot, 10 cm apart in height).
    if (!Battle) {
        R.Actors.push_back(Make(kCaptain, "Player", 0, 0, 60, -90, {}, "captain"));
        R.Actors.push_back(Make(kShip, "Objects", 0, 0, 50, -90, {}, "ship"));
        R.Actors.push_back(Make(kShipCamp, "Objects", 0, 0, 50, -90, {}, "ship's camp"));
    } else {
        R.Actors.push_back(Make(kCaptain, "Player", -700, 0, 35, -90, {{"TeamIdEditor", "A"}}, "first team's captain"));
        R.Actors.push_back(Make(kOlimar, "Player", 700, 0, 35, 90, {{"TeamIdEditor", "B"}}, "second team's captain"));
        R.Actors.push_back(Make(kOnion, "Objects", -700, 0, 25, -90, {{"TeamIdEditor", "A"}}, "first team's Onion"));
        R.Actors.push_back(Make(kOnion, "Objects", 700, 0, 25, 90, {{"TeamIdEditor", "B"}, {"DemoBindName", "GOnyon2"}},
            "second team's Onion"));
        R.Actors.push_back(Make(kOnionCamp, "Objects", -700, 0, 25, -90, {}, "first team's camp"));
        R.Actors.push_back(Make(kOnionCamp, "Objects", 700, 0, 25, 90, {}, "second team's camp"));
    }
    // The area the game builds its navigation in, around the starter floor.
    R.Actors.push_back(Make(kNavBounds, "", 0, 0, 0, 0, {}, "navigation bounds"));
    // World settings: the game's player camera for an area; the starting preset's name for a stage.
    if (K == Kind::Area)
        R.WorldSettings = {{"CameraClassOverride", "/Game/Carrot4/Core/Camera/BP_CarrotPlayerCamera_Dither.BP_CarrotPlayerCamera_Dither_C"}};
    else
        R.WorldSettings = {{"PresetStartName", Battle ? "YYB2" : "Poko2"}};
    return R;
}

// The names of a new level. An area is named for its number (Area005_P, Area005_Ground); a stage for its ID
// with a capital first letter (riverbank: Riverbank_P, Riverbank_Ground). Folder is a package path in the mod.
struct Names {
    std::string World;                                // package path of the persistent level
    std::vector<std::string> Sublevels;               // package paths, in the recipe's order
    std::string Form;                                 // package path of the form: NA_<id> or DS_<id>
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

// Taken holds the area numbers the mod's other areas are built for, so a new area gets the first free one.
inline bool Plan(Kind K, const std::string& Folder, const std::string& Id, const std::vector<unsigned>& Taken,
    Names& Out, unsigned& Area, Refusal& E) {
    E = {};
    Area = 0;
    if (!DandoriStage::Id(Id))
        return Fail(E, "level-id", "Give the level a short ID of lowercase letters and digits, such as riverbank.");
    if (!Export::PackageName(Folder))
        return Fail(E, "level-folder", "Choose a folder in the mod's content for the level.");
    Names N;
    if (K == Kind::Area) {
        for (unsigned Number = 5; Number <= 31 && !Area; ++Number)
            if (NewArea::FreeNumber(Number) && std::find(Taken.begin(), Taken.end(), Number) == Taken.end())
                Area = Number;
        if (!Area) return Fail(E, "level-area-number", "The mod's areas use every number an added area can have.");
        N.Base = "Area" + NewArea::Three(Area);
    } else {
        N.Base = Capital(Id);
        if (N.Base.empty() || N.Base.size() > 40)
            return Fail(E, "level-id", "Give the level a short ID of lowercase letters and digits, such as riverbank.");
    }
    N.World = Folder + "/" + N.Base + "_P";
    for (const std::string& Part : RecipeFor(K).Sublevels)
        N.Sublevels.push_back(Folder + "/Sublevels/" + N.Base + "_" + Part);
    N.Form = Folder + "/" + (K == Kind::Area ? "NA_" : "DS_") + DandoriStage::Leaf(Capital(Id));
    for (const std::string& P : N.Sublevels)
        if (!Export::PackageName(P)) return Fail(E, "level-folder", "Choose a folder in the mod's content for the level.");
    Out = std::move(N);
    return true;
}

} } // namespace P4MapKit::NewLevel
