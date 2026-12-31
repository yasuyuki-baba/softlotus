#include "TestSupport.h"
#include "../dsp/Simd.h"

#if defined(_M_X64)
static_assert (SOFTLOTUS_HAS_SIMD4, "Windows x64 must exercise the SIMD path");
#endif

namespace
{
#if SOFTLOTUS_HAS_SIMD4
void testFractionalTapLanes()
{
    using namespace softlotus::simd;
    // Exercise both interpolation formulas in the same vector and include
    // the endpoints reached by the overlapping octave windows.
    const Floats first { -.91f, .74f, -.13f, .12f }, second { .61f, -.3f, -.57f, .43f };
    for (int step = 0; step <= 1024; ++step)
    {
        const float t = step / 1024.f;
        const Floats fraction { t, 1.f - t, t * t, 1.f - t * t };
        const auto result = interpolate (first, second, fraction);
        for (int i = 0; i < 4; ++i)
        {
            expect (result[i] == interpolateSample (first[i], second[i], fraction[i]),
                    "Single-sample interpolation differs from a tiled lane");
            const auto scalar = std::lerp (first[i], second[i], fraction[i]);
            const auto tolerance = step == 0 || step == 1024 ? 0.f : std::numeric_limits<float>::epsilon();
            expect (std::abs (result[i] - scalar) <= tolerance, "SIMD fractional tap disagrees with scalar interpolation");
        }
    }
}

void testBellLanes()
{
    using namespace softlotus::simd;
    // One update is smaller than a float step. The next ramp must still
    // inherit that movement, including the second pair of coefficients.
    std::array<double, 4> current { 1., -2., .98, .99 };
    constexpr std::array<double, 4> target { 1.00002, -1.99998, .97998, .98999 };
    auto reference = current;
    constexpr double step = 1. / 5760;
    for (int n = 0; n < 256; ++n)
    {
        const auto start = current;
        const auto audio = interpolateFour (start.data(), target.data(), step, current.data());
        for (int i = 0; i < 4; ++i)
        {
            reference[i] += step * (target[i] - reference[i]);
            expect (std::abs (current[i] - reference[i]) < 1.e-13 && audio[i] == static_cast<float> (current[i]),
                    "SIMD Mid EQ lost ramp precision or reordered the audio coefficients");
        }
    }
}

void testReverbModulationLanes()
{
    using namespace softlotus::simd;
    std::array<double, 4> sine, cosine, ds, dc;
    for (size_t i = 0; i < 4; ++i)
    {
        sine[i] = std::sin (2.3 * i);
        cosine[i] = std::cos (2.3 * i);
        const double step = 2 * std::numbers::pi * (0.31 + 0.083 * i) / 48000.;
        ds[i] = std::sin (step);
        dc[i] = std::cos (step);
    }
    // Exercise both double-precision pairs with different amplitudes.
    auto normalizedS = sine, normalizedC = cosine;
    for (int i = 0; i < 4; ++i)
    {
        normalizedS[i] *= 1.1 + i;
        normalizedC[i] *= 1.1 + i;
    }
    normalizeFour (normalizedS.data(), normalizedC.data());
    for (int i = 0; i < 4; ++i)
        expect (std::abs (normalizedS[i] - sine[i]) < 1.e-14 && std::abs (normalizedC[i] - cosine[i]) < 1.e-14,
                "Reverb normalization changed the oscillator phase");
    auto s = sine, c = cosine;
    for (int frame = 0; frame < 48000; ++frame)
    {
        const auto g = rotateFour (sine.data(), cosine.data(), ds.data(), dc.data(), -0.53f, 0.24f);
        const auto k = squareRoot (1.f - g * g);
        for (int i = 0; i < 4; ++i)
        {
            const double next = s[i] * dc[i] + c[i] * ds[i];
            c[i] = c[i] * dc[i] - s[i] * ds[i];
            s[i] = next;
            const float gain = static_cast<float> (-0.53f + 0.24f * next);
            if (std::abs (sine[i] - next) < 1.e-10 && std::abs (cosine[i] - c[i]) < 1.e-10
                && std::abs (g[i] - gain) < 2.e-7f && std::abs (k[i] - std::sqrt (1.f - gain * gain)) < 3.e-7f)
                continue;
            expect (false, "Reverb modulation lane diverged from scalar rotation");
            return;
        }
    }
}
#endif

template<typename Sample>
void testStereoTiles (size_t preset, bool post = false, bool reverse = false, int rate = 48000)
{
    using namespace softlotus::effects;
    constexpr int hostBlock = 137, frames = 96 * hostBlock;
    auto parameters = softlotus::factoryPresets[preset].settings;
    parameters[softlotus::preDelay] = 3.25f;
    auto fx = softlotus::factoryPresets[preset].fx;
    if (reverse) fx[reverbFirst] = fx[delayOn] = 1;
    if (post) fx[modPre] = 0;
    if (rate != 48000) fx[symDepth] = 100;
    fx[symOn] = 1.0f;
    fx[outputMix] = 60.0f;
    std::array<Sample, frames> left {}, right {};
    for (int frame = 0; frame < frames; ++frame)
    {
        left[frame] = static_cast<Sample> ((frame % 31 - 15) * 0.027123456789);
        right[frame] = static_cast<Sample> ((frame % 43 - 21) * 0.019123456789);
    }
    auto inPlaceLeft = left, inPlaceRight = right;
    std::array<Sample, frames> referenceLeft {}, referenceRight {};
    softlotus::EffectChain tiled, scalar;
    tiled.reset (rate, parameters, true, fx);
    scalar.reset (rate, parameters, true, fx);
    for (int offset = 0; offset < frames; offset += hostBlock)
    {
        if (reverse && (offset == 30 * hostBlock || offset == 60 * hostBlock))
        {
            fx[parallelOn] = offset == 30 * hostBlock ? 1 : 0;
            tiled.setFXParameters (fx);
            scalar.setFXParameters (fx);
        }
        if (offset == hostBlock)
        {
            fx[outputMix] = 35.0f;
            fx[symDepth] = 0;
            fx[symMix] = 85;
            fx[eqMid] = 12;
            fx[delayLeft] = 8;
            fx[delayRight] = 23;
            tiled.setFXParameters (fx);
            scalar.setFXParameters (fx);
        }
        const Sample* inputs[] { inPlaceLeft.data() + offset, inPlaceRight.data() + offset };
        Sample* outputs[] { inPlaceLeft.data() + offset, inPlaceRight.data() + offset };
        tiled.process (inputs, 2, outputs, 2, hostBlock, parameters);
        for (int frame = offset; frame < offset + hostBlock; ++frame)
        {
            const Sample* scalarInputs[] { left.data() + frame, right.data() + frame };
            Sample* scalarOutputs[] { referenceLeft.data() + frame, referenceRight.data() + frame };
            scalar.process (scalarInputs, 2, scalarOutputs, 2, 1, parameters);
        }
    }
    expect (inPlaceLeft == referenceLeft && inPlaceRight == referenceRight,
            "Tiled stereo changed the response across an in-place block or Output Mix ramp");
}

template<typename Sample>
void testAutomationTiles (int outputs)
{
    using namespace softlotus;
    using namespace softlotus::effects;
    constexpr int frames = 137; // Several tiles and a scalar remainder.
    std::array<EffectChain::Automation, frames> targets;
    std::array<Sample, frames> left, right, refLeft, refRight;
    auto fx = factoryPresets[0].fx;
    auto core = factoryPresets[0].settings;
    fx[eqOn] = fx[symOn] = fx[delaySync] = fx[delayOn] = fx[reverbOn] = 1;
    fx[eqMid] = 9;
    fx[delayLeftNote] = fx[delayRightNote] = static_cast<float> (delayNotes.size() - 1);
    fx[outputMix] = 100;
    EffectChain tiled, reference;
    tiled.reset (48000, core, true, fx);
    reference.reset (48000, core, true, fx);
    for (int block = 0; block < 192; ++block)
    {
        if (block % 32 == 0)
        {
            // Cover both modulation positions, all routings and their handoffs.
            fx[modPre] = (block / 32) % 2;
            fx[parallelOn] = block >= 128;
            fx[reverbFirst] = block >= 64;
            fx[reverbHigh] = 1 + block / 32;
            fx[eqLow] = 3 - block / 32;
        }
        for (int i = 0; i < frames; ++i)
        {
            const int n = block * frames + i;
            left[i] = refLeft[i] = Sample ((n % 19 - 9) * .013);
            right[i] = refRight[i] = Sample ((n % 23 - 11) * .017);
            targets[i] = { float (n % 101), 200.f + n % 6000, .5f + .01f * (n % 650), 110. + n * .002 };
        }
        const bool moving = block % 32 < 28;
        const bool gap = block % 32 == 28; // Age one silent buffer during the unfinished ramps.
        const auto apply = [&] (EffectChain& chain, int i) {
            const auto& point = targets[i];
            if (moving)
            {
                fx[outputMix] = point.mix;
                fx[eqFrequency] = point.frequency;
                core[decay] = point.seconds;
            }
            chain.setFXParameters (fx, moving ? point.tempo : 120.);
        };
        Sample* io[] { left.data(), right.data() };
        apply (tiled, 0);
        if (gap) tiled.process<Sample> (nullptr, 0, nullptr, 0, frames, core);
        else tiled.process (io, 2, io, outputs, frames, core, moving ? targets.data() : nullptr);
        for (int i = 0; i < frames; ++i)
        {
            Sample* ref[] { refLeft.data() + i, refRight.data() + i };
            apply (reference, i);
            if (gap) reference.process<Sample> (nullptr, 0, nullptr, 0, 1, core);
            else reference.process (ref, 2, ref, outputs, 1, core);
        }
        expect (left == refLeft && right == refRight && tiled.tailTransitioning() == reference.tailTransitioning(),
                "Batched automation changed a sample or the subsequent tail");
    }
}
}

void runSimdTests()
{
#if SOFTLOTUS_HAS_SIMD4
    testFractionalTapLanes();
    testBellLanes();
    testReverbModulationLanes();
#endif
    for (size_t slot = 0; slot < softlotus::factoryPresets.size(); ++slot)
    {
        testStereoTiles<float> (slot);
        testStereoTiles<double> (slot);
    }
    // Exercise ring wraps, maximum delay excursion and transitions between
    // whole tiles and the scalar remainder at several ring capacities.
    for (int rate : { 4000, 8000, 22050, 44100, 96000, 192000 })
        testStereoTiles<float> (3, false, false, rate);
    testStereoTiles<float> (5, true);
    testStereoTiles<float> (0, true, true);
    testStereoTiles<double> (5, false, true);
    testAutomationTiles<float> (1);
    testAutomationTiles<float> (2);
    testAutomationTiles<double> (2);
}
