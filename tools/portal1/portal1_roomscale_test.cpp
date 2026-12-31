// The view must stay on the head while the client's body trails the server's.
//   g++ -std=c++17 tools/portal1/portal1_roomscale_test.cpp -o t && ./t
#include <cstdio>
#include <cstdlib>
#include <vector>
#ifndef _MSC_VER
#define __thiscall              // only declared here, never called
#endif
#include "../../L4D2VR/portal1/roomscale_portal1.h"

// Runs ticks of 15 ms with frames every 11 ms; returns the worst error after the first second.
static float Run(float (*room)(int), float (*stick)(int), unsigned long delay)
{
    p1room::BodyCatchUp catchUp;
    std::vector<float> at, stepped;     // end of each tick: position, room-scale part
    float x = 0, total = 0, worst = 0;
    int tick = 0;
    for (unsigned long now = 1000; now < 5000; now += 9 + rand() % 5)
    {
        for (; 1000 + tick * 15ul <= now; ++tick)
        {
            const float step = room(tick);
            catchUp.Tick(x, 0, step, 0, 1000 + tick * 15ul);
            x += step + stick(tick);
            total += step;
            at.push_back(x);
            stepped.push_back(total);
        }
        const float shown = (static_cast<float>(now - 1000) - delay) / 15.0f;
        if (shown < 0)
            continue;
        const int i = static_cast<int>(shown);
        const float u = shown - i;
        // the network rounds positions to 1/32 of a unit, and the delay wobbles
        const float client = std::floor((at[i] + (at[i + 1] - at[i]) * u) * 32.0f) / 32.0f;
        const float clientRoom = stepped[i] + (stepped[i + 1] - stepped[i]) * u;
        float dx = 0, dy = 0;
        catchUp.Missing(client, 0, now, dx, dy);
        const float error = std::fabs(dx - (total - clientRoom));
        if (now > 2000 && error > worst)
            worst = error;
    }
    return worst;
}

// Walking through a portal: your head is ahead, then the game's own movement follows it. The view must stand still.
static float Push(unsigned long delay, bool told)
{
    p1room::BodyCatchUp catchUp;
    std::vector<float> at, caught;      // end of each tick: position, how much of it followed the head
    float x = 0, total = 0, lead = 0, walked = 0, worst = 0;
    int tick = 0;
    for (unsigned long now = 1000; now < 3000; now += 9 + rand() % 5)
    {
        for (; 1000 + tick * 15ul <= now; ++tick)
        {
            const float step = tick < 40 ? 0.7f : 0.0f;     // step into the room, the body held back...
            if (tick < 40)
                lead += step;
            catchUp.Tick(x, 0, 0, 0, 1000 + tick * 15ul, told ? walked : 0.0f, 0);
            total += walked;
            walked = tick >= 40 && lead > 0 ? (lead < 2.6f ? lead : 2.6f) : 0.0f;    // ...then walked after it
            x += walked;
            lead -= walked;
            at.push_back(x);
            caught.push_back(total + walked);
        }
        const float shown = (static_cast<float>(now - 1000) - delay) / 15.0f;
        if (shown < 0 || tick < 40)
            continue;
        const int i = static_cast<int>(shown);
        const float u = shown - i;
        const float client = at[i] + (at[i + 1] - at[i]) * u;
        float dx = 0, dy = 0;
        catchUp.Missing(client, 0, now, dx, dy);
        // Where the view is drawn, against where the head is: the server's body plus what is left of the lead
        const float error = std::fabs((client + dx + lead) - (x + lead));
        if (error > worst)
            worst = error;
    }
    return worst;
}

int main()
{
    struct { const char *name; float (*room)(int); float (*stick)(int); float allowed; } cases[] = {
        { "standing still", [](int) { return 0.0f; }, [](int) { return 0.0f; }, 0.01f },
        { "walking in the room", [](int) { return 0.8f; }, [](int) { return 0.0f; }, 0.1f },
        { "stick only", [](int) { return 0.0f; }, [](int) { return 2.6f; }, 0.01f },
        { "swaying", [](int t) { return std::sin(t * 0.08f) * 0.5f; }, [](int) { return 0.0f; }, 1.0f },
        { "stick stop and go", [](int t) { return std::sin(t * 0.08f) * 0.5f; },
            [](int t) { return (t / 40) % 2 ? 2.6f : 0.0f; }, 3.0f },
        { "stick back and forth", [](int t) { return std::sin(t * 0.05f) * 0.8f; },
            [](int t) { return (t / 30) % 2 ? 2.6f : -2.6f; }, 4.0f },
    };
    bool ok = true;
    for (const auto &c : cases)
        for (unsigned long delay : { 30ul, 45ul, 60ul })
        {
            const float worst = Run(c.room, c.stick, delay);
            std::printf("%-22s delay %lu: worst %.2f units\n", c.name, delay, worst);
            ok = ok && worst <= c.allowed;
        }
    for (unsigned long delay : { 30ul, 45ul, 60ul })
    {
        const float worst = Push(delay, true), without = Push(delay, false);
        std::printf("walking after your head delay %lu: worst %.2f units (%.2f if not counted)\n", delay, worst, without);
        ok = ok && worst <= 3.0f && worst < without;
    }
    std::puts(ok ? "portal1_roomscale_test: ok" : "portal1_roomscale_test: FAIL");
    return ok ? 0 : 1;
}
