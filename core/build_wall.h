#pragma once
// How the game builds a wall Pikmin make from fragments (GWallFlexible, GWallFlexibleCave: BuildWallFlexibleAIComponent)
// from its height option, NeedColumnNum.
//
// The game builds the wall when the wall's AI component begins play (UBuildObjectAIComponent's BeginPlay, 0x0180ca00,
// in the 1.1.1 analysis program, which calls the wall's InitializeBuildPieces, 0x018118e0). The wall's Blueprint holds
// one column (the child actor tagged WallColumn, BP_Wall_Column01: a row of 8 pieces, GetColumnPieceCount 0x0181cd40)
// as a template. Its numbers, along the wall actor's up vector:
//
//  - CreateBuildColumnRecords (0x01813890) spawns NeedColumnNum columns of the template's class from the template's
//    child actor template, column i at the template column's place plus 40 * i, with its rotation, hung on the component
//    tagged ParentSphere; then hides the template column. NeedColumnNum 0 leaves no column.
//  - 0x01812b30 puts the top (the child actor tagged WallTo) at its own X and Y and ToOffsetZ, plus 40 * NeedColumnNum,
//    and the box tagged NavBoxTo 20 below the top.
//  - 0x018119e0 scales the collision tagged ClimbMesh to NeedColumnNum + 1 along Z.
//  - CreateBuildPieceRecords (0x018132a0) makes PieceTotalNum NeedColumnNum * 8 * PiecePerPanel + 1 - PiecePerPanel,
//    and 0x018040a0 shows the first PiecePutNum / PiecePerPanel pieces (rounded up) and hides the others: in play an
//    unbuilt wall has none, and Pikmin add them. The editor draws the wall built.
//
// A placed wall's NeedColumnNum is in its placement row: the wall's static serializer (0x018101e0) reads the fields of
// UBuildObjectAIComponent's (0x018087a0), then NeedColumnNum, then bDisableNavLink as four bytes, with no version
// gate. placement_layouts.json has them as BuildWallFlexibleAIComponent's part of AI.Static; the game's own row of
// Area001's wall reads and writes back exactly with it (tools/placement_census.cpp, 2026-11-29). ToOffsetZ is not in
// the row: a wall has its class's. Seen in the game (1.1.1, 2026-11-29): a wall placed with NeedColumnNum 3 had
// NeedColumnNum 3 and 24 pieces to build, its top at 157.5, its box at 137.5, columns at 50, 90 and 130 and its
// climbing collision scaled to 4, as the editor draws it. Before the layout it had the class's 5 columns, 40 pieces.
//
// The level the game's editor saved holds the top and the box where these put them for the wall's NeedColumnNum, and the
// one template column: Cave033_F00's wall (NeedColumnNum 2, ToOffsetZ 37.5) has its top at 117.5 and its box at 97.5.
//
// The two links Pikmin climb and come down by are the wall's two child actors of CarrotNavLinkProxy
// (BP_NavLinkProxyForObjTest). 0x01810da0, which InitializeBuildPieces ends with and which also has a branch for an
// editor's world, sets the first point link of each, in the proxy's own space (the wall's, Y through the wall):
//
//  - the one whose component is tagged UpperNavLink goes down: from (0, 80, 50 + 40 * NeedColumnNum) to (0, -80, 50),
//    of NavArea_DefaultLowCost, or of NavArea_Branch when bDisableNavLink is set;
//  - the other goes up: from (0, -80, 50) to (0, 80, 50 + 40 * NeedColumnNum), of NavArea_Branch;
//  - both left to right only, with the snap height in use. Their radius (30), snap height (50) and fall (1000) are
//    the class's.
//
// The game's navigation is static, so a link is in a map's baked meshes or nowhere. Area001's wall (three columns, at
// 180, 3164, 90) has both in all of the map's meshes: down from (180, 3244, 260) to (180, 3084, 83) of
// NavArea_DefaultLowCost, up from (180, 3084, 140) to (180, 3244, 243) of NavArea_Branch. The first end is where the
// function puts it, and the second lies on the ground below (the link's fall). Cave033_F00's has both of
// NavArea_Branch. Read from the game's cooked maps, 2026-11-30.
#include <vector>

namespace P4MapKit
{
namespace BuildWall
{

constexpr float ColumnHeight = 40.f;
constexpr float NavBoxBelowTop = 20.f;
constexpr int PiecesPerColumn = 8;
// More columns than any wall of the game has; a larger option draws this many.
constexpr int MostColumns = 64;

// A climbing link's two ends in the wall's space, and whether it is the cheap way down.
struct Link
{
    float FromY = 0, FromZ = 0, ToY = 0, ToZ = 0;
    bool LowCost = false;
};

constexpr float LinkReach = 80.f;
constexpr float LinkFootHeight = 50.f;

inline Link ClimbLink(bool Upper, int NeedColumnNum, bool DisableNavLink)
{
    const float High = LinkFootHeight + ColumnHeight * float(NeedColumnNum);
    Link Out;
    Out.FromY = Upper ? LinkReach : -LinkReach;
    Out.FromZ = Upper ? High : LinkFootHeight;
    Out.ToY = Upper ? -LinkReach : LinkReach;
    Out.ToZ = Upper ? LinkFootHeight : High;
    Out.LowCost = Upper && !DisableNavLink;
    return Out;
}

struct Layout
{
    int Columns = 0;
    // Each column's height over the template column's place, the template's own place first.
    std::vector<float> ColumnHeights;
    // Over ToOffsetZ: the top's height. Below the top: the navigation box.
    float TopHeight = 0, NavBoxHeight = 0;
    float ClimbScaleZ = 1;
    int PieceTotal = 0;
};

inline Layout Lay(int NeedColumnNum, float ToOffsetZ, int PiecePerPanel = 1)
{
    Layout Out;
    const int Columns = NeedColumnNum < 0 ? 0 : NeedColumnNum > MostColumns ? MostColumns : NeedColumnNum;
    Out.Columns = Columns;
    for (int Index = 0; Index < Columns; ++Index)
        Out.ColumnHeights.push_back(ColumnHeight * float(Index));
    Out.TopHeight = ToOffsetZ + ColumnHeight * float(NeedColumnNum);
    Out.NavBoxHeight = Out.TopHeight - NavBoxBelowTop;
    Out.ClimbScaleZ = float(NeedColumnNum) + 1.f;
    const int Panel = PiecePerPanel < 1 ? 1 : PiecePerPanel;
    Out.PieceTotal = (1 - Panel) + NeedColumnNum * PiecesPerColumn * Panel;
    return Out;
}

} // namespace BuildWall
} // namespace P4MapKit
