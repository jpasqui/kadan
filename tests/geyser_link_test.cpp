// Host test of core/geyser_link.h: the link a geyser's proxy gets from its NavLink's landing.
#include "core/geyser_link.h"
#include <cmath>
#include <iostream>

using namespace P4MapKit::Geyser;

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

// A turn about Z by Degrees, as FRotator(0, Degrees, 0).Quaternion().
static Quat Yaw(float Degrees)
{
    const float Half = Degrees * 3.14159265f / 360.f;
    return {0, 0, std::sin(Half), std::cos(Half)};
}

int main()
{
    const Vec Landing{0, 1250, 600};
    // As in the game's levels: the NavLink and the proxy both in the geyser's space, wherever the geyser is.
    {
        Frame Geyser;
        Geyser.Translation = {-3200, 4100, 75};
        Geyser.Rotation = Yaw(-135);
        const Link Saved = ProxyLink(Geyser, Landing, Geyser);
        CHECK(Near(Saved.Left, {0, 0, 0}, 0.001f));
        CHECK(Near(Saved.Right, Landing, 0.01f));
    }
    // FQuat::RotateVector: a quarter turn about Z takes X to Y.
    CHECK(Near(Rotate(Yaw(90), {1, 0, 0}), {0, 1, 0}, 0.0001f));
    CHECK(Near(Rotate(Yaw(180), {1, 2, 3}), {-1, -2, 3}, 0.0001f));
    // Out to the world and back is the same point, with a scale too.
    {
        Frame F;
        F.Translation = {10, -20, 30};
        F.Rotation = Yaw(37);
        F.Scale = {2, 0.5f, 3};
        const Vec Point{4, 5, -6};
        CHECK(Near(FromWorld(F, ToWorld(F, Point)), Point, 0.001f));
        // Scale first, then the turn, then the move.
        F.Rotation = Yaw(90);
        F.Scale = {2, 1, 1};
        CHECK(Near(ToWorld(F, {1, 0, 0}), {10, -18, 30}, 0.001f));
    }
    // A proxy moved from the NavLink's place: the link still ends at the same landing in the world.
    {
        Frame NavLink, Proxy;
        NavLink.Translation = {100, 200, 0};
        Proxy.Translation = {100, 250, 20};
        const Link Moved = ProxyLink(NavLink, Landing, Proxy);
        CHECK(Near(Moved.Right, {0, 1200, 580}, 0.01f));
        CHECK(Near(ToWorld(Proxy, Moved.Right), ToWorld(NavLink, Landing), 0.01f));
        CHECK(Near(Moved.Left, {0, 0, 0}, 0.001f));
    }
    // A proxy turned from the NavLink: the landing is turned back into the proxy's space.
    {
        Frame NavLink, Proxy;
        Proxy.Rotation = Yaw(90);
        CHECK(Near(ProxyLink(NavLink, {0, 100, 0}, Proxy).Right, {100, 0, 0}, 0.01f));
    }
    // A scale of zero along an axis gives zero there rather than a division by zero.
    {
        Frame NavLink, Proxy;
        Proxy.Scale = {1, 0, 1};
        const Vec Right = ProxyLink(NavLink, {3, 4, 5}, Proxy).Right;
        CHECK(Near(Right, {3, 0, 5}, 0.001f));
    }
    if (Failures)
        return 1;
    std::cout << "geyser_link_test passed\n";
    return 0;
}
