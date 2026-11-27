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
        CHECK(!R.Floor.empty() && R.FloorSize > 0 && !R.WorldSettings.empty());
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
    std::cout << "new level tests passed\n";
    return 0;
}
