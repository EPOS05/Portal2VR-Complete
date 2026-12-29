// How far the view's yaw turns when you pass through a portal. Plain maths, so it is tested off the game
// (tools/portal1/portal1_turn_test.cpp).
#pragma once
#include <cmath>

// `m` is the portal's "this side to the other side" transform, row by row (3x4; a 4x4's first three rows fit).
// Returns degrees in (-180, 180]. Floor and ceiling pairs can leave no usable heading; then the view is not turned.
inline float PortalYawChange(const float *m, float yawDegrees)
{
    constexpr float kRadians = 3.14159265358979f / 180.0f;
    const float x = std::cos(yawDegrees * kRadians), y = std::sin(yawDegrees * kRadians);
    const float outX = m[0] * x + m[1] * y;
    const float outY = m[4] * x + m[5] * y;
    if (std::sqrt(outX * outX + outY * outY) < 0.3f)
        return 0.0f;
    float change = std::atan2(outY, outX) / kRadians - yawDegrees;
    while (change > 180.0f) change -= 360.0f;
    while (change <= -180.0f) change += 360.0f;
    return change;
}

// When your eye is behind a portal and your body is not through yet (or the other way round, just after), the game
// draws from the other side: its eye has already been moved and turned (C_Portal_Player::CalcPortalView). The
// headset's offsets and facing belong on your body's side, so they are worked out there and the whole view is then
// moved through the portal the same way. `m` is the same 3x4 transform as above.
struct PortalView
{
    bool on = false;
    float m[12] = {};

    // False if `from` is not a plain turn and move
    bool Set(const float *from)
    {
        on = false;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
            {
                float dot = 0;
                for (int k = 0; k < 3; ++k)
                    dot += from[k * 4 + r] * from[k * 4 + c];
                if (!(std::fabs(dot - (r == c ? 1.0f : 0.0f)) <= 0.001f))
                    return false;
            }
        for (int i = 0; i < 12; ++i)
        {
            if (!std::isfinite(from[i]))
                return false;
            m[i] = from[i];
        }
        return on = true;
    }

    // A point from your body's side to the side being looked from
    void Map(float *p) const
    {
        if (!on)
            return;
        const float x = p[0], y = p[1], z = p[2];
        for (int r = 0; r < 3; ++r)
            p[r] = m[r * 4] * x + m[r * 4 + 1] * y + m[r * 4 + 2] * z + m[r * 4 + 3];
    }

    // And back
    void Unmap(float *p) const
    {
        if (!on)
            return;
        const float x = p[0] - m[3], y = p[1] - m[7], z = p[2] - m[11];
        for (int c = 0; c < 3; ++c)
            p[c] = m[c] * x + m[4 + c] * y + m[8 + c] * z;
    }

    // Source view angles (pitch, yaw, roll) from your body's side to the other
    void Turn(float *angles) const
    {
        if (!on)
            return;
        constexpr float kRadians = 3.14159265358979f / 180.0f;
        const float p = angles[0] * kRadians, y = angles[1] * kRadians, r = angles[2] * kRadians;
        const float cp = std::cos(p), sp = std::sin(p), cy = std::cos(y), sy = std::sin(y);
        const float cr = std::cos(r), sr = std::sin(r);
        const float axes[3][3] = {                      // forward, left, up
            { cp * cy, cp * sy, -sp },
            { sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, sr * cp },
            { cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp } };
        float out[3][3];
        for (int a = 0; a < 3; ++a)
            for (int i = 0; i < 3; ++i)
                out[a][i] = m[i * 4] * axes[a][0] + m[i * 4 + 1] * axes[a][1] + m[i * 4 + 2] * axes[a][2];
        const float flat = std::sqrt(out[0][0] * out[0][0] + out[0][1] * out[0][1]);
        angles[0] = std::atan2(-out[0][2], flat) / kRadians;
        if (flat > 0.001f)
        {
            angles[1] = std::atan2(out[0][1], out[0][0]) / kRadians;
            angles[2] = std::atan2(out[1][2], out[2][2]) / kRadians;
        }
        else
        {
            angles[1] = std::atan2(-out[1][0], out[1][1]) / kRadians;
            angles[2] = 0;
        }
    }
};

// Looking level or down, the game shows the far side for a single frame at the moment of a trip through a portal, then
// goes back to the entrance until it catches up about a quarter of a second later. Looking up it skips that first frame
// and simply moves you once, which is far easier on the stomach. So the early frame is replaced by the last eye, and
// everything after it is the game's own. Carrying the eye on out of the exit and easing back was tried: it made the
// fall run at half speed for half a second, felt as a pull.
// Going through a portal, the game moves your body a moment before the headset view (and with it the hand) has turned
// to match. For that moment the hand as read is out of date, and a carried object would be swung the wrong way. True from a jump
// of your eye until the view has reported its trip, and never for longer than 200 ms.
struct CarryGuard
{
    float last[3] = {};
    unsigned long seen = 0, jumped = 0;
    bool waiting = false;

    // `eye` is your body's own eye, `trip` when the view last went through a portal
    bool BodyAhead(const float *eye, unsigned long trip, unsigned long now)
    {
        const float x = eye[0] - last[0], y = eye[1] - last[1], z = eye[2] - last[2];
        if (now - seen > 200)
            waiting = false;            // a new pick-up
        else if (x * x + y * y + z * z > 60.0f * 60.0f)
        {
            jumped = now;
            waiting = now - trip > 100;  // or the view was there first
        }
        seen = now;
        for (int i = 0; i < 3; ++i)
            last[i] = eye[i];
        if (waiting && (trip - jumped < 200 || now - jumped >= 200))
            waiting = false;
        return waiting;
    }
};

struct PortalBounce
{
    float before[3] = {};
    unsigned long started = 0;
    bool active = false;
    float turn = 0;                 // how far the trip turned the view, until the eye is drawn from the far side

    // `lastEye` is the eye of the last frame drawn before the trip, `yawChange` what the trip turns the view by
    void Begin(const float *lastEye, float yawChange, unsigned long now)
    {
        for (int i = 0; i < 3; ++i)
            before[i] = lastEye[i];
        started = now;
        active = true;
        turn = yawChange;
    }

    // Degrees to turn this frame's view back by. The view turns as soon as the trip happens, but a frame drawn from
    // the way in (the one Correct holds, and the game's own going back there) must still face the old way: turned,
    // it showed as a flash of the room swinging round before you came out.
    float StillTurned(const float *drawnEye, unsigned long now)
    {
        const float x = drawnEye[0] - before[0], y = drawnEye[1] - before[1], z = drawnEye[2] - before[2];
        if (turn != 0 && (now - started > 400 || x * x + y * y + z * z > 80.0f * 80.0f))
            turn = 0;
        return turn;
    }

    // Changes `eye`, the game's own, into the one to draw from. True if it did.
    bool Correct(float *eye, unsigned long now)
    {
        if (!active)
            return false;
        active = false;                 // only ever the first frame after the trip
        const float x = eye[0] - before[0], y = eye[1] - before[1], z = eye[2] - before[2];
        if (now - started > 8 || x * x + y * y + z * z < 60.0f * 60.0f)
            return false;
        for (int i = 0; i < 3; ++i)
            eye[i] = before[i];
        return true;
    }
};
