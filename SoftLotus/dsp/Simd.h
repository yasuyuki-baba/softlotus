#pragma once

#include <cmath>

#if defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2) || defined(__SSE2__)
#define SOFTLOTUS_HAS_SIMD4 1
#include <emmintrin.h>

namespace softlotus::simd
{
// Keep the same four-lane arithmetic on MSVC and other x86 compilers.
// Braced initialization preserves the order of stateful ramp.next() calls.
struct Floats
{
    __m128 lanes;
    Floats() : lanes (_mm_setzero_ps()) {}
    Floats (float x) : lanes (_mm_set1_ps (x)) {}
    Floats (float a, float b, float c, float d) : lanes (_mm_setr_ps (a, b, c, d)) {}
    Floats (__m128 x) : lanes (x) {}

    float operator[] (int i) const
    {
        float values[4];
        _mm_storeu_ps (values, lanes);
        return values[i];
    }

    friend Floats operator+ (Floats a, Floats b) { return _mm_add_ps (a.lanes, b.lanes); }
    friend Floats operator- (Floats a, Floats b) { return _mm_sub_ps (a.lanes, b.lanes); }
    friend Floats operator* (Floats a, Floats b) { return _mm_mul_ps (a.lanes, b.lanes); }
    Floats& operator+= (Floats other) { return *this = *this + other; }

    friend __m128 operator== (Floats a, Floats b) { return _mm_cmpeq_ps (a.lanes, b.lanes); }
};

inline Floats load (const float* samples) { return _mm_loadu_ps (samples); }
inline void store (float* samples, Floats values) { _mm_storeu_ps (samples, values.lanes); }

inline Floats select (__m128 mask, Floats yes, Floats no)
{
    return _mm_or_ps (_mm_and_ps (mask, yes.lanes), _mm_andnot_ps (mask, no.lanes));
}

inline Floats squareRoot (Floats x) { return _mm_sqrt_ps (x.lanes); }

// Keep both pairs in double precision for the next retarget. Only the
// coefficients applied to the audio are rounded to float.
inline Floats interpolateFour (const double* start, const double* end, double t, double* current)
{
    const auto pair = [&] (int i) {
        const auto a = _mm_loadu_pd (start + i), b = _mm_loadu_pd (end + i);
        const auto value = _mm_add_pd (a, _mm_mul_pd (_mm_set1_pd (t), _mm_sub_pd (b, a)));
        _mm_storeu_pd (current + i, value);
        return _mm_cvtpd_ps (value);
    };
    return _mm_movelh_ps (pair (0), pair (2));
}

inline void normalizeFour (double* sine, double* cosine)
{
    for (int i = 0; i < 4; i += 2)
    {
        const auto s = _mm_loadu_pd (sine + i), c = _mm_loadu_pd (cosine + i);
        const auto norm = _mm_sqrt_pd (_mm_add_pd (_mm_mul_pd (s, s), _mm_mul_pd (c, c)));
        const auto scale = _mm_div_pd (_mm_set1_pd (1.), norm);
        _mm_storeu_pd (sine + i, _mm_mul_pd (s, scale));
        _mm_storeu_pd (cosine + i, _mm_mul_pd (c, scale));
    }
}

// Advance two pairs of oscillators in double precision. Round only the outputs.
inline Floats rotateFour (double* sine, double* cosine, const double* stepSine, const double* stepCosine,
                          float center, float depth)
{
    const auto pair = [&] (int i) {
        const auto s = _mm_loadu_pd (sine + i), c = _mm_loadu_pd (cosine + i);
        const auto ds = _mm_loadu_pd (stepSine + i), dc = _mm_loadu_pd (stepCosine + i);
        const auto next = _mm_add_pd (_mm_mul_pd (s, dc), _mm_mul_pd (c, ds));
        _mm_storeu_pd (cosine + i, _mm_sub_pd (_mm_mul_pd (c, dc), _mm_mul_pd (s, ds)));
        _mm_storeu_pd (sine + i, next);
        return _mm_cvtpd_ps (_mm_add_pd (_mm_set1_pd (center), _mm_mul_pd (_mm_set1_pd (depth), next)));
    };
    return _mm_movelh_ps (pair (0), pair (2));
}

inline Floats interpolate (Floats first, Floats second, Floats fraction)
{
    const auto a = first.lanes, b = second.lanes;
    const auto zero = _mm_setzero_ps();
    const auto crossesZero = _mm_or_ps (_mm_and_ps (_mm_cmple_ps (a, zero), _mm_cmpge_ps (b, zero)),
                                         _mm_and_ps (_mm_cmpge_ps (a, zero), _mm_cmple_ps (b, zero)));
    const auto crossed = fraction * second + (1.f - fraction) * first;
    const auto linear = first + fraction * (second - first);
    // Compare mask bits as integers: true lanes are NaNs when read as floats.
    const auto upper = _mm_cmpeq_epi32 (_mm_castps_si128 (_mm_cmpgt_ps (fraction.lanes, _mm_set1_ps (1.f))),
                                        _mm_castps_si128 (_mm_cmpgt_ps (b, a)));
    const auto bounded = select (_mm_castsi128_ps (upper), _mm_max_ps (linear.lanes, b), _mm_min_ps (linear.lanes, b));
    return select (crossesZero, crossed, select (fraction == 1.f, second, bounded));
}
}
#elif (defined(__GNUC__) || defined(__clang__)) && !defined(_MSC_VER) && defined(__aarch64__)
#define SOFTLOTUS_HAS_SIMD4 1

#include <arm_neon.h>
#include <bit>
#include <cstring>

namespace softlotus::simd
{
using Floats = float __attribute__((vector_size(16)));
using Mask = int __attribute__((vector_size(16)));

inline Floats select (Mask mask, Floats yes, Floats no)
{
    return std::bit_cast<Floats> ((mask & std::bit_cast<Mask> (yes))
                                 | (~mask & std::bit_cast<Mask> (no)));
}

inline Floats load (const float* samples)
{
    Floats values;
    std::memcpy (&values, samples, sizeof values);
    return values;
}

inline void store (float* samples, Floats values)
{
    std::memcpy (samples, &values, sizeof values);
}

inline Floats squareRoot (Floats x) { return vsqrtq_f32 (x); }

inline Floats interpolateFour (const double* start, const double* end, double t, double* current)
{
    const auto pair = [&] (int i) {
        const auto a = vld1q_f64 (start + i), b = vld1q_f64 (end + i);
        const auto value = a + vdupq_n_f64 (t) * (b - a);
        vst1q_f64 (current + i, value);
        return vcvt_f32_f64 (value);
    };
    return vcombine_f32 (pair (0), pair (2));
}

inline void normalizeFour (double* sine, double* cosine)
{
    for (int i = 0; i < 4; i += 2)
    {
        const auto s = vld1q_f64 (sine + i), c = vld1q_f64 (cosine + i);
        const auto scale = vdivq_f64 (vdupq_n_f64 (1.), vsqrtq_f64 (s * s + c * c));
        vst1q_f64 (sine + i, s * scale);
        vst1q_f64 (cosine + i, c * scale);
    }
}

inline Floats rotateFour (double* sine, double* cosine, const double* stepSine, const double* stepCosine,
                          float center, float depth)
{
    const auto pair = [&] (int i) {
        const auto s = vld1q_f64 (sine + i), c = vld1q_f64 (cosine + i);
        const auto ds = vld1q_f64 (stepSine + i), dc = vld1q_f64 (stepCosine + i);
        const auto next = s * dc + c * ds;
        vst1q_f64 (cosine + i, c * dc - s * ds);
        vst1q_f64 (sine + i, next);
        return vcvt_f32_f64 (vdupq_n_f64 (center) + vdupq_n_f64 (depth) * next);
    };
    return vcombine_f32 (pair (0), pair (2));
}

inline Floats interpolate (Floats first, Floats second, Floats fraction)
{
    // Match lerp's zero crossing, exact endpoint, and overshoot guard in each lane.
    const auto crossed = fraction * second + (1.0f - fraction) * first;
    const auto linear = first + fraction * (second - first);
    const auto crossesZero = ((first <= 0.0f) & (second >= 0.0f))
                           | ((first >= 0.0f) & (second <= 0.0f));
    const auto bounded = select ((fraction > 1.0f) == (second > first),
                                select (second < linear, linear, second),
                                select (linear < second, linear, second));
    return select (crossesZero, crossed, select (fraction == 1.0f, second, bounded));
}
}
#else
#define SOFTLOTUS_HAS_SIMD4 0
#endif

namespace softlotus::simd
{
// Reuse the same interpolation for single samples and whole tiles. Some
// standard libraries explicitly fuse the multiply and add in std::lerp.
inline float interpolateSample (float a, float b, float t)
{
#if SOFTLOTUS_HAS_SIMD4
    return interpolate (Floats { a, a, a, a }, Floats { b, b, b, b }, Floats { t, t, t, t })[0];
#else
    return std::lerp (a, b, t);
#endif
}
}
