#include "core/new_level.h"
#include <iostream>
using namespace P4MapKit::NewLevel;
#define CHECK(X) do { if (!(X)) { std::cerr << __LINE__ << ": " << #X << '\n'; return 1; } } while (false)

static int Count(const Recipe& R, const std::string& Class) {
    int N = 0;
    for (const Actor& A : R.Actors) N += A.Class == Class;
    return N;
}
static const Actor* Find(const Recipe& R, const std::string& Class) {
    for (const Actor& A : R.Actors) if (A.Class == Class) return &A;
    return nullptr;
}

int main() {
    // Every kind has the game's environment, sky, rule and navigation bounds in its persistent level.
    for (Kind K : {Kind::Area, Kind::Challenge, Kind::HubBattle, Kind::TitleBattle}) {
        const Recipe R = RecipeFor(K);
        CHECK(R.Sublevels == (std::vector<std::string>{"Ground", "Objects", "Player"}));
        CHECK(Count(R, kEnv) == 1 && Count(R, kSky) == 1 && Count(R, kNavBounds) == 1);
        CHECK(R.FloorSize > 0 && !R.WorldSettings.empty());
        for (const Actor& A : R.Actors) {
            CHECK(!A.Label.empty());
            CHECK(A.Sublevel.empty() || A.Sublevel == "Objects" || A.Sublevel == "Player");
        }
    }
    const Recipe Area = RecipeFor(Kind::Area);
    CHECK(Count(Area, Rule("BP_CarrotGameRuleStory")) == 1 && Count(Area, kCaptain) == 1 && Count(Area, kShip) == 1 &&
          Count(Area, kShipCamp) == 1 && Count(Area, kOnion) == 0);
    CHECK(Find(Area, kCaptain)->Sublevel == "Player" && Find(Area, kShip)->Sublevel == "Objects");
    CHECK(Area.WorldSettings[0].first == "CameraClassOverride");
    const Recipe Challenge = RecipeFor(Kind::Challenge);
    const Actor* Rule0 = Find(Challenge, Rule("BP_CarrotGameRuleStoryCaveOtakaraCollect"));
    CHECK(Rule0 && Rule0->Properties[0].first == "GameSettings" &&
          Rule0->Properties[0].second.find("GameRule=StoryCaveOtakaraCollection") != std::string::npos &&
          Rule0->Properties[0].second.find("Minutes=5") != std::string::npos);
    CHECK(Challenge.WorldSettings[0].second == "Poko2");
    const Recipe Battle = RecipeFor(Kind::HubBattle);
    CHECK(Count(Battle, kCaptain) == 1 && Count(Battle, kOlimar) == 1 && Count(Battle, kOnion) == 2 &&
          Count(Battle, kOnionCamp) == 2 && Count(Battle, kShip) == 0);
    CHECK(Battle.WorldSettings[0].second == "YYB2");
    // The base stands on the starter floor, whose top is kGround: a camp's own ground is at its origin, and the
    // captain starts 10 cm above the camp. With the heights of the game's own level the base hung 50 cm above it.
    for (Kind K : {Kind::Area, Kind::Challenge, Kind::HubBattle, Kind::TitleBattle, Kind::NightArea, Kind::CaveFloor,
             Kind::CaveLastFloor})
        for (const Actor& A : RecipeFor(K).Actors) {
            if (A.Class == kShip || A.Class == kShipCamp || A.Class == kOnion || A.Class == kOnionCamp) CHECK(A.Z == kGround);
            if (A.Class == kCaptain || A.Class == kOlimar) CHECK(A.Z == kGround + 10);
        }

    // An area with a night is an area with a Lumiknoll and glow there at night only. Its base is there at both.
    const Recipe Night = RecipeFor(Kind::NightArea);
    CHECK(Night.Sublevels == (std::vector<std::string>{"Ground", "Objects", "Player", "Objects_Night"}));
    CHECK(P4MapKit::NewArea::TimeOf("Area005_" + Night.Sublevels[3]) == P4MapKit::NewArea::Time::Night);
    CHECK(Count(Night, kLumiknoll) == 1 && Count(Night, kGlow) == 4 && Count(Area, kLumiknoll) == 0);
    for (const Actor& A : Night.Actors)
        CHECK((A.Sublevel == kNightPart) == (A.Class == kLumiknoll || A.Class == kGlow));
    CHECK(Night.Actors.size() == Area.Actors.size() + 5 && Night.WorldSettings == Area.WorldSettings);
    CHECK(Find(Night, kShip)->Sublevel == "Objects");
    // A cave's floors run the story's rule with no clock. Each but the last has a hole, and the last the way out.
    for (Kind K : {Kind::CaveFloor, Kind::CaveLastFloor}) {
        const Recipe R = RecipeFor(K);
        CHECK(R.Sublevels == (std::vector<std::string>{"Ground", "Objects", "Player"}));
        const Actor* Story = Find(R, Rule("BP_CarrotGameRuleStory"));
        CHECK(Story && Story->Properties[0].second == "(bDisableTimer=True,CaveThemeType=Soil)");
        CHECK(Find(R, kEnv)->Properties.size() == 1 &&
              Find(R, kEnv)->Properties[0].second.find("EP_Cave_Soil_Bright") != std::string::npos);
        CHECK(Count(R, kCaptain) == 1 && Count(R, kShip) == 1 && Count(R, kShipCamp) == 1 && Count(R, kNavBounds) == 1);
        CHECK(Count(R, kHole) == (K == Kind::CaveFloor) && Count(R, kExit) == (K == Kind::CaveLastFloor));
        CHECK(R.WorldSettings.empty() && R.FloorSize > 0);
    }
    CHECK(Find(RecipeFor(Kind::CaveFloor), kHole)->Properties[0] ==
          (std::pair<std::string, std::string>{"PortalTrigger.PortalType", "DownPortal"}));

    // The game's objects a recipe's values name, which the project has to hold: each environment, the sky's material
    // and an area's camera, once each. A value that is not an object's path is none of them.
    const std::string Env = "/Game/Carrot4/Core/Graphics/GraphicsEnv/";
    CHECK(Assets(Area) == (std::vector<std::string>{
              Env + "Area/Area001/EP_Area001_Day.EP_Area001_Day", Env + "Area/Area001/EP_Area001_Night.EP_Area001_Night",
              "/Game/Carrot4/Terrain/Sky/Area_Common/MI_stg_Area_Common_Day_Sky_Panning_Clouds2.MI_stg_Area_Common_Day_Sky_Panning_Clouds2",
              "/Game/Carrot4/Core/Camera/BP_CarrotPlayerCamera_Dither.BP_CarrotPlayerCamera_Dither_C"}));
    CHECK(Assets(Night) == Assets(Area));
    CHECK(Assets(RecipeFor(Kind::CaveFloor)) == (std::vector<std::string>{
              Env + "Cave/Cave_Soil/EP_Cave_Soil_Bright.EP_Cave_Soil_Bright",
              "/Game/Carrot4/MasterMaterial/Unique/Black/M_Black_Master.M_Black_Master"}));
    CHECK(Assets(Challenge).size() == 2 && Assets(Challenge)[0] == Env + "Cave/Cave_Blocks/Base/EP_Cave_Blocks_Bright.EP_Cave_Blocks_Bright");
    CHECK(Assets(Battle).size() == 2 && Assets(Battle)[0] == Env + "Cave/Cave_Blocks/DDB/EP_Cave_VS_Blocks_Bright.EP_Cave_VS_Blocks_Bright");
    CHECK(NamesObject("/Game/Carrot4/A.A") && !NamesObject("Poko2") && !NamesObject("(bSuckWasurena=True)"));

    // Names.
    Names N;
    unsigned Number = 0;
    Refusal E;
    CHECK(Plan(Kind::Area, "/Game/Mods/example_course/Maps", "course", {}, N, Number, E));
    CHECK(Number == 5 && N.World == "/Game/Mods/example_course/Maps/Area005_P" && N.Base == "Area005");
    CHECK(N.Sublevels.size() == 3 && N.Sublevels[0] == "/Game/Mods/example_course/Maps/Sublevels/Area005_Ground");
    CHECK(N.Form == "/Game/Mods/example_course/Maps/NA_Course");
    CHECK(Plan(Kind::Area, "/Game/Mods/example_course/Maps", "garden", {5, 7}, N, Number, E) && Number == 8 &&
          N.Base == "Area008");
    CHECK(Plan(Kind::Area, "/Game/Mods/example_course/Maps", "x", {5, 7, 8, 9}, N, Number, E) && Number == 13);
    std::vector<unsigned> All{5, 7, 8, 9};
    for (unsigned I = 13; I <= 31; ++I) All.push_back(I);
    CHECK(!Plan(Kind::Area, "/Game/Mods/example_course/Maps", "x", All, N, Number, E) && E.Code == "level-area-number");
    CHECK(Plan(Kind::Challenge, "/Game/Mods/example_course/Stages", "river_bank", {}, N, Number, E));
    CHECK(N.World == "/Game/Mods/example_course/Stages/RiverBank_P" && N.Base == "RiverBank" && Number == 0);
    CHECK(N.Sublevels[2] == "/Game/Mods/example_course/Stages/Sublevels/RiverBank_Player");
    CHECK(N.Form == "/Game/Mods/example_course/Stages/DS_RiverBank");
    // The sublevel names pass the stage's own rule: each contains the level's name without _P.
    for (const std::string& S : N.Sublevels) CHECK(P4MapKit::DandoriStage::Contains(P4MapKit::DandoriStage::Leaf(S), N.Base));
    CHECK(!Plan(Kind::Challenge, "/Game/Mods/example_course/Stages", "River Bank", {}, N, Number, E) && E.Code == "level-id");
    CHECK(!Plan(Kind::Challenge, "", "riverbank", {}, N, Number, E) && E.Code == "level-folder");
    CHECK(Plan(Kind::NightArea, "/Game/Mods/example_course/Maps", "dusk", {5}, N, Number, E) && Number == 7);
    CHECK(N.Sublevels[3] == "/Game/Mods/example_course/Maps/Sublevels/Area007_Objects_Night" &&
          N.Form == "/Game/Mods/example_course/Maps/NA_Dusk");
    // A cave's floors share its form.
    CHECK(Plan(Kind::CaveFloor, "/Game/Mods/example_course/Maps", "grotto", {}, N, Number, E, 0));
    CHECK(N.World == "/Game/Mods/example_course/Maps/Grotto_F00_P" && N.Base == "Grotto_F00" && Number == 0);
    CHECK(N.Sublevels[1] == "/Game/Mods/example_course/Maps/Sublevels/Grotto_F00_Objects");
    CHECK(N.Form == "/Game/Mods/example_course/Maps/NC_Grotto");
    CHECK(Plan(Kind::CaveLastFloor, "/Game/Mods/example_course/Maps", "grotto", {}, N, Number, E, 15));
    CHECK(N.World == "/Game/Mods/example_course/Maps/Grotto_F15_P" && N.Form == "/Game/Mods/example_course/Maps/NC_Grotto");
    CHECK(!Plan(Kind::CaveLastFloor, "/Game/Mods/example_course/Maps", "grotto", {}, N, Number, E, 16) && E.Code == "level-floors");
    std::cout << "new level tests passed\n";
    return 0;
}
