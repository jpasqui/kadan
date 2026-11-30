// The flags a cooked creator level's navigation polygons get (core/navigation_cook.h).
#include "core/navigation_cook.h"
#include <iostream>
using namespace P4MapKit::NavigationExport;
#define CHECK(X) do { if (!(X)) { std::cerr << "Failed at " << __LINE__ << ": " << #X << '\n'; return 1; } } while (false)

static Poly Ground(unsigned Area, unsigned Flags) { Poly P; P.Area = std::uint8_t(Area); P.Flags = std::uint16_t(Flags); P.VertCount = 3; return P; }
static Poly Link(unsigned Area, unsigned Flags) { Poly P = Ground(Area, Flags); P.Type = 1; P.VertCount = 2; return P; }

int main()
{
    // One value for each area in the game's maps; a link's has the link bit as well.
    CHECK(GameAreaFlags("NavArea_Default") == 1);
    CHECK(GameAreaFlags("NavArea_Off") == 3);
    CHECK(GameAreaFlags("NavArea_Water") == 5);
    CHECK(GameAreaFlags("NavArea_HiddenBox") == 513);
    CHECK(GameAreaFlags("NavArea_WaterSurface") == 16385);
    CHECK(GameAreaFlags("NavArea_Closed") == 32769);
    CHECK(GameAreaFlags("NavArea_Pankuzu") == -1);
    CHECK(GameAreaFlags("NavArea_Mine") == -1);

    // The editor writes 1 for every area of the game's: its declarations of them carry no flags.
    BuiltMesh Mesh;
    Mesh.AreaIds = {{"NavArea_Default", 63}, {"NavArea_Null", 0}, {"NavArea_Off", 16}, {"NavArea_ReservePaint", 18},
        {"NavArea_Water_C", 20}, {"NavArea_Splash__L3_C", 19}, {"NavArea_Pankuzu", 17}, {"NavArea_Work", 22}};
    BuiltTile Tile;
    Tile.Polys = {Ground(63, 1), Ground(16, 1), Ground(18, 1), Ground(20, 1), Ground(19, 1), Link(63, 0x8001), Link(22, 0x8001),
        Link(16, 0x8001)};
    Mesh.Tiles.push_back(Tile);
    std::size_t Changed = 99; std::string Unknown = "x";
    CHECK(GameFlags(Mesh, Changed, Unknown));
    CHECK(Unknown.empty());
    CHECK(Changed == 5);
    const auto& P = Mesh.Tiles[0].Polys;
    CHECK(P[0].Flags == 1 && P[1].Flags == 3 && P[2].Flags == 1 && P[3].Flags == 5 && P[4].Flags == 4097);
    CHECK(P[5].Flags == 0x8001 && P[6].Flags == 0x8009 && P[7].Flags == 0x8003);
    // A second pass changes nothing.
    CHECK(GameFlags(Mesh, Changed, Unknown) && Changed == 0);

    // Ground of an area whose flags are not known is refused by name, and nothing is changed.
    BuiltMesh Bad = Mesh;
    Bad.Tiles[0].Polys[0].Flags = 7;
    Bad.Tiles[0].Polys.push_back(Ground(17, 1));
    CHECK(!GameFlags(Bad, Changed, Unknown));
    CHECK(Unknown == "NavArea_Pankuzu");
    CHECK(Bad.Tiles[0].Polys[0].Flags == 7);
    // So is ground of an area the mesh's table has no name for.
    Bad = Mesh;
    Bad.Tiles[0].Polys.push_back(Ground(40, 1));
    CHECK(!GameFlags(Bad, Changed, Unknown));
    CHECK(Unknown == "area 40");
    // Two names for one number are refused.
    Bad = Mesh;
    Bad.AreaIds["NavArea_Fly"] = 63;
    CHECK(!GameFlags(Bad, Changed, Unknown));

    // A package that cannot be read changes nothing.
    std::vector<std::uint8_t> Header{1, 2, 3}, Body{4, 5, 6};
    std::vector<CookedMesh> Meshes; Problem Error;
    CHECK(!GameFlagsCook(Header, Body, Meshes, Error));
    CHECK(!Error.Code.empty());
    CHECK((Body == std::vector<std::uint8_t>{4, 5, 6}));
    std::cout << "navigation cook ok\n";
    return 0;
}
