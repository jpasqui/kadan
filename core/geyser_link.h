#pragma once
// The link a geyser (GGeyser_C, with a GeyserAIComponent) gives the navigation.
//
// A geyser has two links. The first link of its NavLink component (UNavLinkComponent, in the component's space) runs
// from the geyser to where it lands; the game reads those points into the geyser's placement row
// (core/placement_params.h). The other is the first point link of the child actor NavLinkProxy
// (BP_NavLinkProxyForObjTest, a CarrotNavLinkProxy, in the proxy actor's space). Its class has (0, 0, 0) to (0, 50, 0).
// Each of the 38 geysers in the game's levels has it from (0, 0, 0) to the NavLink's landing instead (read from the
// cooked maps; the game version wasn't recorded). The navigation is static, so the link is in the baked meshes or
// nowhere. A new geyser has the class's link, and so does one Kadan imported (Cave011_F00) and one in a world Unreal
// duplicates, which makes child actors again from their templates.
//
// The editor's preview puts the proxy's link where the game's levels have it: from the proxy's origin to the landing,
// carried from the NavLink's space to the proxy's. In the game's levels the two spaces are the geyser's, so the landing
// keeps its numbers. The link's other values (direction, area, snap) stay as the proxy has them.
#include <cmath>

namespace P4MapKit
{
namespace Geyser
{

struct Vec
{
    float X = 0, Y = 0, Z = 0;
};

// A unit quaternion, as FQuat.
struct Quat
{
    float X = 0, Y = 0, Z = 0, W = 1;
};

// A place in the world, as FTransform: a point is scaled, then turned, then moved.
struct Frame
{
    Vec Translation;
    Quat Rotation;
    Vec Scale{1, 1, 1};
};

struct Link
{
    Vec Left, Right;
};

inline Vec Cross(const Vec& A, const Vec& B)
{
    return {A.Y * B.Z - A.Z * B.Y, A.Z * B.X - A.X * B.Z, A.X * B.Y - A.Y * B.X};
}

// FQuat::RotateVector: V + 2W(Q x V) + 2 Q x (Q x V).
inline Vec Rotate(const Quat& Q, const Vec& V)
{
    const Vec Axis{Q.X, Q.Y, Q.Z};
    const Vec T = Cross(Axis, V);
    const Vec T2{2 * T.X, 2 * T.Y, 2 * T.Z};
    const Vec U = Cross(Axis, T2);
    return {V.X + Q.W * T2.X + U.X, V.Y + Q.W * T2.Y + U.Y, V.Z + Q.W * T2.Z + U.Z};
}

inline Vec ToWorld(const Frame& F, const Vec& V)
{
    const Vec R = Rotate(F.Rotation, {V.X * F.Scale.X, V.Y * F.Scale.Y, V.Z * F.Scale.Z});
    return {R.X + F.Translation.X, R.Y + F.Translation.Y, R.Z + F.Translation.Z};
}

// FTransform::InverseTransformPosition: a scale of zero along an axis leaves that axis at zero, as
// GetSafeScaleReciprocal does.
inline Vec FromWorld(const Frame& F, const Vec& V)
{
    const Quat Back{-F.Rotation.X, -F.Rotation.Y, -F.Rotation.Z, F.Rotation.W};
    const Vec R = Rotate(Back, {V.X - F.Translation.X, V.Y - F.Translation.Y, V.Z - F.Translation.Z});
    const auto Divide = [](float A, float S) { return std::fabs(S) <= 1e-8f ? 0.f : A / S; };
    return {Divide(R.X, F.Scale.X), Divide(R.Y, F.Scale.Y), Divide(R.Z, F.Scale.Z)};
}

// The proxy's first link for a landing at Landing in the NavLink's space.
inline Link ProxyLink(const Frame& NavLink, const Vec& Landing, const Frame& Proxy)
{
    return {{0, 0, 0}, FromWorld(Proxy, ToWorld(NavLink, Landing))};
}

inline bool Near(const Vec& A, const Vec& B, float Tolerance)
{
    return std::fabs(A.X - B.X) <= Tolerance && std::fabs(A.Y - B.Y) <= Tolerance && std::fabs(A.Z - B.Z) <= Tolerance;
}

} // namespace Geyser
} // namespace P4MapKit
