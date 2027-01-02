#pragma once

#include <algorithm>

namespace softlotus::ui::ipad
{
// Sizes are in points. Keep a common header and scale across both tabs. In
// small host strips, scroll the canvas instead of shrinking every tap target.
struct Layout
{
    int width;
    int height;
    float scale;
};

inline Layout layout (int width, int height, bool advanced)
{
    const int canvas = std::clamp (width, 880, 1080);
    const float scale = std::clamp (std::min (float (width) / canvas, float (height) / 552), .84f, 1.3f);
    const int rows = std::clamp (int (height / scale), advanced ? 888 : 552, 900);
    return { canvas, rows, scale };
}
}
