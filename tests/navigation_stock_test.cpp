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
    std::vector<std::uint8_t> Oversize = Bytes;
    Bytes.pop_back();
    CHECK(!DecodePayload(Bytes, Read, Error));

    // A navmesh whose NavMeshBoundsVolume produces MaxTiles > 65536 gets an actionable message.
    const std::uint32_t TooMany = 83232;
    for (unsigned I = 0; I < 4; ++I)
        Oversize[36 + I] = std::uint8_t(TooMany >> (I * 8));
    const std::vector<std::string> Names = {"None", "SupportedAreas", "ArrayProperty", "StructProperty",
        "SupportedAreaData", "AreaClassName", "NameProperty", "AreaID", "IntProperty",
        "NavArea_Default", "NavArea_Null"};
    std::vector<std::uint8_t> Body;
    const auto PushU32 = [&](std::uint32_t V) { for (unsigned I = 0; I < 4; ++I) Body.push_back(std::uint8_t(V >> (I * 8))); };
    const auto PushName = [&](std::uint32_t Idx) { PushU32(Idx); PushU32(0); };
    // Build Inner SupportedAreaData rows (2 rows: Default=63, Null=0)
    std::vector<std::uint8_t> Rows;
    const auto AddRow = [&](std::uint32_t AreaNameIdx, std::uint32_t AreaId) {
        auto Append = [&](std::uint32_t V) { for (unsigned I = 0; I < 4; ++I) Rows.push_back(std::uint8_t(V >> (I * 8))); };
        auto AppendName = [&](std::uint32_t Idx) { Append(Idx); Append(0); };
        AppendName(5); AppendName(6); Append(8); Append(0); Rows.push_back(0); AppendName(AreaNameIdx);
        AppendName(7); AppendName(8); Append(4); Append(0); Rows.push_back(0); Append(AreaId);
        AppendName(0);
    };
    AddRow(9, 63);
    AddRow(10, 0);
    // Build ArrayProperty payload: Count(4) + Inner StructProperty envelope + Rows
    std::vector<std::uint8_t> ArrPayload;
    const auto ArrU32 = [&](std::uint32_t V) { for (unsigned I = 0; I < 4; ++I) ArrPayload.push_back(std::uint8_t(V >> (I * 8))); };
    const auto ArrName = [&](std::uint32_t Idx) { ArrU32(Idx); ArrU32(0); };
    ArrU32(2);
    ArrName(1); ArrName(3); ArrU32(std::uint32_t(Rows.size())); ArrU32(0); ArrName(4);
    for (int I = 0; I < 17; ++I) ArrPayload.push_back(0); // 16-byte struct guid + 1-byte has-guid
    ArrPayload.insert(ArrPayload.end(), Rows.begin(), Rows.end());
    // Outer SupportedAreas ArrayProperty envelope + None + Oversize tail
    PushName(1); PushName(2); PushU32(std::uint32_t(ArrPayload.size())); PushU32(0); PushName(3); Body.push_back(0);
    Body.insert(Body.end(), ArrPayload.begin(), ArrPayload.end());
    PushName(0);
    Body.insert(Body.end(), Oversize.begin(), Oversize.end());
    StockActor Actor; Problem Prob;
    CHECK(!ReadStockActor(Body, Names, 0, Body.size(), "RecastNavMesh-Pikmin", "/Script/Carrot4.RecastNavMeshPikmin", Actor, Prob));
    CHECK(Prob.Code == "navigation-export-parameters");
    CHECK(Prob.Message.find("NavMeshBoundsVolume") != std::string::npos);
    CHECK(Prob.Message.find("83232") != std::string::npos);
    std::cout << "navigation stock ok\n";
    return 0;
}
