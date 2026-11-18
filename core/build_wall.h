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
// The level the game's editor saved holds the top and the box where these put them for the wall's NeedColumnNum, and the
// one template column: Cave033_F00's wall (NeedColumnNum 2, ToOffsetZ 37.5) has its top at 117.5 and its box at 97.5.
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
