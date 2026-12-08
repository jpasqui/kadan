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
    CHECK(Challenge.WorldSettings ==
          (std::vector<std::pair<std::string, std::string>>{{"PresetStartName", "Poko2"}, {"MaxUndilatedFrameTime", "0.03"}}));
    const Recipe Battle = RecipeFor(Kind::HubBattle);
    CHECK(Count(Battle, kCaptain) == 1 && Count(Battle, kOlimar) == 1 && Count(Battle, kOnion) == 2 &&
          Count(Battle, kOnionCamp) == 2 && Count(Battle, kShip) == 0);
    CHECK(Battle.WorldSettings ==
          (std::vector<std::pair<std::string, std::string>>{
              {"PresetStartName", "YYB2"},
              {"bSplitScreen", "True"},
              {"VsPopParameterAsset", "/Game/Carrot4/Core/VS/Pop/VPP_AI01.VPP_AI01"},
              {"MaxUndilatedFrameTime", "0.03"},
          }));
    CHECK(RecipeFor(Kind::TitleBattle).WorldSettings == Battle.WorldSettings);
    // Each team's camp has its own number, as in the game's battles: the second team's is 1, the first keeps the
    // class's 0.
    for (const Actor& A : Battle.Actors)
        if (A.Class == kOnionCamp)
            CHECK(A.X < 0 ? A.Properties.empty()
                          : A.Properties == (std::vector<std::pair<std::string, std::string>>{{"AreaBaseCamp.BaseCampId", "1"}}));
    // The base stands on the starter floor, whose top is kGround: a camp's own ground is at its origin, and the
    // captain starts 10 cm above the camp. With the heights of the game's own level the base hung 50 cm above it.
    for (Kind K : {Kind::Area, Kind::Challenge, Kind::HubBattle, Kind::TitleBattle, Kind::NightArea, Kind::CaveFloor,
             Kind::CaveLastFloor})
        for (const Actor& A : RecipeFor(K).Actors) {
            if (A.Class == kShip || A.Class == kShipCamp || A.Class == kOnion || A.Class == kOnionCamp) CHECK(A.Z == kGround);
            if (A.Class == kCaptain || A.Class == kOlimar) CHECK(A.Z == kGround + 10);
        }

    // An area with a night is an area with Objects_Day (day-only objects) and Objects_Night (Lumiknoll and glow). Its base is in Objects (both).
    const Recipe Night = RecipeFor(Kind::NightArea);
    CHECK(Night.Sublevels == (std::vector<std::string>{"Ground", "Objects", "Player", "Objects_Day", "Objects_Night"}));
    CHECK(P4MapKit::NewArea::TimeOf("Area005_" + Night.Sublevels[3]) == P4MapKit::NewArea::Time::Day);
    CHECK(P4MapKit::NewArea::TimeOf("Area005_" + Night.Sublevels[4]) == P4MapKit::NewArea::Time::Night);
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
        CHECK(Find(R, kEnv)->Properties.size() == 2 &&
              Find(R, kEnv)->Properties[0].second.find("EP_Cave_Soil_Bright") != std::string::npos &&
              Find(R, kEnv)->Properties[1].first == "SkyLight.Cubemap" &&
              Find(R, kEnv)->Properties[1].second.find("TC_stg_Common_Panorama02_Small_HDR") != std::string::npos);
        CHECK(Count(R, kCaptain) == 1 && Count(R, kShip) == 1 && Count(R, kShipCamp) == 1 && Count(R, kNavBounds) == 1);
        CHECK(Count(R, kHole) == (K == Kind::CaveFloor) && Count(R, kExit) == (K == Kind::CaveLastFloor));
        CHECK(R.WorldSettings == (std::vector<std::pair<std::string, std::string>>{{"MaxUndilatedFrameTime", "0.03"}}) &&
              R.FloorSize > 0);
    }
    // Outdoor areas, challenges and battles save SkyLight.SourceType = SLS_CapturedScene so the game's
    // arrival sky-light cache fills instead of capturing an empty cubemap.
    for (Kind K : {Kind::Area, Kind::NightArea, Kind::Challenge, Kind::HubBattle, Kind::TitleBattle}) {
        const Recipe R = RecipeFor(K);
        const Actor* EnvActor = Find(R, kEnv);
        CHECK(EnvActor != nullptr);
        CHECK(std::find(EnvActor->Properties.begin(), EnvActor->Properties.end(),
                  std::pair<std::string, std::string>{"SkyLight.SourceType", "SLS_CapturedScene"}) !=
              EnvActor->Properties.end());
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
              "/Game/Carrot4/Terrain/Cave/Type/Common/HDRI/Textures/TC_stg_Common_Panorama02_Small_HDR.TC_stg_Common_Panorama02_Small_HDR",
              "/Game/Carrot4/MasterMaterial/Unique/Black/M_Black_Master.M_Black_Master"}));
    CHECK(Assets(Challenge).size() == 2 && Assets(Challenge)[0] == Env + "Cave/Cave_Blocks/Base/EP_Cave_Blocks_Bright.EP_Cave_Blocks_Bright");
    CHECK(Assets(Battle).size() == 3 &&
          Assets(Battle)[0] == Env + "Cave/Cave_Blocks/DDB/EP_Cave_VS_Blocks_Bright.EP_Cave_VS_Blocks_Bright" &&
          Assets(Battle)[2] == "/Game/Carrot4/Core/VS/Pop/VPP_AI01.VPP_AI01");
    CHECK(NamesObject("/Game/Carrot4/A.A") && !NamesObject("Poko2") && !NamesObject("(bSuckWasurena=True)"));

    // Names, in the game's folders for each kind: an area as Carrot4/Maps/Main/Area/Area001/Area001_P, with its
    // sublevels in Sublevels beside it.
    const std::string Root = "/Game/Mods/example_course";
    Names N;
    unsigned Number = 0;
    Refusal E;
    CHECK(Plan(Kind::Area, Root, "course", {}, N, Number, E));
    CHECK(Number == 5 && N.Base == "Area005" && N.Folder == Root + "/Maps/Main/Area/Area005");
    CHECK(N.World == Root + "/Maps/Main/Area/Area005/Area005_P");
    CHECK(N.Sublevels.size() == 3 && N.Sublevels[0] == Root + "/Maps/Main/Area/Area005/Sublevels/Area005_Ground");
    CHECK(N.Form == Root + "/Maps/Main/Area/Area005/NA_Course");
    CHECK(Plan(Kind::Area, Root, "garden", {5, 7}, N, Number, E) && Number == 8 && N.Base == "Area008" &&
          N.World == Root + "/Maps/Main/Area/Area008/Area008_P");
    CHECK(Plan(Kind::Area, Root, "x", {5, 7, 8, 9}, N, Number, E) && Number == 13);
    std::vector<unsigned> All{5, 7, 8, 9};
    for (unsigned I = 13; I <= 31; ++I) All.push_back(I);
    CHECK(!Plan(Kind::Area, Root, "x", All, N, Number, E) && E.Code == "level-area-number");
    CHECK(Plan(Kind::NightArea, Root, "dusk", {5}, N, Number, E) && Number == 7);
    CHECK(N.Sublevels[3] == Root + "/Maps/Main/Area/Area007/Sublevels/Area007_Objects_Day" &&
          N.Sublevels[4] == Root + "/Maps/Main/Area/Area007/Sublevels/Area007_Objects_Night" &&
          N.Form == Root + "/Maps/Main/Area/Area007/NA_Dusk");
    // The area numbers of levels already in the mod, by their names.
    CHECK(AreaOf("Area005_P") == 5 && AreaOf("Area031_P") == 31 && AreaOf("Area5_P") == 0 && AreaOf("Area005") == 0 &&
          AreaOf("AreaX05_P") == 0 && AreaOf("Grotto_F00_P") == 0 && AreaOf("Area005_Ground") == 0);
    // A Dandori Challenge where the game keeps its challenges, among the caves (Cave003/Cave003_F00/Cave003_F00_P is
    // the Dandori Day Care), in a folder of its own.
    CHECK(Plan(Kind::Challenge, Root, "river_bank", {}, N, Number, E));
    CHECK(N.Base == "RiverBank" && Number == 0 && N.Folder == Root + "/Maps/Madori/Cave/RiverBank");
    CHECK(N.World == Root + "/Maps/Madori/Cave/RiverBank/RiverBank_P");
    CHECK(N.Sublevels[2] == Root + "/Maps/Madori/Cave/RiverBank/Sublevels/RiverBank_Player");
    CHECK(N.Form == Root + "/Maps/Madori/Cave/RiverBank/DS_RiverBank");
    // The sublevel names pass the stage's own rule: each contains the level's name without _P.
    for (const std::string& S : N.Sublevels) CHECK(P4MapKit::DandoriStage::Contains(P4MapKit::DandoriStage::Leaf(S), N.Base));
    CHECK(!Plan(Kind::Challenge, Root, "River Bank", {}, N, Number, E) && E.Code == "level-id");
    CHECK(!Plan(Kind::Challenge, "", "riverbank", {}, N, Number, E) && E.Code == "level-folder");
    CHECK(!Plan(Kind::Challenge, "/Game/Mods/example.course", "riverbank", {}, N, Number, E) && E.Code == "level-folder");
    // Both battles where the game keeps its own, as Carrot4/Maps/Madori/Ddb/DDB_AI001/DDB_AI001_P.
    for (Kind K : {Kind::HubBattle, Kind::TitleBattle}) {
        CHECK(Plan(K, Root, "arena", {}, N, Number, E));
        CHECK(N.World == Root + "/Maps/Madori/Ddb/Arena/Arena_P" && N.Form == Root + "/Maps/Madori/Ddb/Arena/DS_Arena");
        CHECK(N.Sublevels[0] == Root + "/Maps/Madori/Ddb/Arena/Sublevels/Arena_Ground");
    }
    // A cave's floors each in a folder of their own in the cave's, as Carrot4/Maps/Madori/Cave/Cave033/Cave033_F00/
    // Cave033_F00_P, and its form in the cave's folder, which all its floors share.
    CHECK(Plan(Kind::CaveFloor, Root, "grotto", {}, N, Number, E, 0));
    CHECK(N.Base == "Grotto_F00" && Number == 0 && N.Folder == Root + "/Maps/Madori/Cave/Grotto/Grotto_F00");
    CHECK(N.World == Root + "/Maps/Madori/Cave/Grotto/Grotto_F00/Grotto_F00_P");
    CHECK(N.Sublevels[1] == Root + "/Maps/Madori/Cave/Grotto/Grotto_F00/Sublevels/Grotto_F00_Objects");
    CHECK(N.Form == Root + "/Maps/Madori/Cave/Grotto/NC_Grotto");
    CHECK(Plan(Kind::CaveLastFloor, Root, "grotto", {}, N, Number, E, 15));
    CHECK(N.World == Root + "/Maps/Madori/Cave/Grotto/Grotto_F15/Grotto_F15_P" &&
          N.Form == Root + "/Maps/Madori/Cave/Grotto/NC_Grotto");

    // Stock sublevel streaming split: placement/script/demo/sound sublevels are LevelStreamingDynamic
    // (never auto-loaded at runtime), while visual/structural/player sublevels are LevelStreamingAlwaysLoaded.
    for (const char* Dynamic : {"Objects", "Objects_Day", "Objects_Night", "Teki", "Teki_Day", "Teki_Night", "NPC",
             "Demo", "Sound", "LVS_Objects", "LVS_Demo", "Hero_Objects", "Hero_Teki"})
        CHECK(IsDynamicSublevelPart(Dynamic));
    for (const char* Always : {"Ground", "GameArea", "Background", "Foliage", "Plants", "Effects", "Player",
             "SoundOption", ""})
        CHECK(!IsDynamicSublevelPart(Always));
    CHECK(!Plan(Kind::CaveLastFloor, Root, "grotto", {}, N, Number, E, 16) && E.Code == "level-floors");
    // No two kinds share a level's package for one ID: a cave and a challenge named alike share only the cave's folder.
    Names Stage, Floor0;
    CHECK(Plan(Kind::Challenge, Root, "grotto", {}, Stage, Number, E) && Plan(Kind::CaveFloor, Root, "grotto", {}, Floor0, Number, E));
    CHECK(Stage.World != Floor0.World && Stage.Form != Floor0.Form && Stage.Sublevels[0] != Floor0.Sublevels[0]);
    std::cout << "new level tests passed\n";
    return 0;
}
