#include "core/placeable_preview.h"

#include <cstring>
#include <iostream>

namespace
{
namespace PP = P4MapKit::PlaceablePreview;

int Failed = 0;

void Check(bool Ok, const char* What)
{
    if (Ok)
        return;
    std::cerr << "FAIL: " << What << "\n";
    ++Failed;
}

void CheckLink(const PP::ProxyLinkSpec& Got, const PP::Vec3& Left, const PP::Vec3& Right, PP::Direction Dir,
    bool Snap, PP::NavArea Area, const char* What)
{
    Check(PP::Near(Got.Left, Left) && PP::Near(Got.Right, Right) && Got.Dir == Dir && Got.UseSnapHeight == Snap &&
            Got.Area == Area,
        What);
}
} // namespace

int main()
{
    Check(PP::NavAreaIsEngine(PP::NavArea::Default) &&
            std::strcmp(PP::NavAreaClassName(PP::NavArea::Default), "NavArea_Default") == 0,
        "NavArea::Default");
    Check(!PP::NavAreaIsEngine(PP::NavArea::DefaultLowCost) &&
            std::strcmp(PP::NavAreaClassName(PP::NavArea::DefaultLowCost), "NavArea_DefaultLowCost") == 0,
        "NavArea::DefaultLowCost");
    Check(!PP::NavAreaIsEngine(PP::NavArea::Off) && std::strcmp(PP::NavAreaClassName(PP::NavArea::Off), "NavArea_Off") == 0,
        "NavArea::Off");
    Check(!PP::NavAreaIsEngine(PP::NavArea::Work) &&
            std::strcmp(PP::NavAreaClassName(PP::NavArea::Work), "NavArea_Work") == 0,
        "NavArea::Work");
    Check(!PP::NavAreaIsEngine(PP::NavArea::WorkPikminOnly) &&
            std::strcmp(PP::NavAreaClassName(PP::NavArea::WorkPikminOnly), "NavArea_WorkPikminOnly") == 0,
        "NavArea::WorkPikminOnly");
    Check(!PP::NavAreaIsEngine(PP::NavArea::AvatarAndWorkPikmin) &&
            std::strcmp(PP::NavAreaClassName(PP::NavArea::AvatarAndWorkPikmin), "NavArea_AvatarAndWorkPikmin") == 0,
        "NavArea::AvatarAndWorkPikmin");
    Check(!PP::NavAreaIsEngine(PP::NavArea::Happy) &&
            std::strcmp(PP::NavAreaClassName(PP::NavArea::Happy), "NavArea_Happy") == 0,
        "NavArea::Happy");

    CheckLink(PP::BridgeFlexibleLink({1.f, 2.f, 3.f}, {4.f, 5.f, 6.f}, false, {10.f, 200.f, 30.f}), {1.f, 2.f, 3.f},
        {4.f, 5.f, 6.f}, PP::Direction::LeftToRight, true, PP::NavArea::Off, "BridgeFlexible unadjusted");
    CheckLink(PP::BridgeFlexibleLink({1.f, 2.f, 3.f}, {4.f, 5.f, 6.f}, true, {10.f, 200.f, 30.f}), {1.f, 2.f, 3.f},
        {10.f, 320.f, 30.f}, PP::Direction::LeftToRight, true, PP::NavArea::Off, "BridgeFlexible adjusted +120 Y");

    CheckLink(PP::SlopeBothLink({99.f, 180.f, 60.f}), {0.f, 0.f, 0.f}, {0.f, 180.f, 60.f}, PP::Direction::LeftToRight,
        true, PP::NavArea::Work, "SlopeBoth zeros X");

    CheckLink(PP::BranchLink({12.f, 240.f, 80.f}), {0.f, 0.f, 0.f}, {12.f, 240.f, 80.f}, PP::Direction::LeftToRight,
        true, PP::NavArea::WorkPikminOnly, "BranchLink");

    CheckLink(PP::CirculatorLink(true, {5.f, 300.f, 40.f}), {0.f, 0.f, 0.f}, {5.f, 300.f, 40.f},
        PP::Direction::LeftToRight, true, PP::NavArea::Work, "Circulator with link");
    CheckLink(PP::CirculatorLink(false, {5.f, 300.f, 40.f}), {0.f, 0.f, 0.f}, {0.f, 0.f, 0.f},
        PP::Direction::LeftToRight, true, PP::NavArea::Work, "Circulator without link");

    CheckLink(PP::FenceFallLink({1.f, 2.f, 3.f}, {4.f, 5.f, 6.f}, PP::Direction::BothWays, false), {1.f, 2.f, 3.f},
        {4.f, 5.f, 6.f}, PP::Direction::BothWays, false, PP::NavArea::AvatarAndWorkPikmin,
        "FenceFall preserves direction and snap");

    CheckLink(PP::CopiedOffLink({-50.f, 0.f, 10.f}, {50.f, 0.f, 10.f}), {-50.f, 0.f, 10.f}, {50.f, 0.f, 10.f},
        PP::Direction::LeftToRight, true, PP::NavArea::Off, "HandleBoard/PullNekko/YBox");

    CheckLink(PP::WaterBoxNavLink({0.f, 120.f, -20.f}, false), {0.f, 0.f, 0.f}, {0.f, 120.f, -20.f},
        PP::Direction::LeftToRight, true, PP::NavArea::Default, "WaterBoxNav default");
    CheckLink(PP::WaterBoxNavLink({0.f, 120.f, -20.f}, true), {0.f, 0.f, 0.f}, {0.f, 120.f, -20.f},
        PP::Direction::LeftToRight, true, PP::NavArea::Happy, "WaterBoxNav happy only");

    CheckLink(PP::ConveyorNavLink(true, {1.f, 2.f, 3.f}, {4.f, 5.f, 6.f}), {1.f, 2.f, 3.f}, {4.f, 5.f, 6.f},
        PP::Direction::LeftToRight, true, PP::NavArea::DefaultLowCost, "ConveyorNav with link");
    CheckLink(PP::ConveyorNavLink(false, {1.f, 2.f, 3.f}, {4.f, 5.f, 6.f}), {0.f, 0.f, 0.f}, {0.f, 0.f, 0.f},
        PP::Direction::LeftToRight, true, PP::NavArea::DefaultLowCost, "ConveyorNav missing link zeroes");

    CheckLink(PP::MoveFloorLink(true, {1.f, 2.f, 3.f}, {4.f, 5.f, 6.f}, {7.f, 8.f, 9.f}, {10.f, 11.f, 12.f}),
        {1.f, 2.f, 3.f}, {4.f, 5.f, 6.f}, PP::Direction::LeftToRight, true, PP::NavArea::DefaultLowCost,
        "MoveFloor copies when link present");
    CheckLink(PP::MoveFloorLink(false, {1.f, 2.f, 3.f}, {4.f, 5.f, 6.f}, {7.f, 8.f, 9.f}, {10.f, 11.f, 12.f}),
        {7.f, 8.f, 9.f}, {10.f, 11.f, 12.f}, PP::Direction::LeftToRight, true, PP::NavArea::DefaultLowCost,
        "MoveFloor keeps existing when no link");

    Check(PP::Near(PP::StringNavBoxLocation({12.f, -34.f, 50.f}, 240.f), {12.f, -34.f, -240.f}),
        "String NavBoxTo preserves XY and sets -FallHeight");
    CheckLink(PP::StringLink(240.f), {0.f, 75.f, -240.f}, {0.f, -75.f, 0.f}, PP::Direction::BothWays, true,
        PP::NavArea::AvatarAndWorkPikmin, "StringLink");

    Check(PP::Near(PP::OoAshibaKinokoHeadLocation(200.f, -15.f), {0.f, 0.f, 185.f}), "OoAshibaKinoko head Z");

    CheckLink(PP::ZiplineLink({400.f, -20.f, 100.f}, 15.f), {0.f, 0.f, 0.f}, {400.f, -20.f, 145.f},
        PP::Direction::LeftToRight, true, PP::NavArea::AvatarAndWorkPikmin, "ZiplineLink +RelZ +30");
    Check(PP::Near(PP::ZiplineSegmentPoint({10.f, 20.f, 30.f}, 15.f), {10.f, 20.f, 45.f}), "ZiplineSegmentPoint +RelZ");

    if (Failed)
        return 1;
    std::cout << "placeable_preview_test passed\n";
    return 0;
}
