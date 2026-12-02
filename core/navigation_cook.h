#pragma once
#include "navigation_stock.h"

// A level the editor cooked itself (a creator's area, cave floor or stage): the polygons of its navigation meshes
// get the flags the game's maps give their areas. docs/internals/navigation.md.
namespace P4MapKit { namespace NavigationExport {
// The flags of a ground polygon of the area in the game's maps. A link's have 0x8000 as well. -1 for an area none
// of the game's maps uses, whose flags are not known.
inline int GameAreaFlags(const std::string& Area) {
    static const std::map<std::string,int> Flags={
        {"NavArea_AvatarAndWorkPikmin",8193},{"NavArea_Branch",33},{"NavArea_Closed",32769},{"NavArea_Default",1},
        {"NavArea_DefaultLowCost",1},{"NavArea_Fly",65},{"NavArea_FlyOff",17},{"NavArea_Happy",1025},
        {"NavArea_HappyNoJump",257},{"NavArea_HiddenBox",513},{"NavArea_LowHeight",0},{"NavArea_Null",0},
        {"NavArea_Obstacle",1},{"NavArea_ObstacleLight",1},{"NavArea_ObstacleOff",3},{"NavArea_Off",3},
        {"NavArea_ReservePaint",1},{"NavArea_Splash",4097},{"NavArea_Water",5},{"NavArea_WaterSurface",16385},
        {"NavArea_Work",9},{"NavArea_WorkPikminOnly",2049}};
    const auto I=Flags.find(Area); return I==Flags.end() ? -1 : I->second;
}
namespace CookDetail {
// A Blueprint area class is named with _C, and a level's own copy of one with __L and a number before that.
inline std::string AreaName(std::string Name) {
    if (Name.size()>2 && Name.compare(Name.size()-2,2,"_C")==0) {
        Name.resize(Name.size()-2);
        const auto At=Name.rfind("__L");
        if (At!=std::string::npos && At+3<Name.size() &&
            Name.find_first_not_of("0123456789",At+3)==std::string::npos) Name.resize(At);
    }
    return Name;
}
}
// Gives every polygon of the mesh the game's flags for its area. Changed counts the polygons whose flags differed.
// Unknown names the area that stopped it: one with no name in the mesh's table, or one whose flags are not known.
inline bool GameFlags(BuiltMesh& Mesh, std::size_t& Changed, std::string& Unknown) {
    std::map<unsigned,int> Flags;
    for (const auto& Area:Mesh.AreaIds) {
        const int Known=GameAreaFlags(CookDetail::AreaName(Area.first));
        if (!Flags.emplace(Area.second,Known).second) { Unknown=Area.first; return false; }
    }
    std::size_t Count=0;
    for (const auto& Tile:Mesh.Tiles) for (const auto& P:Tile.Polys) {
        const auto I=Flags.find(P.Area);
        if (I==Flags.end() || I->second<0) {
            Unknown="area "+std::to_string(unsigned(P.Area));
            for (const auto& Area:Mesh.AreaIds) if (Area.second==P.Area) Unknown=Area.first;
            return false;
        }
    }
    for (auto& Tile:Mesh.Tiles) for (auto& P:Tile.Polys) {
        const std::uint16_t Wanted=std::uint16_t(Flags.at(P.Area)|(P.Type ? 0x8000 : 0));
        if (P.Flags!=Wanted) { P.Flags=Wanted; ++Count; }
    }
    Changed=Count; Unknown.clear(); return true;
}
struct CookedMesh {
    std::string Name, Class;
    std::size_t Tiles=0, Polygons=0, Links=0, Changed=0;
    float Radius=0;
    // False for a mesh of the engine's own class, which the game's navigation system discards. It is left as it is.
    bool Game=false;
};
// Header and Body are a cooked level's .umap and .uexp. Body is changed only on success, and stays the same size.
// A navigation mesh without tiles is left as it is and has no Tiles in Out.
inline bool GameFlagsCook(const std::vector<std::uint8_t>& Header, std::vector<std::uint8_t>& Body,
    std::vector<CookedMesh>& Out, Problem& Error) {
    const auto Package=ReadPackage(Header,Body);
    if (!Package.Error.Code.empty()) { Error={Package.Error.Code,""}; return false; }
    std::vector<std::uint8_t> Result=Body; std::vector<CookedMesh> Meshes;
    for (const auto& Export:Package.Exports) {
        std::string Class;
        if (!Package.Reference(Export.Class,Class)) { Error={"navigation-stock-class",""}; return false; }
        const bool Game=StockDetail::StartsWith(Class,"/Script/Carrot4.RecastNavMesh");
        if (!Game && !StockDetail::StartsWith(Class,"/Script/NavigationSystem.RecastNavMesh")) continue;
        CookedMesh Row; Row.Name=Export.Name; Row.Class=Class; Row.Game=Game;
        if (!Game) { Meshes.push_back(std::move(Row)); continue; }
        const std::size_t Start=Export.Offset, End=Export.Offset+Export.Size;
        StockActor Actor;
        if (!ReadStockActor(Body,Package.Names,Start,End,Export.Name,Class,Actor,Error)) {
            if (Error.Code!="navigation-empty-navmesh") return false;
            Error={}; Meshes.push_back(std::move(Row)); continue;
        }
        std::string Unknown;
        if (!GameFlags(Actor.Mesh,Row.Changed,Unknown)) {
            Error={"navigation-cook-unknown-area","The navigation mesh "+Export.Name+" has ground of the area "+Unknown+
                ", whose flags in the game are not known. Give that ground another navigation area."};
            return false;
        }
        std::vector<std::uint8_t> Tail; std::string Code;
        if (!EncodePayload(Actor.Mesh.Settings,Actor.Mesh.Tiles,Tail,Code)) { Error={Code,""}; return false; }
        const auto Properties=ReadPropertyEnvelopes(Body,Package.Names,Start,End);
        if (!Properties.Error.Code.empty() || Properties.End<Start || Properties.End>End || Tail.size()!=End-Properties.End) {
            Error={"navigation-cook-size",""}; return false;
        }
        std::copy(Tail.begin(),Tail.end(),Result.begin()+std::ptrdiff_t(Properties.End));
        Row.Tiles=Actor.Mesh.Tiles.size();
        for (const auto& Tile:Actor.Mesh.Tiles) {
            Row.Radius=Tile.Header.WalkableRadius;
            for (const auto& P:Tile.Polys) ++(P.Type ? Row.Links : Row.Polygons);
        }
        Meshes.push_back(std::move(Row));
    }
    Body=std::move(Result); Out=std::move(Meshes); Error={}; return true;
}
}}
