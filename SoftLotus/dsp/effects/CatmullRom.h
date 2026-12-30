#pragma once

namespace softlotus
{
// Catmull-Rom fractional delay. Keep the same arithmetic for scalar and SIMD.
template<class T>
T catmullRom (T a, T b, T c, T d, T t)
{
    const auto slope = c - a;
    const auto curvature = 2.f * a - 5.f * b + 4.f * c - d;
    const auto bend = 3.f * (b - c) + d - a;
    return b + (0.5f * t) * (slope + t * (curvature + t * bend));
}
}
