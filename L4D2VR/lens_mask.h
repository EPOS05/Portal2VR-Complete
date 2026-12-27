#pragma once

// The game draws each eye wider than what SteamVR is handed, because the headset sees further to one side than the
// other. Depth is filled in over those strips right after the game clears it, so the graphics card skips them.
//
// The corners the lenses cut off are left alone: the game judges how bright a glow is by how much of it can be drawn,
// and blocking pixels close to what you see made glows near the edge go out.

#include <algorithm>
#include <vector>

namespace lensmask {

struct Rect { long x1, y1, x2, y2; };

constexpr long kMargin = 32;    // pixels kept around the shown part, for glows and filters that reach next to it

// width, height: the eye picture. uMin..vMax: the part of it that is shown.
inline std::vector<Rect> build(long width, long height, float uMin, float vMin, float uMax, float vMax)
{
    std::vector<Rect> rects;
    if (width <= 0 || height <= 0 || !(uMax > uMin) || !(vMax > vMin))
        return rects;

    const long left = std::clamp(static_cast<long>(uMin * width) - kMargin, 0L, width);
    const long right = std::clamp(static_cast<long>(uMax * width) + 1 + kMargin, 0L, width);
    const long top = std::clamp(static_cast<long>(vMin * height) - kMargin, 0L, height);
    const long bottom = std::clamp(static_cast<long>(vMax * height) + 1 + kMargin, 0L, height);
    if (top > 0) rects.push_back({ 0, 0, width, top });
    if (bottom < height) rects.push_back({ 0, bottom, width, height });
    if (left > 0) rects.push_back({ 0, top, left, bottom });
    if (right < width) rects.push_back({ right, top, width, bottom });
    return rects;
}

// The share of the picture the rects cover (they don't overlap).
inline float share(const std::vector<Rect> &rects, long width, long height)
{
    double area = 0;
    for (const Rect &r : rects)
        area += static_cast<double>(r.x2 - r.x1) * (r.y2 - r.y1);
    return width > 0 && height > 0 ? static_cast<float>(area / (static_cast<double>(width) * height)) : 0.0f;
}

} // namespace lensmask
