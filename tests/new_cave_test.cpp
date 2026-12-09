#include "core/new_cave.h"
#include <iostream>
using namespace P4MapKit::NewCave;
#define CHECK(X) do { if (!(X)) { std::cerr << __LINE__ << ": " << #X << '\n'; return 1; } } while (false)

static Input Hollow() {
    Input In;
    In.ModId = "example.course";
    In.Id = "hollow";
    In.Name = "Riverbank Hollow";
    In.PackageRoot = "/Game/Mods/example_course";
    In.Floors = {"/Game/Mods/example_course/Caves/Hollow_F00_P", "/Game/Mods/example_course/Caves/Hollow_F01_P"};
    return In;
}
static bool Has(const std::string& Text, const std::string& Part) { return Text.find(Part) != std::string::npos; }

// Tsuchi's rule for a cave's scenes (DESIGN.md, "Added caves"): the parent is SD_Cave_ and letters, digits and
// underscores, and floor n is the parent's name and _F with two digits.
static bool TsuchiKey(const Names& N) {
    auto Name = [](const std::string& Path) { return Path.substr(Path.rfind('.') + 1); };
    const std::string Scene = Name(N.Scene);
    if (Scene.compare(0, 8, "SD_Cave_") || Scene.size() <= 8 || Scene != "SD_" + N.Key) return false;
    for (char C : Scene.substr(3))
        if (!((C >= 'A' && C <= 'Z') || (C >= 'a' && C <= 'z') || (C >= '0' && C <= '9') || C == '_')) return false;
    for (std::size_t I = 0; I < N.Floors.size(); ++I)
        if (Name(N.Floors[I].Scene) != Scene + "_F" + Two(I) || N.Floors[I].Key != N.Key + "_F" + Two(I)) return false;
    return true;
}

int main() {
    Names N;
    Refusal E;
    Input In = Hollow();
    CHECK(Plan(In, N, E));
    CHECK(N.Key == "Cave_example_course_hollow" && TsuchiKey(N));
    CHECK(N.Scene == "/Game/Mods/example_course/Caves/hollow/SD_Cave_example_course_hollow.SD_Cave_example_course_hollow");
    CHECK(N.Floors.size() == 2 && N.Floors[1].Key == "Cave_example_course_hollow_F01");
    CHECK(N.Floors[0].CountsPackage == "/Game/Mods/example_course/Caves/hollow/APN_Cave_example_course_hollow_F00");
    // Each floor's own list of placement lists is named after its level, in the floor's folder.
    CHECK(N.Floors[0].Lists == "/Game/Mods/example_course/Caves/hollow/F00/APL_Hollow_F00_P.APL_Hollow_F00_P");
    CHECK(N.Floors[1].ListsPackage == "/Game/Mods/example_course/Caves/hollow/F01/APL_Hollow_F01_P");
    CHECK(N.Floors[0].World == In.Floors[0] && N.Floors[1].ListFolder == "/Game/Mods/example_course/Caves/hollow/F01");
    CHECK(N.MenuRow == N.Key && N.MenuTable == "/Game/Mods/example_course/Caves/hollow/DT_Cave_example_course_hollow_Menu."
                                               "DT_Cave_example_course_hollow_Menu");

    // The entry: name, scene, floors with their levels, and the menu row. No area or pictures unless given.
    const std::string J = Entry(In, N);
    CHECK(Has(J, "{\"name\":\"Riverbank Hollow\",\"scene\":\"/Game/Mods/example_course/Caves/hollow/SD_Cave_example_course_hollow."));
    CHECK(Has(J, ",\"floors\":[{\"scene\":\"/Game/Mods/example_course/Caves/hollow/SD_Cave_example_course_hollow_F00."
                 "SD_Cave_example_course_hollow_F00\",\"world\":\"/Game/Mods/example_course/Caves/Hollow_F00_P\"},{"));
    CHECK(Has(J, ",\"ui\":{\"table\":\"/Game/Mods/example_course/Caves/hollow/DT_Cave_example_course_hollow_Menu."
                 "DT_Cave_example_course_hollow_Menu\",\"row\":\"Cave_example_course_hollow\"}}"));
    CHECK(!Has(J, "area") && !Has(J, "pictures"));
    In.Area = "example.course:course";
    In.Pictures = {"/Game/Mods/example_course/UI/T_Hollow.T_Hollow"};
    CHECK(Plan(In, N, E));
    CHECK(Has(Entry(In, N), ",\"area\":\"example.course:course\",\"pictures\":[\"/Game/Mods/example_course/UI/T_Hollow.T_Hollow\"]}"));

    // Refusals.
    In = Hollow();
    In.Floors.clear();
    CHECK(!Plan(In, N, E) && E.Code == "cave-floors");
    In.Floors.assign(17, "");
    for (std::size_t I = 0; I < In.Floors.size(); ++I) In.Floors[I] = "/Game/Mods/example_course/Caves/F" + Two(I) + "_P";
    CHECK(!Plan(In, N, E) && E.Code == "cave-floors");
    In.Floors.resize(16);
    CHECK(Plan(In, N, E) && N.Floors.back().Key == N.Key + "_F15");
    In.Floors = {"/Game/Mods/example_course/Caves/A_P", "/Game/Mods/example_course/Caves/a_p"};
    CHECK(!Plan(In, N, E) && E.Code == "cave-floors");
    // Two floors' levels of one name in different folders keep lists of their own.
    In.Floors = {"/Game/Mods/example_course/Caves/Upper/Floor_P", "/Game/Mods/example_course/Caves/Lower/Floor_P"};
    CHECK(Plan(In, N, E) && N.Floors[0].ListsPackage != N.Floors[1].ListsPackage);
    In = Hollow();
    In.Area = "course";
    CHECK(!Plan(In, N, E) && E.Code == "cave-area");
    In = Hollow();
    In.Pictures.assign(4, "/Game/Mods/example_course/UI/T_Hollow.T_Hollow");
    CHECK(!Plan(In, N, E) && E.Code == "cave-pictures");
    In = Hollow();
    In.Name.clear();
    CHECK(!Plan(In, N, E) && E.Code == "cave-name");
    In = Hollow();
    In.Id = std::string(46, 'a');
    CHECK(!Plan(In, N, E) && E.Code == "cave-key-length");
    // The floors' keys from the IDs alone are the plan's, and there are none for IDs the plan refuses.
    CHECK(FloorKeys(In.ModId, In.Id, 2).empty() && FloorKeys("", "hollow", 2).empty());
    CHECK(FloorKeys("example.course", "Hollow", 2).empty() && FloorKeys("example.course", "hollow", 0).empty());
    In = Hollow();
    CHECK(Plan(In, N, E));
    const std::vector<std::string> Keys = FloorKeys(In.ModId, In.Id, In.Floors.size());
    CHECK(Keys.size() == 2 && Keys[0] == N.Floors[0].Key && Keys[1] == N.Floors[1].Key);
    CHECK(FloorKeys(In.ModId, In.Id, 40).size() == kMostFloors);

    // The section: two caves, an ID each, levels of their own, and seven at most to an area.
    std::vector<Input> Caves{Hollow(), Hollow()};
    Caves[1].Id = "depths";
    Caves[1].Floors = {"/Game/Mods/example_course/Caves/Depths_F00_P"};
    std::string Section;
    std::vector<Names> Planned;
    CHECK(P4MapKit::NewCave::Section(Caves, Section, Planned, E) && Planned.size() == 2);
    CHECK(Section.compare(0, 11, "{\"hollow\":{") == 0 && Has(Section, "},\"depths\":{"));
    Caves[1].Floors = Caves[0].Floors;
    CHECK(!P4MapKit::NewCave::Section(Caves, Section, Planned, E) && E.Code == "cave-floors");
    Caves[1].Id = "hollow";
    Caves[1].Floors = {"/Game/Mods/example_course/Caves/Depths_F00_P"};
    CHECK(!P4MapKit::NewCave::Section(Caves, Section, Planned, E) && E.Code == "cave-id");
    Caves.clear();
    for (int I = 0; I < 8; ++I) {
        Input C = Hollow();
        C.Id = "cave" + std::to_string(I);
        C.Floors = {"/Game/Mods/example_course/Caves/C" + std::to_string(I) + "_P"};
        C.Area = "example.course:course";
        Caves.push_back(C);
    }
    CHECK(!P4MapKit::NewCave::Section(Caves, Section, Planned, E) && E.Code == "cave-area");
    Caves.pop_back();
    CHECK(P4MapKit::NewCave::Section(Caves, Section, Planned, E));
    Caves.clear();
    CHECK(!P4MapKit::NewCave::Section(Caves, Section, Planned, E) && E.Code == "cave-none");
    return 0;
}
