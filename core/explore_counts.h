#pragma once
// What a placed object counts for in an area's exploration totals, as the game's placement lists have it.
//
// Each row of the game's placement lists names the kind it counts for (ExploreRateType), and a level's counts asset
// (ActorPlacedNumAsset, APN_<world>) holds how many of each kind the level has. Read from 440 of the game's 1.1.1
// placement lists, 2026-11-27 (docs/internals/game-data.md has the evidence). The kind follows the class:
//
//   /Game/Carrot4/Placeables/Objects/Otakara/<G...>     Otakara        every treasure
//   /Game/Carrot4/Placeables/Objects/Survivor/<G...>    Survivor       GSurvivorA, GSurvivorKoppai
//                                         ...Leaf       SurvivorLeaf   GSurvivorLeaf, GSurvivorOlimarLeaf
//   /Game/Carrot4/Placeables/Objects/Onyon/<G...>       OnyonCarry     GOnyonCarry*, GOnyonBootUpRed
//   .../WorkObjects/Kinkai/GKinkaiStation               Kinkai
//   .../WorkObjects/Shizai/GBridgeStation               ShizaiStation
//
// Only classes straight in those folders count (Survivor/Base/GSurvivorBase does not). Everything else is None:
// Onions, camps, portals, pellets, enemies. A hole (GTateana) counts as ShizaiTateana in 4 of the game's 46 rows,
// set by something Kadan has not found, so Kadan leaves holes at None.
//
// A gold nugget station counts its nuggets, not itself: the sum of its PieceStationAIComponent's PieceNum is the
// Kinkai count of 39 of the 40 game levels with stations (1.1.1; Cave012_F00 counts 5 more).
//
// The counts add three things the rows do not show:
//   - TekiDay: each placed creature (an actor whose AI component is a TekiAIComponent) in an area's day level.
//     Area001's 39 day rows of its Teki sublevel are 37 creatures and 2 eggs, and its counts say 37. Creature rows
//     carry None. Caves count 0, and so does the Olimar mode's level.
//   - What placed objects drop: Cave033_F00 counts 2 treasures for 1 treasure row, and its second is a jelly's drop
//     (GCrushJelly_M dropping GOtaMatDollLB). A drop counts for its class's kind.
//   - Every kind the game has is in the asset, at 0 when there is none.
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace P4MapKit {
namespace ExploreCounts {

inline constexpr const char* kTreasure = "Otakara";
inline constexpr const char* kCastaway = "Survivor";
inline constexpr const char* kLeafling = "SurvivorLeaf";
inline constexpr const char* kOnion = "OnyonCarry";
inline constexpr const char* kGold = "Kinkai";
inline constexpr const char* kBridge = "ShizaiStation";
inline constexpr const char* kCreature = "TekiDay";

// The folder and the asset name of a class path: "/Game/A/B/GName.GName_C" gives "/Game/A/B" and "GName".
inline bool Split(const std::string& Path, std::string& Folder, std::string& Name)
{
    const std::size_t Slash = Path.rfind('/');
    if (Slash == std::string::npos || Slash == 0)
        return false;
    Folder = Path.substr(0, Slash);
    Name = Path.substr(Slash + 1);
    const std::size_t Dot = Name.find('.');
    if (Dot != std::string::npos)
        Name.resize(Dot);
    return !Name.empty();
}

// The kind a game class counts for, or empty. Path is a Blueprint class's path ("/Game/...GOtaKaki.GOtaKaki_C").
inline std::string KindOf(const std::string& Path)
{
    std::string Folder, Name;
    if (!Split(Path, Folder, Name) || Name.size() < 2 || Name[0] != 'G')
        return std::string();
    const std::string Objects = "/Game/Carrot4/Placeables/Objects/";
    const std::string Work = "/Game/Carrot4/Placeables/WorkObjects/";
    if (Folder == Objects + "Otakara")
        return kTreasure;
    if (Folder == Objects + "Survivor")
        return Name.size() > 4 && Name.compare(Name.size() - 4, 4, "Leaf") == 0 ? kLeafling : kCastaway;
    if (Folder == Objects + "Onyon")
        return kOnion;
    if (Folder == Work + "Kinkai" && Name == "GKinkaiStation")
        return kGold;
    if (Folder == Work + "Shizai" && Name == "GBridgeStation")
        return kBridge;
    return std::string();
}

// The kind of a class by its ancestry, nearest first: the first of the game's classes in it that counts decides, so a
// creator's child of a game treasure counts as a treasure. Paths outside the game's own folders are passed over.
inline std::string KindOfAncestry(const std::vector<std::string>& Ancestry)
{
    for (const std::string& Path : Ancestry)
    {
        const std::string Kind = KindOf(Path);
        if (!Kind.empty())
            return Kind;
    }
    return std::string();
}

// A kind in words, for what export tells the creator.
inline std::string Words(const std::string& Kind)
{
    const std::pair<const char*, const char*> Named[] = {{kTreasure, "treasures"}, {kCastaway, "castaways"},
        {kLeafling, "leafling castaways"}, {kOnion, "Onion items"}, {kGold, "gold nuggets"},
        {kBridge, "bridge stations"}, {kCreature, "creatures"}, {"ShizaiTateana", "holes"}};
    for (const auto& One : Named)
        if (Kind == One.first)
            return One.second;
    return Kind;
}

// How many of each kind a level holds.
struct Totals
{
    std::map<std::string, long long> Of;
    void Add(const std::string& Kind, long long Count)
    {
        if (!Kind.empty() && Count > 0)
            Of[Kind] += Count;
    }
    long long Get(const std::string& Kind) const
    {
        const auto Found = Of.find(Kind);
        return Found == Of.end() ? 0 : Found->second;
    }
};

// What one object of a kind counts for: a gold nugget station its nuggets, any other object one.
inline long long Each(const std::string& Kind, long long Nuggets)
{
    return Kind == kGold ? (Nuggets > 0 ? Nuggets : 0) : 1;
}

// How many times a drop is made for sure: its least number when it always drops, else none. A drop that may not
// come (a ratio below 1, or conditions, which the caller checks) is not counted, so the area can be finished
// whatever drops.
inline long SureDrops(long MinNum, double DropRatio)
{
    return DropRatio >= 1.0 && MinNum > 0 ? MinNum : 0;
}

} // namespace ExploreCounts
} // namespace P4MapKit
