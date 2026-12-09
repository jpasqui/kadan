#include "core/dandori_stage.h"
#include <cstring>
#include <iostream>
using namespace P4MapKit::DandoriStage;
#define CHECK(X) do { if (!(X)) { std::cerr << __LINE__ << ": " << #X << '\n'; return 1; } } while (false)

// Tsuchi's stage_key (framework/game/new_stages.cpp), restated: the scene's object name is SD_, the kind's
// prefix and a key of letters, digits and underscores with no reserved word; the floor adds _F00.
static bool TsuchiKey(const std::string& Scene, const std::string& Floor, const char* Prefix) {
    auto Object = [](const std::string& Path) { return Path.substr(Path.rfind('.') + 1); };
    const std::string S = Object(Scene), F = Object(Floor);
    const std::size_t P = std::strlen(Prefix);
    if (S.size() <= P + 3 || S.size() - 3 >= 64 || S.compare(0, 3, "SD_") || S.compare(3, P, Prefix) ||
        F != S + "_F00")
        return false;
    for (std::size_t At = 3 + P; At < S.size(); ++At) {
        for (const char* Word : {"Transition", "CaveSP", "CaveVS", "CaveLVS"})
            if (Contains(S.substr(At, std::strlen(Word)), Word) && S.size() - At >= std::strlen(Word)) return false;
        const char C = S[At];
        if (!((C >= 'A' && C <= 'Z') || (C >= 'a' && C <= 'z') || (C >= '0' && C <= '9') || C == '_')) return false;
    }
    return true;
}
static std::size_t Members(const std::string& Json) {
    // Top-level members of a flat entry: count the commas outside nested objects and strings.
    std::size_t Count = 1, Depth = 0;
    bool Text = false;
    for (std::size_t I = 0; I < Json.size(); ++I) {
        const char C = Json[I];
        if (Text) { if (C == '\\') ++I; else if (C == '"') Text = false; continue; }
        if (C == '"') Text = true;
        else if (C == '{') ++Depth;
        else if (C == '}') --Depth;
        else if (C == ',' && Depth == 1) ++Count;
    }
    return Count;
}

static Input Riverbank() {
    Input In;
    In.Kind = Menu::Challenge;
    In.ModId = "example.course";
    In.Id = "riverbank";
    In.Name = "Riverbank";
    In.PackageRoot = "/Game/Mods/example_course";
    In.World = "/Game/Mods/example_course/Stages/Riverbank_P";
    In.Sublevels = {"/Game/Mods/example_course/Stages/Riverbank_Player",
        "/Game/Mods/example_course/Stages/Sublevels/Riverbank_Ground"};
    return In;
}

int main() {
    Names N;
    Refusal E;
    Input In = Riverbank();
    CHECK(Plan(In, N, E));
    CHECK(N.Key == "CaveSP_example_course_riverbank");
    CHECK(N.Scene == "/Game/Mods/example_course/Stages/riverbank/SD_CaveSP_example_course_riverbank."
                     "SD_CaveSP_example_course_riverbank");
    CHECK(N.Floor == "/Game/Mods/example_course/Stages/riverbank/SD_CaveSP_example_course_riverbank_F00."
                     "SD_CaveSP_example_course_riverbank_F00");
    CHECK(TsuchiKey(N.Scene, N.Floor, "CaveSP_"));
    CHECK(N.MenuRow == N.Key && !N.MenuTable.empty() && N.PresetRow == "Start");
    // The level's own list of placement lists, beside its counts in the stage's folder, named after the level.
    CHECK(N.ListsPackage == "/Game/Mods/example_course/Stages/riverbank/APL_Riverbank_P");
    CHECK(N.Lists == N.ListsPackage + ".APL_Riverbank_P");
    CHECK(N.CountsPackage == "/Game/Mods/example_course/Stages/riverbank/APN_CaveSP_example_course_riverbank");
    const std::string Challenge = Entry(In, N);
    CHECK(Members(Challenge) == 8);
    CHECK(Challenge.find("\"area\":\"Area500_P\"") != std::string::npos);
    CHECK(Challenge.find("\"kind\":\"challenge\"") != std::string::npos);
    CHECK(Challenge.find("\"world\":\"/Game/Mods/example_course/Stages/Riverbank_P\"") != std::string::npos);
    CHECK(Challenge.find("\"ui\":{\"table\":") != std::string::npos);

    // Each menu uses its own prefix. The title screen's battles have no menu row.
    In.Kind = Menu::HubBattle;
    CHECK(Plan(In, N, E) && N.Key == "CaveVS_example_course_riverbank" && TsuchiKey(N.Scene, N.Floor, "CaveVS_"));
    CHECK(Members(Entry(In, N)) == 8 && Entry(In, N).find("\"kind\":\"battle\"") != std::string::npos);
    In.Kind = Menu::TitleBattle;
    CHECK(Plan(In, N, E) && N.Key == "CaveLVS_example_course_riverbank" && TsuchiKey(N.Scene, N.Floor, "CaveLVS_"));
    CHECK(N.MenuTable.empty() && Members(Entry(In, N)) == 6);
    CHECK(N.Lists == "/Game/Mods/example_course/Stages/riverbank/APL_Riverbank_P.APL_Riverbank_P"); // a battle's too
    CHECK(Entry(In, N).find("APL_") == std::string::npos);  // the level names it, not the entry
    CHECK(Entry(In, N).find("\"ui\"") == std::string::npos && Entry(In, N).find("\"area\"") == std::string::npos);
    // Unlocked from the start adds one member to either kind, and none without it.
    CHECK(Entry(In, N).find("unlocked") == std::string::npos);
    In.Unlocked = true;
    CHECK(Members(Entry(In, N)) == 7 && Entry(In, N).find(",\"unlocked\":true}") != std::string::npos);
    In.Kind = Menu::Challenge;
    CHECK(Plan(In, N, E) && Members(Entry(In, N)) == 9);
    In.Kind = Menu::TitleBattle;
    In.Unlocked = false;
    CHECK(Plan(In, N, E));

    // A battle's description and the panel's pictures, each one more member. Jin's list shows no description.
    In.Description = "Two teams.\nOne garden.";
    In.Pictures = {"/Game/Mods/example_course/UI/T_Riverbank.T_Riverbank"};
    CHECK(Plan(In, N, E) && Members(Entry(In, N)) == 8);
    CHECK(Entry(In, N).find(",\"description\":\"Two teams.\\u000aOne garden.\",\"pictures\":[\"/Game/Mods/example_course/UI/"
                            "T_Riverbank.T_Riverbank\"]}") != std::string::npos);
    In.Kind = Menu::HubBattle;
    In.Unlocked = true;
    CHECK(Plan(In, N, E) && Members(Entry(In, N)) == 11);
    In.Kind = Menu::Challenge;
    CHECK(!Plan(In, N, E) && E.Code == "stage-description");
    In.Description.clear();
    In.Pictures.assign(4, "/Game/Mods/example_course/UI/T_Riverbank.T_Riverbank");
    CHECK(!Plan(In, N, E) && E.Code == "stage-pictures");
    In.Pictures = {"T_Riverbank"};
    CHECK(!Plan(In, N, E) && E.Code == "stage-pictures");
    In.Pictures.clear();
    In.Kind = Menu::HubBattle;
    In.Description = std::string(601, 'a');
    CHECK(!Plan(In, N, E) && E.Code == "stage-description");
    In.Description = std::string(600, 'a');
    CHECK(Plan(In, N, E));
    In.Description.clear();
    In.Unlocked = false;
    In.Kind = Menu::TitleBattle;
    CHECK(Plan(In, N, E));

    // Lines breaks text at spaces for panels that do not wrap, and keeps the creator's own breaks.
    CHECK(Lines("aaa bbb ccc", 7) == "aaa bbb\nccc");
    CHECK(Lines("aaa\r\nbbb ccc", 3) == "aaa\nbbb\nccc");
    CHECK(Lines("abcdefghij k", 4) == "abcdefghij\nk");
    CHECK(Lines("caf\xc3\xa9 caf\xc3\xa9", 9) == "caf\xc3\xa9 caf\xc3\xa9"); // characters, not bytes
    CHECK(TextUnits("ab\ncd") == 5 && TextUnits("ab\tcd") == -1);
    CHECK(Plan(In, N, E)); // a title battle keeps no story record
    CHECK(std::string(StockParent(Menu::TitleBattle)) == "SD_CaveLVS" && std::string(StockParent(Menu::Challenge)) == "SD_Cave");

    // A dot or hyphen of an ID becomes an underscore in the key, and the stage's folder takes no dot.
    In = Riverbank();
    In.ModId = "a-b.c";
    In.Id = "river.bank-2";
    CHECK(Plan(In, N, E) && N.Key == "CaveSP_a_b_c_river_bank_2" && TsuchiKey(N.Scene, N.Floor, "CaveSP_"));
    CHECK(N.ScenePackage.find("/Stages/river_bank-2/") != std::string::npos);

    // Display names: escaped in JSON, counted in UTF-16 units.
    In = Riverbank();
    In.Name = "Riverbank \"Rapids\"";
    CHECK(Plan(In, N, E) && Entry(In, N).find("\"name\":\"Riverbank \\\"Rapids\\\"\"") != std::string::npos);
    In.Name = std::string(160, 'x');
    CHECK(Plan(In, N, E));
    In.Name = std::string(161, 'x');
    CHECK(!Plan(In, N, E) && E.Code == "stage-name");
    In.Name.clear();
    for (int I = 0; I < 80; ++I) In.Name += "\xF0\x9F\x8C\xB1"; // 80 seedlings, two units each
    CHECK(Plan(In, N, E));
    In.Name += "x";
    CHECK(!Plan(In, N, E) && E.Code == "stage-name");
    for (const char* Bad : {"", "a\nb", "\xC0\x80", "\xED\xA0\x80", "\xE2\x82", "\xFF"}) {
        In.Name = Bad;
        CHECK(!Plan(In, N, E) && E.Code == "stage-name");
    }

    // Refusals say what to change.
    auto Refused = [&](Input X, const char* Code) { Names Out; Refusal Why; return !Plan(X, Out, Why) && Why.Code == Code && !Why.Message.empty(); };
    In = Riverbank(); In.Id = "River"; CHECK(Refused(In, "stage-id"));
    In = Riverbank(); In.Id = "-river"; CHECK(Refused(In, "stage-id"));
    In = Riverbank(); In.Id = std::string(48, 'a'); CHECK(Refused(In, "stage-id"));
    In = Riverbank(); In.ModId = ""; CHECK(Refused(In, "stage-mod-id"));
    In = Riverbank(); In.ModId = std::string(40, 'm'); In.Id = std::string(20, 's'); CHECK(Refused(In, "stage-key-length"));
    In = Riverbank(); In.ModId = std::string(31, 'm'); In.Id = std::string(24, 's');
    CHECK(Plan(In, N, E) && N.Key.size() == 63 && TsuchiKey(N.Scene, N.Floor, "CaveSP_"));
    // A portal leads to the stage by its first floor's key, and only to a stage the plan takes: the longest key too.
    CHECK(PortalKey(In.Kind, In.ModId, In.Id) == N.Key + "_F00");
    In.Id += "s"; CHECK(Refused(In, "stage-key-length"));
    CHECK(PortalKey(In.Kind, In.ModId, In.Id).empty());
    CHECK(PortalKey(Menu::HubBattle, "example.course", "river-bank") == "CaveVS_example_course_river_bank_F00");
    CHECK(PortalKey(Menu::Challenge, "example.course", "cavesp-room").empty());
    CHECK(PortalKey(Menu::Challenge, "", "riverbank").empty() && PortalKey(Menu::Challenge, "example", "River").empty());
    In = Riverbank(); In.Id = "cavesp-room"; CHECK(Refused(In, "stage-key-reserved"));
    In = Riverbank(); In.ModId = "my.transition"; CHECK(Refused(In, "stage-key-reserved"));
    In = Riverbank(); In.World = "/Game/Mods/other/Riverbank_P"; CHECK(Refused(In, "stage-world-folder"));
    In = Riverbank(); In.World = "/Game/Mods/example_course/Riverbank"; CHECK(Refused(In, "stage-world-name"));
    In = Riverbank(); In.World = ""; CHECK(Refused(In, "stage-world"));
    In = Riverbank(); In.Sublevels.push_back("/Game/Mods/example_course/Stages/Lighting"); CHECK(Refused(In, "stage-sublevel-name"));
    In = Riverbank(); In.Sublevels.push_back("/Game/Mods/example_course/Stages/RIVERBANK_light"); CHECK(Plan(In, N, E));
    In = Riverbank(); In.Sublevels.push_back(In.Sublevels[0]); CHECK(Refused(In, "stage-sublevel"));
    In = Riverbank(); In.PackageRoot = "/Game/Mods/example.course"; CHECK(Refused(In, "stage-folder"));

    // A section joins its stages and refuses a repeated ID or level.
    std::vector<Input> Stages{Riverbank(), Riverbank()};
    Stages[1].Id = "pond";
    Stages[1].World = "/Game/Mods/example_course/Stages/Pond_P";
    Stages[1].Sublevels = {"/Game/Mods/example_course/Stages/Pond_Player"};
    std::string Json;
    std::vector<Names> Planned;
    CHECK(Section(Stages, Json, Planned, E) && Planned.size() == 2);
    CHECK(Json.front() == '{' && Json.back() == '}' && Json.find("\"riverbank\":{") == 1 && Json.find(",\"pond\":{") != std::string::npos);
    const std::string Held = Json;
    Stages[1].Id = "riverbank";
    CHECK(!Section(Stages, Json, Planned, E) && E.Code == "stage-id-twice" && Json == Held && Planned.size() == 2);
    Stages[1].Id = "pond";
    Stages[1].World = "/Game/Mods/example_course/Stages/RIVERBANK_P";
    Stages[1].Sublevels = {};
    CHECK(!Section(Stages, Json, Planned, E) && E.Code == "stage-world-twice");
    CHECK(!Section({}, Json, Planned, E) && E.Code == "stage-none");
    // The menu's difficulty and a challenge's medals.
    {
        Input M = Riverbank();
        CHECK(Plan(M, N, E) && N.MedalsPackage.empty() && N.Medals.empty());
        M.Bronze = 160; M.Silver = 190; M.Gold = 220;
        CHECK(Plan(M, N, E));
        CHECK(N.MedalsPackage == "/Game/Mods/example_course/Stages/riverbank/DT_CaveSP_example_course_riverbank_Medals");
        CHECK(N.Medals == N.MedalsPackage + ".DT_CaveSP_example_course_riverbank_Medals");
        CHECK(N.MedalsRow == "Riverbank_P"); // the game finds a medal row by the level's name
        CHECK(Members(Entry(M, N)) == 8);  // the medals go in the level's game rule, not the entry
        M.Silver = 150;
        CHECK(!Plan(M, N, E) && E.Code == "stage-medals");
        M.Silver = 190; M.Bronze = 0;
        CHECK(!Plan(M, N, E) && E.Code == "stage-medals");
        M.Bronze = 160; M.Gold = kMostScore + 1;
        CHECK(!Plan(M, N, E) && E.Code == "stage-medals");
        M.Gold = 220; M.Kind = Menu::HubBattle;
        CHECK(!Plan(M, N, E) && E.Code == "stage-medals-menu");
        M = Riverbank();
        M.Difficulty = 6;
        CHECK(!Plan(M, N, E) && E.Code == "stage-difficulty");
        M.Difficulty = 0;
        CHECK(!Plan(M, N, E) && E.Code == "stage-difficulty");
        M.Difficulty = 3;
        CHECK(Plan(M, N, E));
        M.Kind = Menu::TitleBattle; M.Difficulty = 0; // a title battle has no menu row
        CHECK(Plan(M, N, E));
    }
    // The menu's time from the level's clock.
    CHECK(MenuSeconds(7, 0, false) == 420 && MenuSeconds(4, 30, false) == 270 && MenuSeconds(5, -1, false) == 300);
    CHECK(MenuSeconds(-1, -1, false) == -1 && MenuSeconds(7, 0, true) == -1 && MenuSeconds(0, 0, false) == -1);

    std::cout << "dandori stage tests passed\n";
    return 0;
}
