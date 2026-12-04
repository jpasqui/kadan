// Reading a navigation payload back (core/navigation_stock.h).
#include "core/navigation_stock.h"
#include <iostream>
using namespace P4MapKit::NavigationExport;
#define CHECK(X) do { if (!(X)) { std::cerr << "Failed at " << __LINE__ << ": " << #X << '\n'; return 1; } } while (false)

int main()
{
    // One tile of one ground triangle and many point links, which ends soon after them: the links take 40 bytes
    // each (36, and a height), so a payload that leaves less than 44 bytes a link still reads.
    MapSettings Settings;
    Settings.TileWidth = Settings.TileHeight = 1000;
    Settings.MaxTiles = 1;
    Settings.MaxPolys = 64;
    BuiltTile Tile;
    Tile.Reference = 1;
    Tile.Header.OffMeshBase = 1;
    Tile.Header.MaxLinkCount = 3;
    Tile.Verts = {{{0, 0, 0}}, {{100, 0, 0}}, {{0, 0, 100}}};
    Poly Ground;
    Ground.VertCount = 3;
    Ground.Verts = {{0, 1, 2}};
    Ground.Area = 63;
    Ground.Flags = 1;
    Tile.Polys.push_back(Ground);
    DetailMesh Detail;
    Detail.TriCount = 1;
    Tile.DetailMeshes.push_back(Detail);
    Tile.DetailTris.push_back({{0, 1, 2, 0}});
    Tile.PolyClusters.push_back(0xffff);
    const int Links = 20;
    for (int I = 0; I < Links; ++I)
    {
        Poly Link;
        Link.VertCount = 2;
        Link.Verts = {{0, 1}};
        Link.Type = 1;
        Link.Area = 63;
        Link.Flags = 0x8001;
        Tile.Polys.push_back(Link);
        PointLink Point;
        Point.Pos = {{0, 0, 0, 100, 0, 0}};
        Point.Radius = 30;
        Point.Height = 50;
        Point.Polygon = std::uint16_t(1 + I);
        Tile.PointLinks.push_back(Point);
    }
    std::vector<std::uint8_t> Bytes, Again;
    std::string Error;
    CHECK(EncodePayload(Settings, {Tile}, Bytes, Error));
    BuiltMesh Read;
    CHECK(DecodePayload(Bytes, Read, Error));
    CHECK(Read.Tiles.size() == 1 && Read.Tiles[0].PointLinks.size() == std::size_t(Links));
    CHECK(Read.Tiles[0].PointLinks.back().Height == 50 && Read.Tiles[0].PointLinks.back().Polygon == Links);
    CHECK(EncodePayload(Read.Settings, Read.Tiles, Again, Error) && Again == Bytes);
    // One byte short is still refused.
    Bytes.pop_back();
    CHECK(!DecodePayload(Bytes, Read, Error));
    std::cout << "navigation stock ok\n";
    return 0;
}
