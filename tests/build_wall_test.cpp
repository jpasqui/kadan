// Host test of core/build_wall.h: the wall Pikmin build in Cave033_F00, as the game's editor saved it, and the
// heights the game's BeginPlay gives other options.
#include "core/build_wall.h"
#include <cmath>
#include <iostream>

using namespace P4MapKit::BuildWall;

static int Failures = 0;
#define CHECK(X)                                                         \
    do                                                                   \
    {                                                                    \
        if (!(X))                                                        \
        {                                                                \
            std::cerr << "Failed at " << __LINE__ << ": " << #X << '\n'; \
            ++Failures;                                                  \
        }                                                                \
    }                                                                    \
    while (false)

static bool Near(float A, float B)
{
    return std::fabs(A - B) < 0.01f;
}

int main()
{
    // Cave033_F00's GWallFlexibleCave_2: two columns; the level holds its top at 117.5 and NavBoxTo at 97.5.
    {
        const Layout Wall = Lay(2, 37.5f);
        CHECK(Wall.Columns == 2);
        CHECK(Wall.ColumnHeights.size() == 2 && Near(Wall.ColumnHeights[0], 0) && Near(Wall.ColumnHeights[1], 40));
        CHECK(Near(Wall.TopHeight, 117.5f));
        CHECK(Near(Wall.NavBoxHeight, 97.5f));
        CHECK(Near(Wall.ClimbScaleZ, 3));
        CHECK(Wall.PieceTotal == 16);
    }
    // A higher wall: every column 40 over the one below, the top over the last.
    {
        const Layout Wall = Lay(5, 37.5f);
        CHECK(Wall.Columns == 5 && Near(Wall.ColumnHeights.back(), 160));
        CHECK(Near(Wall.TopHeight, 237.5f));
        CHECK(Near(Wall.ClimbScaleZ, 6));
        CHECK(Wall.PieceTotal == 40);
    }
    // Panels of several pieces: the game's total counts the first panel's piece once.
    CHECK(Lay(2, 0, 3).PieceTotal == 46);
    // No column: the template is hidden and nothing takes its place; the top sits at ToOffsetZ.
    {
        const Layout Wall = Lay(0, 37.5f);
        CHECK(Wall.Columns == 0 && Wall.ColumnHeights.empty());
        CHECK(Near(Wall.TopHeight, 37.5f));
    }
    // The two links: Area001's wall of three columns goes down from 170 behind it to 50 before it, and up the other way.
    {
        const Link Down = ClimbLink(true, 3, false), Up = ClimbLink(false, 3, false);
        CHECK(Near(Down.FromY, 80) && Near(Down.FromZ, 170) && Near(Down.ToY, -80) && Near(Down.ToZ, 50) && Down.LowCost);
        CHECK(Near(Up.FromY, -80) && Near(Up.FromZ, 50) && Near(Up.ToY, 80) && Near(Up.ToZ, 170) && !Up.LowCost);
        CHECK(!ClimbLink(true, 3, true).LowCost);
        CHECK(Near(ClimbLink(false, 0, false).ToZ, 50));
    }
    CHECK(Lay(-3, 10).Columns == 0);
    CHECK(Lay(MostColumns + 10, 0).Columns == MostColumns);
    if (Failures)
        return 1;
    std::cout << "build_wall_test passed\n";
    return 0;
}
