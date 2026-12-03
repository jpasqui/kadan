#include "core/explore_counts.h"
#include <iostream>
using namespace P4MapKit::ExploreCounts;
#define CHECK(X) do { if (!(X)) { std::cerr << __LINE__ << ": " << #X << '\n'; return 1; } } while (false)

int main() {
    // The game's classes, as its placement lists give them.
    CHECK(KindOf("/Game/Carrot4/Placeables/Objects/Otakara/GOtaKaki.GOtaKaki_C") == "Otakara");
    CHECK(KindOf("/Game/Carrot4/Placeables/Objects/Survivor/GSurvivorA.GSurvivorA_C") == "Survivor");
    CHECK(KindOf("/Game/Carrot4/Placeables/Objects/Survivor/GSurvivorKoppai.GSurvivorKoppai_C") == "Survivor");
    CHECK(KindOf("/Game/Carrot4/Placeables/Objects/Survivor/GSurvivorLeaf.GSurvivorLeaf_C") == "SurvivorLeaf");
    CHECK(KindOf("/Game/Carrot4/Placeables/Objects/Survivor/GSurvivorOlimarLeaf.GSurvivorOlimarLeaf_C") == "SurvivorLeaf");
    CHECK(KindOf("/Game/Carrot4/Placeables/Objects/Onyon/GOnyonCarryBoost.GOnyonCarryBoost_C") == "OnyonCarry");
    CHECK(KindOf("/Game/Carrot4/Placeables/Objects/Onyon/GOnyonBootUpRed.GOnyonBootUpRed_C") == "OnyonCarry");
    CHECK(KindOf("/Game/Carrot4/Placeables/WorkObjects/Kinkai/GKinkaiStation.GKinkaiStation_C") == "Kinkai");
    CHECK(KindOf("/Game/Carrot4/Placeables/WorkObjects/Shizai/GBridgeStation.GBridgeStation_C") == "ShizaiStation");
    // Ones that count for nothing: the Onion, camps, portals, pellet stands, holes, enemies, a base class.
    for (const char* None : {"/Game/Carrot4/Placeables/Onyon/GOnyon.GOnyon_C",
                             "/Game/Carrot4/Placeables/Objects/Camp/GOnyonCamp01.GOnyonCamp01_C",
                             "/Game/Carrot4/Placeables/Gimmicks/Portal/GOtakaraZukanPortal.GOtakaraZukanPortal_C",
                             "/Game/Carrot4/Placeables/WorkObjects/Shizai/GPiecePick.GPiecePick_C",
                             "/Game/Carrot4/Placeables/WorkObjects/Kinkai/GKinkaiPick.GKinkaiPick_C",
                             "/Game/Carrot4/Placeables/Gimmicks/Tateana/GTateana.GTateana_C",
                             "/Game/Carrot4/Placeables/Teki/GKochappy.GKochappy_C",
                             "/Game/Carrot4/Placeables/Objects/Survivor/Base/GSurvivorBase.GSurvivorBase_C",
                             "/Script/Carrot4.OtakaraUniActor", "", "/Game"})
        CHECK(KindOf(None).empty());
    // A creator's child of a game treasure counts as one; its own path does not decide.
    CHECK(KindOfAncestry({"/Game/Mods/example/Treasures/GBigKaki.GBigKaki_C",
                          "/Game/Carrot4/Placeables/Objects/Otakara/GOtaKaki.GOtaKaki_C",
                          "/Script/Carrot4.OtakaraUniActor"}) == "Otakara");
    CHECK(KindOfAncestry({"/Game/Mods/example/Gates/GGate.GGate_C", "/Script/Carrot4.GActor"}).empty());
    // A drop counts only when it always comes.
    CHECK(SureDrops(1, 1.0) == 1 && SureDrops(5, 1.0) == 5);
    CHECK(SureDrops(1, 0.5) == 0 && SureDrops(0, 1.0) == 0);
    Totals T;
    T.Add("Otakara", 1);
    T.Add("Otakara", 2);
    T.Add("", 4);
    T.Add("TekiDay", 0);
    CHECK(T.Get("Otakara") == 3 && T.Get("TekiDay") == 0 && T.Of.size() == 1);
    CHECK(Words("TekiDay") == "creatures" && Words("Otakara") == "treasures" && Words("Other") == "Other");
    // A gold station counts its nuggets: Cave029_F00's four (30, 40, 33, 40) make its 143.
    CHECK(Each("Kinkai", 30) + Each("Kinkai", 40) + Each("Kinkai", 33) + Each("Kinkai", 40) == 143);
    CHECK(Each("Kinkai", 0) == 0 && Each("Kinkai", -1) == 0);
    CHECK(Each("Otakara", 30) == 1 && Each("", 5) == 1);
    CHECK(Words("Kinkai") == "gold nuggets");
    std::cout << "explore_counts_test passed\n";
    return 0;
}
