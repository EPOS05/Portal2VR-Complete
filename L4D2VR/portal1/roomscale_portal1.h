// Room-scale for Portal 1: where the player's fields are, the game's function for moving an entity, and keeping the
// view on your head while the game's picture of your body catches up.
#pragma once
#include <cmath>

namespace p1room
{
    // Read from the field tables in Portal's own server.dll (0x67578384) and client.dll (0x68362d89).
    constexpr int kServerMoveParent = 0x13C;    // CBaseEntity::m_hMoveParent
    constexpr int kServerAbsOrigin = 0x27C;     // CBaseEntity::m_vecAbsOrigin
    constexpr int kServerOrigin = 0x304;        // CBaseEntity::m_vecOrigin
    constexpr int kClientAbsOrigin = 0x25C;     // C_BaseEntity::m_vecAbsOrigin

    // CBaseEntity::SetAbsOrigin in server.dll, set up by the hooks. Unlike writing the fields, it tells the game the
    // player moved, so the client is sent the new position.
    typedef void(__thiscall *tSetAbsOrigin)(void *entity, const void *origin);
    inline tSetAbsOrigin setAbsOrigin = nullptr;

    // CGrabController::m_attachedEntity, and what you hold now: the body's traces must not stop at it.
    constexpr int kGrabAttached = 0x2050;
    inline int heldIndex = -1;
    inline unsigned long heldTick = 0;          // GetTickCount of the last carry update
    inline float heldInHand[3] = {};            // how it sits in your hand: pitch, yaw, roll seen from the hand

    // Portal does not predict your own movement: the client shows where the server had you a few ticks ago. For the
    // stick that is fine, but a step taken in your room must show at once. This remembers where the server put you
    // and how much of that was room-scale, finds which moment the client is showing, and returns the room-scale
    // movement it has not caught up with yet.
    class BodyCatchUp
    {
    public:
        void Reset()
        {
            m_count = 0;
            m_totalX = m_totalY = 0;
        }

        // Each server tick: where the player was before the room-scale step, and the step. `walkedX`, `walkedY`: how
        // much of the game's own movement since the last tick was following your head (walking through a portal).
        // The view already had that, so it counts as room-scale movement the client has to catch up with.
        void Tick(float x, float y, float stepX, float stepY, unsigned long now, float walkedX = 0, float walkedY = 0)
        {
            if (m_count)
            {
                Sample &last = At(0);
                if ((x - last.x) * (x - last.x) + (y - last.y) * (y - last.y) > 64.0f * 64.0f)
                    Reset();                        // teleported
                else
                {
                    last.x = x;                     // where the previous tick really ended, game movement included
                    last.y = y;
                    m_totalX += walkedX;
                    m_totalY += walkedY;
                    last.stepX += walkedX;
                    last.stepY += walkedY;
                }
            }
            if (!m_count)
                Push({ x, y, 0, 0, now });
            m_totalX += stepX;
            m_totalY += stepY;
            Push({ x + stepX, y + stepY, m_totalX, m_totalY, now });
        }

        // `x`, `y`: where the client has your body. Adds what is still missing to dx, dy.
        bool Missing(float x, float y, unsigned long now, float &dx, float &dy)
        {
            if (m_count < 2 || now - At(0).time > 250)
                return false;
            float best = 1e9f, bestOff = 0, bestAge = 0, bestX = 0, bestY = 0, bestLength = 0;
            for (int i = 0; i + 1 < m_count; ++i)
            {
                const Sample &newer = At(i), &older = At(i + 1);
                const float alongX = newer.x - older.x, alongY = newer.y - older.y;
                const float length = alongX * alongX + alongY * alongY;
                float u = length > 1e-6f ? ((x - older.x) * alongX + (y - older.y) * alongY) / length : 1.0f;
                u = u < 0 ? 0 : u > 1 ? 1 : u;
                const float offX = older.x + alongX * u - x, offY = older.y + alongY * u - y;
                const float off = std::sqrt(offX * offX + offY * offY);
                const float age = static_cast<float>(now - older.time) - (newer.time - older.time) * u;
                // The same spot can come up twice (a step and back): take the one nearest the usual delay
                const float score = off + 0.02f * std::fabs(age - m_delay);
                if (score < best)
                {
                    best = score;
                    bestOff = off;
                    bestAge = age;
                    bestLength = std::sqrt(length);
                    bestX = older.stepX + (newer.stepX - older.stepX) * u;
                    bestY = older.stepY + (newer.stepY - older.stepY) * u;
                }
            }
            if (bestOff > 24.0f)
                return false;
            if (bestOff < 1.0f && bestLength > 0.3f)        // only a clear match while moving says anything
            {
                m_delay += 0.05f * (bestAge - m_delay);
                m_delay = m_delay < 15.0f ? 15.0f : m_delay > 150.0f ? 150.0f : m_delay;
            }
            float missX = m_totalX - bestX, missY = m_totalY - bestY;
            const float miss = std::sqrt(missX * missX + missY * missY);
            if (miss > 24.0f)
            {
                missX *= 24.0f / miss;
                missY *= 24.0f / miss;
            }
            dx += missX;
            dy += missY;
            return true;
        }

    private:
        struct Sample { float x, y, stepX, stepY; unsigned long time; };
        static constexpr int kSize = 32;
        Sample m_samples[kSize] = {};
        int m_newest = 0, m_count = 0;
        float m_totalX = 0, m_totalY = 0, m_delay = 45.0f;

        Sample &At(int back) { return m_samples[(m_newest - back + kSize) % kSize]; }
        void Push(const Sample &sample)
        {
            m_newest = (m_newest + 1) % kSize;
            m_samples[m_newest] = sample;
            if (m_count < kSize)
                ++m_count;
        }
    };
}
