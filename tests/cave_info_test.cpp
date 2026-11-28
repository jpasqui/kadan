#include "core/cave_info.h"
#include <iostream>
using namespace P4MapKit::CaveInfo;
#define CHECK(X) do { if (!(X)) { std::cerr << __LINE__ << ": " << #X << '\n'; return 1; } } while (false)

static bool Has(const std::string& Text, const std::string& Part) { return Text.find(Part) != std::string::npos; }
static std::size_t Count(const std::string& Text, const std::string& Part) {
    std::size_t N = 0;
    for (std::size_t At = Text.find(Part); At != std::string::npos; At = Text.find(Part, At + 1)) ++N;
    return N;
}

int main() {
    // A story cave of two floors, as the game's Cave033 has it: Red and Ice shown, Ice found, two treasures on the
    // first floor and one on the second, a castaway on the second.
    Input Cave;
    Cave.Row = "Cave_example_course_hollow";
    Cave.Shown = Bit(0) | Bit(7);
    Cave.Found = Bit(7);
    Cave.Treasures = {2, 1};
    Cave.Castaways = {0, 1};
    const std::string J = Row(Cave);
    CHECK(J.compare(0, 2, "[{") == 0 && J.compare(J.size() - 2, 2, "}]") == 0);
    CHECK(Has(J, "\"Name\":\"Cave_example_course_hollow\",\"CaveImageId\":\"EUICaveImageId::None\",\"TextureIndex\":0,"));
    CHECK(Has(J, "\"FeatureIcon01\":true,\"FeatureIcon02\":false") && Has(J, "\"FeatureIcon07\":false,\"FeatureIcon08\":true,"));
    CHECK(Has(J, "\"GetColorIcon01\":false") && Has(J, "\"GetColorIcon08\":true,"));
    CHECK(Has(J, "\"Otakara\":[2,1],\"SURVIVOR\":[0,1],\"Rule\":\"EUICaveRule::Normal\",\"bUnlock\":true"));
    CHECK(Has(J, "\"IsDarkness\":false,\"SpawnPikminColor\":0,\"TargetPikminColor\":[],\"Difiiculity\":0,\"Timer\":0"));
    CHECK(Has(J, "\"bFixedMap\":false,\"FixedNum\":-1,"));
    CHECK(Has(J, "\"ActiveLogBook\":false,\"ContentsName\":\"\",\"LabelName\":\"\",\"SceneNpcInfoKey\":\"None\",\"VPPRAsset\":\"\"}]"));
    // The row's name and every one of UICaveInfoTable's 36 fields, once each, in the order of the game's rows.
    CHECK(Count(J, "\":") == 37);
    for (const char* Field : {"HeroFeaturePikminColor", "RecommendPikmin", "ActiveLogBook", "FeatureIcon08", "GetColorIcon08"})
        CHECK(Count(J, std::string("\"") + Field + "\"") == 1);

    // A challenge suggests the Pikmin it starts with, in the order given, and shows its time and difficulty.
    Input Stage;
    Stage.Row = "CaveSP_example_course_riverbank";
    Stage.Kind = Rule::Challenge;
    Stage.Shown = Stage.Found = Bit(2) | Bit(5) | Bit(7);
    Stage.Suggested = {2, 7, 5};
    Stage.Difficulty = 3;
    Stage.Timer = 420;
    Stage.RecommendPikmin = 25;
    Stage.FixedNum = 1234567;
    const std::string S = Row(Stage);
    CHECK(Has(S, "\"Rule\":\"EUICaveRule::Poko\""));
    CHECK(Has(S, "\"TargetPikminColor\":[\"EPikminColor::Yellow\",\"EPikminColor::Ice\",\"EPikminColor::Purple\"]"));
    CHECK(Has(S, "\"Difiiculity\":3,\"Timer\":420") && Has(S, "\"RecommendPikmin\":25") && Has(S, "\"FixedNum\":1234567"));
    CHECK(Has(S, "\"FeatureIcon03\":true") && Has(S, "\"GetColorIcon06\":true") && Has(S, "\"Otakara\":[],\"SURVIVOR\":[]"));
    Stage.Kind = Rule::Battle;
    CHECK(Has(Row(Stage), "\"Rule\":\"EUICaveRule::WaiwaiSeijin\""));
    Stage.Suggested = {9};
    CHECK(Has(Row(Stage), "\"TargetPikminColor\":[]"));
    CHECK(Bit(8) == 0 && Bit(3) == 8);
    return 0;
}
