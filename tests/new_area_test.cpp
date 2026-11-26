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
    In.Builds = {{"/Game/Mods/example_course/Maps/Area007_P", {"/Game/Mods/example_course/Maps/Area007_Ground"}},
                 {"/Game/Mods/example_course/Maps/Area005_P", {"/Game/Mods/example_course/Maps/Sublevels/Area005_Ground"}}};
    In.Preview = "/Game/Mods/example_course/UI/T_Course.T_Course";
    In.Map.Texture = "/Game/Mods/example_course/UI/T_CourseRadar.T_CourseRadar";
    In.Map.Size = {true, 12000};
    In.Pikmin = {"red", "ice"};
    In.Treasures = {true, 3};
    In.Flarlic = {true, 1};
    return In;
}
static bool Has(const std::string& Text, const std::string& Part) { return Text.find(Part) != std::string::npos; }

int main() {
    std::vector<Build> B;
    Refusal E;
    Input In = Course();
    CHECK(Plan(In, B, E));
    CHECK(B.size() == 2 && B[0].Area == 5 && B[1].Area == 7); // in slot order
    CHECK(B[0].WorldPackage == "/Game/Mods/example_course/Maps/Area005_P");
    CHECK(B[0].World == "/Game/Mods/example_course/Maps/Area005_P.Area005_P");
    CHECK(B[0].Scene == "/Game/Mods/example_course/Areas/course/Area005/SD_Area005.SD_Area005");
    CHECK(B[1].Counts == "/Game/Mods/example_course/Areas/course/Area007/APN_Area007_P.APN_Area007_P");
    CHECK(B[1].Token == "Area007");
    const std::string J = Entry(In, B);
    // The add-a-map.md example, as Kadan writes it.
    CHECK(Has(J, "\"name\":\"Terrain Course\""));
    CHECK(Has(J, "\"builds\":[{\"world\":\"/Game/Mods/example_course/Maps/Area005_P\",\"scene\":"
                 "\"/Game/Mods/example_course/Areas/course/Area005/SD_Area005.SD_Area005\"},{\"world\":"));
    CHECK(Has(J, "\"radar\":{\"texture\":\"/Game/Mods/example_course/UI/T_CourseRadar.T_CourseRadar\",\"size\":12000}"));
    CHECK(Has(J, "\"pikmin\":[\"red\",\"ice\"]"));
    CHECK(Has(J, "\"totals\":{\"treasures\":3,\"flarlic\":1}"));
    CHECK(!Has(J, "explore") && !Has(J, "olimar") && !Has(J, "night"));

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
    In.Nights = {{"/Game/Mods/example_course/DT_Nights.DT_Nights", "FirstNight", 1}};
    In.CampName = "Riverside";
    CHECK(Plan(In, B, E));
    CHECK(Has(Entry(In, B), "\"explore\":false,\"olimar\":true,\"night\":[{\"preset\":\"/Game/Mods/example_course/DT_Nights.DT_Nights\","
                            "\"row\":\"FirstNight\",\"difficulty\":1}],\"camp_name\":\"Riverside\""));

    auto Refused = [&](Input X, const char* Code) { std::vector<Build> Out; Refusal Why; return !Plan(X, Out, Why) && Why.Code == Code && !Why.Message.empty(); };
    In = Course(); In.Builds = {}; CHECK(Refused(In, "area-builds"));
    In = Course(); In.Builds = {{"/Game/Mods/example_course/Maps/Area006_P", {}}}; CHECK(Refused(In, "area-slot"));
    In = Course(); In.Builds = {{"/Game/Mods/example_course/Maps/Course_P", {}}}; CHECK(Refused(In, "area-slot"));
    In = Course(); In.Builds = {{"/Game/Mods/example_course/A/Area005_P", {}}, {"/Game/Mods/example_course/B/Area005_P", {}}}; CHECK(Refused(In, "area-slot"));
    In = Course(); In.Builds = {{"/Game/Mods/example_course/Maps/Area005_P", {"/Game/Mods/example_course/Maps/Ground"}}}; CHECK(Refused(In, "area-sublevel-name"));
    In = Course(); In.Builds = {{"/Game/Mods/example_course/Maps/Area005_P", {"/Game/Mods/example_course/Maps/Area007_Ground"}}}; CHECK(Refused(In, "area-sublevel-name"));
    In = Course(); In.Builds = {{"/Game/Mods/other/Area005_P", {}}}; CHECK(Refused(In, "area-level-folder"));
    In = Course(); In.Builds = {{"", {}}}; CHECK(Refused(In, "area-level"));
    In = Course();
    In.Builds = {{"/Game/Mods/example_course/M/Area005_P", {}}, {"/Game/Mods/example_course/M/Area007_P", {}},
                 {"/Game/Mods/example_course/M/Area008_P", {}}, {"/Game/Mods/example_course/M/Area009_P", {}}};
    CHECK(Plan(In, B, E) && B.size() == 4 && B[3].Token == "Area009");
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
    In = Course(); In.Nights = {{"/Game/Mods/example_course/DT_Nights.DT_Nights", "N", 6}}; CHECK(Refused(In, "area-night"));
    In = Course(); In.Nights.assign(4, {"/Game/Mods/example_course/DT_Nights.DT_Nights", "N", 1}); CHECK(Refused(In, "area-nights"));
    In = Course(); In.CampName = "Riverside"; CHECK(Refused(In, "area-camp"));
    In = Course(); In.Explore = false; CHECK(Refused(In, "area-menus"));
    In = Course(); In.PackageRoot = "/Game/Mods/example.course"; CHECK(Refused(In, "area-folder"));

    // The quest that opens the area: Tsuchi's whole-map form, one row for an area with one build.
    {
        std::vector<Quest> Q;
        std::string Why;
        In = Course();
        CHECK(Plan(In, B, E) && Quests(In, B, Q, Why, E) && Q.empty() && Has(Why, "more than one free area"));
        In.Builds.pop_back();
        CHECK(Plan(In, B, E) && B.size() == 1 && B[0].Area == 7);
        CHECK(Quests(In, B, Q, Why, E) && Q.size() == 1 && Why.empty());
        CHECK(Q[0].Row == "example.course:unlock_course_area007");
        CHECK(Q[0].Json == "{\"from\":\"UnlockArea002\",\"JudgeEventNames\":{\"entries\":{\"Main_02_Kira_Child_01\":0}},"
                           "\"EndEventNames\":{\"entries\":{\"UnlockArea\":7}}}");
        In.OpensAfter = "Main_03_Kira";
        CHECK(Quests(In, B, Q, Why, E) && Has(Q[0].Json, "{\"Main_03_Kira\":0}"));
        In.OpensAfter = "Main 03\"";
        CHECK(!Quests(In, B, Q, Why, E) && E.Code == "area-opens-after");
        In.OpensAfter.clear();
        CHECK(!Quests(In, B, Q, Why, E) && E.Code == "area-opens-after");
        CHECK(std::string(kQuestTable) == "/Game/Carrot4/Core/Quest/DT_QuestEtc.DT_QuestEtc");
    }

    std::vector<Input> Areas{Course(), Course()};
    Areas[1].Id = "garden";
    std::string Json;
    std::vector<std::vector<Build>> Planned;
    CHECK(Section(Areas, Json, Planned, E) && Planned.size() == 2 && Json.find("{\"course\":{") == 0 && Has(Json, ",\"garden\":{"));
    Areas[1].Id = "course";
    CHECK(!Section(Areas, Json, Planned, E) && E.Code == "area-id-twice");
    std::cout << "new area tests passed\n";
    return 0;
}
