#include "../../L4D2VR/portal1/portal_turn.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

static bool Near(float a, float b) { return std::fabs(a - b) < 0.01f; }

int main()
{
    const float same[12] = { 1,0,0,0, 0,1,0,0, 0,0,1,0 };
    const float half[12] = { -1,0,0,500, 0,-1,0,-20, 0,0,1,0 };    // the move itself must not matter
    const float left[12] = { 0,-1,0,0, 1,0,0,0, 0,0,1,0 };
    const float tipped[12] = { 0,0,1,0, 0,1,0,0, -1,0,0,0 };       // wall to floor: straight ahead becomes down
    for (float yaw : { -179.0f, -90.0f, 0.0f, 45.0f, 180.0f })
    {
        assert(Near(PortalYawChange(same, yaw), 0));
        assert(Near(std::fabs(PortalYawChange(half, yaw)), 180));
        assert(Near(PortalYawChange(left, yaw), 90));
    }
    assert(Near(PortalYawChange(tipped, 0), 0));
    // A logged trip while looking down: the far side for one frame, the entrance again, then the far side
    const float entry[3] = { -574, -230, 192 };
    PortalBounce bounce;
    float eye[3] = { -505, -229, 364 };
    assert(!bounce.Correct(eye, 0));                    // nothing to do before any trip
    bounce.Begin(entry, 90, 1000);
    assert(bounce.Correct(eye, 1000));
    assert(eye[0] == -574 && eye[2] == 192);
    float back[3] = { -550, -229, 164 }, out[3] = { -505, -229, 383 };
    assert(!bounce.Correct(back, 1015) && back[2] == 164);
    assert(!bounce.Correct(out, 1240) && out[2] == 383);
    // looking up: no early frame, nothing changed
    float stay[3] = { -550, -224, 164 };
    bounce.Begin(entry, -90, 2000);
    assert(!bounce.Correct(stay, 2000));
    float out2[3] = { -505, -224, 383 };
    assert(!bounce.Correct(out2, 2237) && out2[2] == 383);
    // The view turns back only while drawn from the way in
    const float atEntry[3] = { -574, -230, 192 }, nearEntry[3] = { -550, -229, 164 }, farSide[3] = { -457, 256, 320 };
    bounce.Begin(entry, 90, 3000);
    assert(bounce.StillTurned(atEntry, 3000) == 90);
    assert(bounce.StillTurned(nearEntry, 3014) == 90);
    assert(bounce.StillTurned(farSide, 3028) == 0);
    assert(bounce.StillTurned(nearEntry, 3042) == 0);     // once out, stays out
    bounce.Begin(entry, -90, 4000);
    assert(bounce.StillTurned(atEntry, 4500) == 0);       // never held for long
    // A carried object: the head across a portal, without flapping, then smoothly back
    CarryGuard guard;
    const float here[3] = { 0, 0, 0 }, gone[3] = { 300, 0, 0 };
    assert(!guard.BodyAhead(here, 0, 10000));
    assert(guard.BodyAhead(gone, 0, 10015));           // body moved, view not yet
    assert(guard.BodyAhead(gone, 0, 10030));
    assert(!guard.BodyAhead(gone, 10035, 10045));      // view has turned
    assert(!guard.BodyAhead(here, 10055, 10060));       // view was first
    assert(guard.BodyAhead(gone, 10055, 10200));
    assert(!guard.BodyAhead(gone, 10055, 10400));      // never for long
    assert(!guard.BodyAhead(here, 10055, 20000));       // picked up anew
    {
        // A quarter turn about up, then a move
        const float m[12] = { 0, -1, 0, 100,   1, 0, 0, 20,   0, 0, 1, -5 };
        PortalView view;
        assert(view.Set(m));
        float p[3] = { 3, 4, 5 };
        view.Map(p);
        assert(std::fabs(p[0] - 96) < 0.001f && std::fabs(p[1] - 23) < 0.001f && std::fabs(p[2]) < 0.001f);
        view.Unmap(p);
        assert(std::fabs(p[0] - 3) < 0.001f && std::fabs(p[1] - 4) < 0.001f && std::fabs(p[2] - 5) < 0.001f);
        float a[3] = { 30, 10, 5 };
        view.Turn(a);
        assert(std::fabs(a[0] - 30) < 0.01f && std::fabs(a[1] - 100) < 0.01f && std::fabs(a[2] - 5) < 0.01f);

        // Floor to wall: looking straight down on your side comes out looking level
        const float floor[12] = { 0, 0, -1, 0,   0, 1, 0, 0,   1, 0, 0, 0 };
        assert(view.Set(floor));
        float down[3] = { 90, 0, 0 };
        view.Turn(down);
        assert(std::fabs(down[0]) < 0.01f);

        const float bad[12] = { 2, 0, 0, 0,   0, 1, 0, 0,   0, 0, 1, 0 };
        assert(!view.Set(bad) && !view.on);
    }
    std::puts("portal1_turn_test: ok");
}
