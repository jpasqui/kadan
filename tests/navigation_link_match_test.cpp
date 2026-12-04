// Host test of the step of core/navigation_convert.h that finds the bake's own copy of a link carried over from the
// game's navigation (Matching) and gives it the game's values (Adopt).
#include "core/navigation_convert.h"
#include <iostream>
using namespace P4MapKit::NavigationExport;
using ConvertDetail::Adopt;
using ConvertDetail::Matching;
#define CHECK(X) do { if (!(X)) { std::cerr << "Failed at " << __LINE__ << ": " << #X << '\n'; return 1; } } while (false)

static PointLink Link(std::array<float, 6> Pos, unsigned Direction = 0x40)
{
    PointLink L;
    L.Pos = Pos;
    L.Radius = 30;
    L.Height = 50;
    L.Flags = std::uint8_t(Direction);
    return L;
}

// One tile per column at X, its links' polygons after one ground polygon.
static BuiltTile Tile(int X, const std::vector<PointLink>& Links)
{
    BuiltTile T;
    T.Header.X = X;
    T.Header.OffMeshBase = 1;
    Poly Ground;
    Ground.VertCount = 3;
    T.Polys.push_back(Ground);
    for (const PointLink& Each : Links)
    {
        PointLink L = Each;
        L.Polygon = std::uint16_t(T.Polys.size());
        Poly P;
        P.Type = 1;
        P.VertCount = 2;
        P.Area = 63;
        P.Flags = 0x8001;
        T.Polys.push_back(P);
        T.PointLinks.push_back(L);
    }
    return T;
}

static std::pair<std::size_t, std::size_t> Find(const BuiltMesh& M, const PointLink& C, std::size_t Baked = SIZE_MAX,
    std::vector<std::vector<bool>> Taken = {})
{
    std::vector<std::size_t> Counts;
    for (const BuiltTile& T : M.Tiles)
    {
        Counts.push_back(std::min(Baked, T.PointLinks.size()));
        if (Taken.size() < M.Tiles.size())
            Taken.emplace_back(T.PointLinks.size(), false);
    }
    return Matching(M, Counts, Taken, C);
}

int main()
{
    // The game's link: from (100, 10, 100) up to (100, 60, 400), reaching 30 across and 50 up and down.
    const PointLink Game = Link({100, 10, 100, 100, 60, 400});
    BuiltMesh M;
    M.Settings.TileWidth = M.Settings.TileHeight = 1000;
    const std::pair<std::size_t, std::size_t> None{SIZE_MAX, SIZE_MAX};

    // The same link in the bake is the game's.
    M.Tiles = {Tile(0, {Game})};
    CHECK(Find(M, Game) == std::make_pair(std::size_t(0), std::size_t(0)));
    // An end 25 across and 40 up is still within reach; 31 across or 51 up is not.
    M.Tiles = {Tile(0, {Link({115, 50, 120, 100, 60, 400})})};
    CHECK(Find(M, Game).first == 0);
    M.Tiles = {Tile(0, {Link({100, 10, 100, 131, 60, 400})})};
    CHECK(Find(M, Game) == None);
    M.Tiles = {Tile(0, {Link({100, 61, 100, 100, 60, 400})})};
    CHECK(Find(M, Game) == None);
    // The way back, or a link of the other direction, is another link.
    M.Tiles = {Tile(0, {Link({100, 60, 400, 100, 10, 100})})};
    CHECK(Find(M, Game) == None);
    M.Tiles = {Tile(0, {Link({100, 10, 100, 100, 60, 400}, 0x80)})};
    CHECK(Find(M, Game) == None);
    // Of two within reach, the nearer; one taken already is not the game's again.
    M.Tiles = {Tile(0, {Link({110, 10, 100, 100, 60, 400}), Link({101, 10, 100, 100, 60, 400})})};
    CHECK(Find(M, Game) == std::make_pair(std::size_t(0), std::size_t(1)));
    CHECK(Find(M, Game, SIZE_MAX, {{false, true}}) == std::make_pair(std::size_t(0), std::size_t(0)));
    CHECK(Find(M, Game, SIZE_MAX, {{true, true}}) == None);
    // Only the bake's own links count, not those carried over before.
    CHECK(Find(M, Game, 1) == std::make_pair(std::size_t(0), std::size_t(0)));
    CHECK(Find(M, Game, 0) == None);
    // The link is looked for in the tiles of the column its start is in.
    M.Tiles = {Tile(1, {Game})};
    CHECK(Find(M, Game) == None);
    M.Tiles = {Tile(1, {Game}), Tile(0, {Game})};
    CHECK(Find(M, Game) == std::make_pair(std::size_t(1), std::size_t(0)));

    // The bake's link takes the game's area, flags and user id, and keeps its ends.
    M.Tiles = {Tile(0, {Link({101, 12, 99, 100, 58, 401})})};
    PointLink Carried = Game;
    Carried.UserId = 7;
    Poly Source;
    Source.Area = 21;
    Source.Flags = 0x8009;
    BuiltTile& T = M.Tiles[0];
    Adopt(T, T.PointLinks[0], Carried, Source);
    CHECK(T.Polys[1].Area == 21 && T.Polys[1].Flags == 0x8009 && T.Polys[1].Type == 1);
    CHECK(T.PointLinks[0].UserId == 7 && T.PointLinks[0].Pos[0] == 101 && T.PointLinks[0].Pos[5] == 401);
    CHECK(T.Polys[0].Area == 0 && T.PointLinks.size() == 1);

    std::cout << "navigation_link_match_test passed\n";
    return 0;
}
