#include "core/new_area.h"
#include <iostream>
using namespace P4MapKit::NewArea;
#define CHECK(X) do { if (!(X)) { std::cerr << __LINE__ << ": " << #X << '\n'; return 1; } } while (false)

static Input Course() {
    Input In;
    In.ModId = "example.course";
    In.Id = "course";
    In.Name = "Terrain Course";
    In.PackageRoot = "/Game/Mods/example_course";
    In.Builds = {{"/Game/Mods/example_course/Maps/Area005_P", {"/Game/Mods/example_course/Maps/Sublevels/Area005_Ground"}}};
    In.Preview = "/Game/Mods/example_course/UI/T_Course.T_Course";
    In.Map.Texture = "/Game/Mods/example_course/UI/T_CourseRadar.T_CourseRadar";
    In.Map.Size = {true, 12000};
    In.Pikmin = {"red", "ice"};
    In.Treasures = {true, 3};
    In.Flarlic = {true, 1};
    return In;
}
static bool Has(const std::string& Text, const std::string& Part) { return Text.find(Part) != std::string::npos; }
static std::string& Json0() { static std::string J; return J; }
static std::vector<std::vector<Build>>& Planned0() { static std::vector<std::vector<Build>> P; return P; }

int main() {
    std::vector<Build> B;
    Refusal E;
    Input In = Course();
    CHECK(Plan(In, B, E));
    CHECK(B.size() == 1 && B[0].Area == 5);
    CHECK(B[0].WorldPackage == "/Game/Mods/example_course/Maps/Area005_P");
    CHECK(B[0].World == "/Game/Mods/example_course/Maps/Area005_P.Area005_P");
    CHECK(B[0].Scene == "/Game/Mods/example_course/Areas/course/Area005/SD_Area005.SD_Area005");
    CHECK(B[0].Counts == "/Game/Mods/example_course/Areas/course/Area005/APN_Area005_P.APN_Area005_P");
    // The level's own list of placement lists, named as the game names an area's (APL_Area001_P).
    CHECK(B[0].Lists == "/Game/Mods/example_course/Areas/course/Area005/APL_Area005_P.APL_Area005_P");
    CHECK(B[0].Token == "Area005");
    const std::string J = Entry(In, B);
    // The add-a-map.md example, as Kadan writes it.
    CHECK(Has(J, "\"name\":\"Terrain Course\""));
    CHECK(Has(J, "{\"name\":\"Terrain Course\",\"world\":\"/Game/Mods/example_course/Maps/Area005_P\",\"scene\":"
                 "\"/Game/Mods/example_course/Areas/course/Area005/SD_Area005.SD_Area005\","));
    CHECK(!Has(J, "builds"));
    CHECK(Has(J, "\"radar\":{\"texture\":\"/Game/Mods/example_course/UI/T_CourseRadar.T_CourseRadar\",\"size\":12000}"));
    CHECK(Has(J, "\"pikmin\":[\"red\",\"ice\"]"));
    CHECK(Has(J, "\"totals\":{\"treasures\":3,\"flarlic\":1}"));
    CHECK(!Has(J, "explore") && !Has(J, "olimar") && !Has(J, "night") && !Has(J, "unlocked"));
    // Unlocked from the start: Tsuchi's record of the area starts with its first base open.
    In.Unlocked = true;
    CHECK(Has(Entry(In, B), ",\"unlocked\":true}"));
    In.Unlocked = false;
    // Collin's message, broken into lines of about 45 characters. It shows only in Explore.
    In.Message = "The leaves here are wide enough to land on, and the stream below them never stops singing.";
    CHECK(Plan(In, B, E));
    CHECK(Has(Entry(In, B), ",\"message\":\"The leaves here are wide enough to land on,\\u000aand the stream below them never stops\\u000asinging.\"}"));
    In.Explore = false;
    CHECK(!Plan(In, B, E) && E.Code == "area-message");
    In.Explore = true;
    In.Message = std::string(601, 'a');
    CHECK(!Plan(In, B, E) && E.Code == "area-message");
    In.Message.clear();

    // The radar's optional numbers, written so they read back the same.
    In.Map.Offset = {true, {{-150.5, 20}}};
    In.Map.Angle = {true, -90};
    In.Map.Scale = {true, 3.75};
    In.Map.Limits = {true, {{-6000, 6000, 6000, -6000}}};
    CHECK(Plan(In, B, E));
    CHECK(Has(Entry(In, B), "\"offset\":[-150.5,20],\"angle\":-90,\"scale\":3.75,\"limits\":[-6000,6000,6000,-6000]"));
    CHECK(Number(0.1) == "0.1" && Number(12000) == "12000");

    // Menus and nights.
    In = Course();
    In.Explore = false;
    In.Olimar = true;
    CHECK(Plan(In, B, E) && B[0].NightsPackage.empty() && B[0].Nights.empty());
    In.Nights = {{1, 100}, {5, 250}};
    In.CampName = "Riverside";
    In.NightMessage = "Lumiknolls flicker along the ridge once the sun drops below the reeds.";
    CHECK(Plan(In, B, E));
    // The presets are rows of the area's own table, which export makes beside its scene.
    CHECK(B[0].NightsPackage == B[0].Folder + "/DT_" + B[0].Token + "_Nights");
    CHECK(B[0].Nights == B[0].NightsPackage + ".DT_" + B[0].Token + "_Nights");
    CHECK(Has(Entry(In, B), "\"explore\":false,\"olimar\":true,\"night\":[{\"preset\":\"" + B[0].Nights +
                                "\",\"row\":\"Night1\",\"difficulty\":1},{\"preset\":\"" + B[0].Nights +
                                "\",\"row\":\"Night2\",\"difficulty\":5}],\"camp_name\":\"Riverside\","
                                "\"night_message\":\"Lumiknolls flicker along the ridge once the\\u000asun drops below the reeds.\""));
    In.NightMessage = std::string(601, 'b');
    CHECK(!Plan(In, B, E) && E.Code == "area-night-message");
    In.NightMessage.clear();
    // A night-only area needs no other menu.
    In.Olimar = false;
    CHECK(Plan(In, B, E));
    CHECK(NightNumber(5) && NightNumber(7) && NightNumber(8) && NightNumber(9) && !NightNumber(6) && !NightNumber(13) && !NightNumber(15));
    // A level's objects are for the day or the night when a whole part of its name says so.
    CHECK(TimeOf("Area005_Objects") == Time::Both && TimeOf("Area005_P") == Time::Both);
    CHECK(TimeOf("Area005_Objects_Night") == Time::Night && TimeOf("Area005_night") == Time::Night);
    CHECK(TimeOf("Area005_Objects_Day") == Time::Day && TimeOf("Area001_Objects_Day_C4Upd110") == Time::Day);
    CHECK(TimeOf("Area005_NightMarket") == Time::Both && TimeOf("Area005_Holiday") == Time::Both);

    auto Refused = [&](Input X, const char* Code) { std::vector<Build> Out; Refusal Why; return !Plan(X, Out, Why) && Why.Code == Code && !Why.Message.empty(); };
    In = Course(); In.Builds = {}; CHECK(Refused(In, "area-builds"));
    In = Course(); In.Builds = {{"/Game/Mods/example_course/Maps/Area006_P", {}}}; CHECK(Refused(In, "area-slot"));
    In = Course(); In.Builds = {{"/Game/Mods/example_course/Maps/Course_P", {}}}; CHECK(Refused(In, "area-slot"));
    In = Course(); In.Builds = {{"/Game/Mods/example_course/A/Area005_P", {}}, {"/Game/Mods/example_course/B/Area007_P", {}}}; CHECK(Refused(In, "area-builds"));
    In = Course(); In.Builds = {{"/Game/Mods/example_course/Maps/Area012_P", {}}}; CHECK(Refused(In, "area-slot"));
    In = Course(); In.Builds = {{"/Game/Mods/example_course/Maps/Area032_P", {}}}; CHECK(Refused(In, "area-slot"));
    In = Course(); In.Builds = {{"/Game/Mods/example_course/Maps/Area005_P", {"/Game/Mods/example_course/Maps/Ground"}}}; CHECK(Refused(In, "area-sublevel-name"));
    In = Course(); In.Builds = {{"/Game/Mods/example_course/Maps/Area005_P", {"/Game/Mods/example_course/Maps/Area007_Ground"}}}; CHECK(Refused(In, "area-sublevel-name"));
    In = Course(); In.Builds = {{"/Game/Mods/other/Area005_P", {}}}; CHECK(Refused(In, "area-level-folder"));
    In = Course(); In.Builds = {{"", {}}}; CHECK(Refused(In, "area-level"));
    for (const char* Free : {"Area007_P", "Area008_P", "Area009_P", "Area013_P", "Area031_P"}) {
        In = Course();
        In.Builds = {{std::string("/Game/Mods/example_course/M/") + Free, {}}};
        CHECK(Plan(In, B, E) && B.size() == 1 && B[0].Token + "_P" == Free);
    }
    In = Course(); In.Id = "Course"; CHECK(Refused(In, "area-id"));
    In = Course(); In.Name = ""; CHECK(Refused(In, "area-name"));
    In = Course(); In.Name = std::string(161, 'x'); CHECK(Refused(In, "area-name"));
    In = Course(); In.Preview = "/Game/Mods/example_course/UI/T_Course"; CHECK(Refused(In, "area-preview"));
    In = Course(); In.Map.Size = {true, 0}; CHECK(Refused(In, "area-radar-size"));
    In = Course(); In.Map.Angle = {true, 400}; CHECK(Refused(In, "area-radar-angle"));
    In = Course(); In.Map.Scale = {true, 0}; CHECK(Refused(In, "area-radar-scale"));
    In = Course(); In.Map.Limits = {true, {{1, 0, 0, 1}}}; CHECK(Refused(In, "area-radar-limits"));
    In = Course(); In.Map.Texture.clear(); CHECK(Refused(In, "area-radar"));
    In = Course(); In.Map = Radar(); CHECK(Plan(In, B, E) && !Has(Entry(In, B), "radar"));
    In = Course(); In.Pikmin = {"red", "RED"}; CHECK(Refused(In, "area-pikmin"));
    In = Course(); In.Pikmin = {"red", "other.mod:glowcap"}; CHECK(Plan(In, B, E));
    In = Course(); In.Treasures = {true, 10001}; CHECK(Refused(In, "area-totals"));
    In = Course(); In.Nights = {{6, 100}}; CHECK(Refused(In, "area-night"));
    In = Course(); In.Nights = {{-1, 100}}; CHECK(Refused(In, "area-night"));
    In = Course(); In.Nights = {{1, 0}}; CHECK(Refused(In, "area-night"));
    In = Course(); In.Nights = {{1, kMostNightPoints + 1}}; CHECK(Refused(In, "area-night"));
    In = Course(); In.Nights.assign(4, {1, 100}); CHECK(Refused(In, "area-nights"));
    In = Course(); In.CampName = "Riverside"; CHECK(Refused(In, "area-camp"));
    In = Course(); In.NightMessage = "Dark ridge."; CHECK(Refused(In, "area-night-message"));
    In = Course(); In.Explore = false; CHECK(Refused(In, "area-menus"));
    In = Course(); In.PackageRoot = "/Game/Mods/example.course"; CHECK(Refused(In, "area-folder"));

    // The quest that opens the area: Tsuchi's whole-map form, naming the map's ID where the area's number goes.
    {
        std::vector<Quest> Q;
        In = Course();
        CHECK(Quests(In, Q, E) && Q.size() == 1);
        CHECK(Q[0].Row == "example.course:unlock_course");
        CHECK(Q[0].Json == "{\"from\":\"UnlockArea002\",\"JudgeEventNames\":{\"entries\":{\"Main_02_Kira_Child_01\":0}},"
                           "\"EndEventNames\":{\"entries\":{\"UnlockArea\":\"example.course:course\"}}}");
        In.OpensAfter = "Main_03_Kira";
        CHECK(Quests(In, Q, E) && Has(Q[0].Json, "{\"Main_03_Kira\":0}"));
        In.OpensAfter = "Main 03\"";
        CHECK(!Quests(In, Q, E) && E.Code == "area-opens-after");
        In.OpensAfter.clear();
        CHECK(!Quests(In, Q, E) && E.Code == "area-opens-after");
        In = Course();
        In.Id = std::string(40, 'a');
        CHECK(Quests(In, Q, E) && Q[0].Row.size() - In.ModId.size() - 1 == 47);
        In.Id = std::string(41, 'a');
        CHECK(!Quests(In, Q, E) && E.Code == "area-id-length");
        CHECK(std::string(kQuestTable) == "/Game/Carrot4/Core/Quest/DT_QuestEtc.DT_QuestEtc");
    }

    std::vector<Input> Areas{Course(), Course()};
    Areas[1].Id = "garden";
    CHECK(!Section(Areas, Json0(), Planned0(), E) && E.Code == "area-number-twice");
    Areas[1].Builds = {{"/Game/Mods/example_course/Maps/Area007_P", {}}};
    std::string Json;
    std::vector<std::vector<Build>> Planned;
    CHECK(Section(Areas, Json, Planned, E) && Planned.size() == 2 && Json.find("{\"course\":{") == 0 && Has(Json, ",\"garden\":{"));
    Areas[1].Id = "course";
    CHECK(!Section(Areas, Json, Planned, E) && E.Code == "area-id-twice");
    std::cout << "new area tests passed\n";
    return 0;
}
