#pragma once
// Native OnConstruction / UpdateNavLink rules for Pikmin 4 placeables whose editor-time construction positions
// navigation boxes, collision meshes, zipline spline meshes, or CarrotNavLinkProxy point links.
//
// Every constant, direction, snap flag, and NavArea path below was read from Pikmin 4 1.1.1 (main NSO):
//   - BridgeFlexibleAIComponent::UpdateNavLink (0x01804920): NavBoxTo relative Y + 120 when bEnableAdjustNavLinkPos
//   - SlopeBothAIComponent::UpdateNavLink (0x0184bd70): (0,0,0) -> (0, NavLinkOffset.Y, NavLinkOffset.Z), NavArea_Work
//   - ABranchActor::UpdateNavLink (0x00cfedb0): (0,0,0) -> BranchAIParameter.NavLinkRightOffset, NavArea_WorkPikminOnly
//   - ACirculatorActor::UpdateNavLink (0x00cff9a0): (0,0,0) -> NavLink[0].Right (or zero), NavArea_Work
//   - AFenceFallActor::UpdateNavLink (0x00d00780): copies Left, Right, Direction, bUseSnapHeight, NavArea_AvatarAndWorkPikmin
//   - AHandleBoardActor (0x00d02a00), APullNekkoActor (0x00d0a7d0), AYBoxActor (0x00d22300): copies Left/Right, NavArea_Off
//   - AWaterBoxNavActor::UpdateNavLink (0x00d21a00): (0,0,0) -> RightOffset, NavArea_Happy or NavArea_Default
//   - AConveyorNavActor::UpdateNavLink (0x00cffea0): NavLinkProxyA/B from NavLinkA/B (or zero), NavArea_DefaultLowCost
//   - AMoveFloorActor::UpdateNavLink (0x00d06cd0): when !bCanMove, copies Left/Right if present, NavArea_DefaultLowCost
//   - AStringActor::UpdateNavLink (0x00d0cfd0): NavBoxTo.Z = -FallHeight; (0,75,-FallHeight) <-> (0,-75,0), BothWays,
//     NavArea_AvatarAndWorkPikmin
//   - AOoAshibaKinokoActor::OnConstruction -> UOoAshibaKinokoAIComponent (0x01472d20): non-capsule NavBox/Col_AF_Head ->
//     (0,0,GrowHeight+CollisionOffset)
//   - AXBoxActor::OnConstruction (0x00d21dd0): first StaticMeshComponent tagged NavCollision -> Spline world location at key 1.0
//   - AZiplineActor::UpdateNavLink (0x00d22980) & spline mesh helper (0x00d22f60): (0,0,0) -> LastPoint + (0,0,SplineRelZ+30),
//     NavArea_AvatarAndWorkPikmin; spline mesh endpoints offset by SplineRelZ
#include <cmath>
#include <cstdint>

namespace P4MapKit
{
namespace PlaceablePreview
{

struct Vec3
{
    float X = 0.f, Y = 0.f, Z = 0.f;
};

enum class Direction : std::uint8_t
{
    BothWays = 0,
    LeftToRight = 1,
    RightToLeft = 2,
};

enum class NavArea : std::uint8_t
{
    Default = 0,
    DefaultLowCost,
    Off,
    Work,
    WorkPikminOnly,
    AvatarAndWorkPikmin,
    Happy,
};

struct ProxyLinkSpec
{
    Vec3 Left{};
    Vec3 Right{};
    Direction Dir = Direction::LeftToRight;
    bool UseSnapHeight = true;
    NavArea Area = NavArea::Default;
};

constexpr float BridgeNavLinkAdjustY = 120.f; // 1.1.1, 0x07f1c620
constexpr float StringLinkHalfY = 75.f;       // 1.1.1, 0x07f17788 / 0x07f17cb0
constexpr float ZiplineLinkOffsetZ = 30.f;    // 1.1.1, 0x00d22ab4

inline bool NavAreaIsEngine(NavArea Area)
{
    return Area == NavArea::Default;
}

inline const char* NavAreaClassName(NavArea Area)
{
    switch (Area)
    {
        case NavArea::Default:
            return "NavArea_Default";
        case NavArea::DefaultLowCost:
            return "NavArea_DefaultLowCost";
        case NavArea::Off:
            return "NavArea_Off";
        case NavArea::Work:
            return "NavArea_Work";
        case NavArea::WorkPikminOnly:
            return "NavArea_WorkPikminOnly";
        case NavArea::AvatarAndWorkPikmin:
            return "NavArea_AvatarAndWorkPikmin";
        case NavArea::Happy:
            return "NavArea_Happy";
    }
    return "NavArea_Default";
}

inline ProxyLinkSpec BridgeFlexibleLink(
    const Vec3& NavLinkLeft, const Vec3& NavLinkRight, bool AdjustPos, const Vec3& NavBoxToRelLoc)
{
    const Vec3 Right = AdjustPos
        ? Vec3{NavBoxToRelLoc.X, NavBoxToRelLoc.Y + BridgeNavLinkAdjustY, NavBoxToRelLoc.Z}
        : NavLinkRight;
    return {NavLinkLeft, Right, Direction::LeftToRight, true, NavArea::Off};
}

inline ProxyLinkSpec SlopeBothLink(const Vec3& NavLinkOffset)
{
    return {{0.f, 0.f, 0.f}, {0.f, NavLinkOffset.Y, NavLinkOffset.Z}, Direction::LeftToRight, true, NavArea::Work};
}

inline ProxyLinkSpec BranchLink(const Vec3& NavLinkRightOffset)
{
    return {{0.f, 0.f, 0.f}, NavLinkRightOffset, Direction::LeftToRight, true, NavArea::WorkPikminOnly};
}

inline ProxyLinkSpec CirculatorLink(bool HasLink, const Vec3& FirstRight)
{
    return {{0.f, 0.f, 0.f}, HasLink ? FirstRight : Vec3{}, Direction::LeftToRight, true, NavArea::Work};
}

inline ProxyLinkSpec FenceFallLink(const Vec3& Left, const Vec3& Right, Direction Dir, bool UseSnapHeight)
{
    return {Left, Right, Dir, UseSnapHeight, NavArea::AvatarAndWorkPikmin};
}

inline ProxyLinkSpec CopiedOffLink(const Vec3& Left, const Vec3& Right)
{
    return {Left, Right, Direction::LeftToRight, true, NavArea::Off};
}

inline ProxyLinkSpec WaterBoxNavLink(const Vec3& RightOffset, bool UseHappyOnly)
{
    return {{0.f, 0.f, 0.f}, RightOffset, Direction::LeftToRight, true,
        UseHappyOnly ? NavArea::Happy : NavArea::Default};
}

inline ProxyLinkSpec ConveyorNavLink(bool HasLink, const Vec3& Left, const Vec3& Right)
{
    return {HasLink ? Left : Vec3{}, HasLink ? Right : Vec3{}, Direction::LeftToRight, true, NavArea::DefaultLowCost};
}

inline ProxyLinkSpec MoveFloorLink(
    bool HasLink, const Vec3& Left, const Vec3& Right, const Vec3& ExistingLeft, const Vec3& ExistingRight)
{
    return {HasLink ? Left : ExistingLeft, HasLink ? Right : ExistingRight, Direction::LeftToRight, true,
        NavArea::DefaultLowCost};
}

inline Vec3 StringNavBoxLocation(const Vec3& OwnRelLoc, float FallHeight)
{
    return {OwnRelLoc.X, OwnRelLoc.Y, -FallHeight};
}

inline ProxyLinkSpec StringLink(float FallHeight)
{
    return {{0.f, StringLinkHalfY, -FallHeight}, {0.f, -StringLinkHalfY, 0.f}, Direction::BothWays, true,
        NavArea::AvatarAndWorkPikmin};
}

inline Vec3 OoAshibaKinokoHeadLocation(float GrowHeight, float CollisionOffset)
{
    return {0.f, 0.f, GrowHeight + CollisionOffset};
}

inline ProxyLinkSpec ZiplineLink(const Vec3& LastPointLocal, float SplineRelZ)
{
    return {{0.f, 0.f, 0.f}, {LastPointLocal.X, LastPointLocal.Y, LastPointLocal.Z + SplineRelZ + ZiplineLinkOffsetZ},
        Direction::LeftToRight, true, NavArea::AvatarAndWorkPikmin};
}

inline Vec3 ZiplineSegmentPoint(const Vec3& PointLocal, float SplineRelZ)
{
    return {PointLocal.X, PointLocal.Y, PointLocal.Z + SplineRelZ};
}

inline bool Near(const Vec3& A, const Vec3& B, float Tolerance = 1e-4f)
{
    return std::fabs(A.X - B.X) <= Tolerance && std::fabs(A.Y - B.Y) <= Tolerance && std::fabs(A.Z - B.Z) <= Tolerance;
}

} // namespace PlaceablePreview
} // namespace P4MapKit
