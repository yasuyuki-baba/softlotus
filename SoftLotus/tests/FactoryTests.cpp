#include "TestSupport.h"

namespace
{
void testFactoryTransitions()
{
    using namespace softlotus;
    EffectChain stereo, mono;
    std::array<float, 1024> input {}, left {}, right {}, sum {};
    float* source[] { input.data() };
    float* outputs[] { left.data(), right.data() };
    float* folded[] { sum.data() };
    constexpr int blocks[] { 1, 7, 31, 64, 127, 256, 513, 1024 };
    for (int rate : { 44100, 48000, 96000 })
    {
        const auto& initial = factoryPresets.back();
        stereo.reset (rate, initial.settings, true, initial.fx);
        mono.reset (rate, initial.settings, true, initial.fx);
        stereo.process (source, 1, outputs, 2, 1024, initial.settings);
        mono.process (source, 1, folded, 1, 1024, initial.settings);
        expect (left == input && right == input, "Rate change retained the previous tail");
        int time = 0;
        float lastLeft = 0, lastRight = 0;
        for (const auto& patch : factoryPresets)
        {
            stereo.setFXParameters (patch.fx);
            mono.setFXParameters (patch.fx);
            bool safe = true;
            for (int block = 0; block < 96; ++block)
            {
                const int frames = blocks[block % std::size (blocks)];
                for (int i = 0; i < frames; ++i)
                    input[i] = .25f * std::sin (2 * std::numbers::pi * 110 * time++ / rate);
                stereo.process (source, 1, outputs, 2, frames, patch.settings);
                mono.process (source, 1, folded, 1, frames, patch.settings);
                if (block == 0)
                    expect (std::max (std::abs (left.front() - lastLeft), std::abs (right.front() - lastRight)) < .03f,
                            "Discontinuity at a factory preset change");
                for (int i = 0; i < frames; ++i)
                    safe &= std::abs (left[i]) <= 1 && std::abs (right[i]) <= 1
                         && std::abs (sum[i] - .5f * (left[i] + right[i])) < 1e-5f;
                lastLeft = left[frames - 1];
                lastRight = right[frames - 1];
            }
            expect (safe, "Unsafe output or inconsistent mono fold during preset changes");
        }
        input.fill (0);
    }
}

// Check the first returns as well as the change itself. A step recorded in a
// delay line can be inaudible at the switch and emerge tens of ms later.
// Keep the retired full-wet modulation patch as a peak and bypass regression.
auto staccatoPatch()
{
    using namespace softlotus::effects;
    auto patch = softlotus::factoryPresets.front();
    patch.settings[softlotus::feedback] = 20;
    auto& fx = patch.fx;
    fx[compThreshold] = -15;
    fx[compRatio] = 20;
    fx[compAttack] = 1.8f;
    fx[compLevel] = 0;
    fx[compInfiniteRatio] = 1;
    fx[eqLow] = 4;
    fx[eqMid] = -10;
    fx[eqFrequency] = 800;
    fx[eqHigh] = 7;
    fx[eqLevel] = 2;
    fx[delayLeft] = 471;
    fx[delayRight] = 467;
    fx[delayMix] = 11;
    fx[delayLevel] = 5;
    fx[reverbOn] = fx[reverbFirst] = 0;
    fx[symSpeed] = 3;
    fx[symDepth] = 77;
    fx[symMix] = 100;
    fx[symLevel] = 2;
    return patch;
}

void testDelayedPresetTransitions()
{
    using namespace softlotus;
    for (int rate : { 48000, 96000 })
    {
        const int block = rate == 48000 ? 256 : 128;
        const int change = 2 * rate / block * block;
        const int window = rate / 100;
        const int count = change + 10 * window;
        std::vector<float> input (count), left (count), right (count);
        for (int i = 0; i < count; ++i)
        {
            const double t = 2 * std::numbers::pi * i / rate;
            input[i] = static_cast<float> (.17 * (std::sin (110 * t) + std::sin (164.81 * t) + std::sin (329.63 * t)));
        }

        const auto check = [&] (const auto& start, int to, bool checkLevel = false) {
            EffectChain chain;
            const auto& end = factoryPresets[to];
            chain.reset (rate, start.settings, true, start.fx);
            for (int i = 0; i < count; i += block)
            {
                const auto& preset = i < change ? start : end;
                const float* source[] { input.data() + i, input.data() + i };
                float* outputs[] { left.data() + i, right.data() + i };
                chain.setFXParameters (preset.fx);
                chain.process (source, 2, outputs, 2, std::min (block, count - i), preset.settings);
            }
            float curvature = 0;
            for (int i = change; i < count; i += window)
            {
                double energy = 0;
                for (const auto* channel : { left.data(), right.data() })
                    for (int j = i; j < i + window; ++j)
                    {
                        energy += channel[j] * channel[j];
                        curvature = std::max (curvature, std::abs (channel[j] - 2 * channel[j - 1] + channel[j - 2]));
                    }
                if (checkLevel)
                    expect (std::sqrt (energy / (2 * window)) > .03, "Dropout while refilling a fully wet reverb");
            }
            expect (curvature < .003f, "A delayed step escaped during a preset change");
        };
        check (factoryPresets[4], 2); // Velvet Haze to Endless Bloom, delay resumes
        check (factoryPresets[4], 0, true); // Reverse the pair and move Symphonic behind it
        check (factoryPresets[4], 1); // Reverse the pair with Shimmer enabled
        check (factoryPresets[2], 3); // Change delay order between Shimmer programs
        check (factoryPresets[5], 0); // Parallel to serial
        check (factoryPresets[0], 5); // Serial to parallel
        check (staccatoPatch(), 0, true); // Staccato Vibe to Soft Lotus, reverb resumes
    }
}

void testFactoryHeadroom()
{
    using namespace softlotus;
    EffectChain chain, wetChain;
    std::array<float, 127> left {}, right {};
    float* io[] { left.data(), right.data() };
    std::array<float, 127> wetLeft {}, wetRight {};
    float* wet[] { wetLeft.data(), wetRight.data() };
    for (const auto& patch : factoryPresets)
    {
        chain.reset (48000, patch.settings, true, patch.fx);
        const float mix = patch.fx[effects::outputMix] * .01f;
        auto fx = patch.fx;
        fx[effects::outputMix] = 100;
        wetChain.reset (48000, patch.settings, true, fx);
        left.fill (0);
        right.fill (0);
        chain.process (io, 2, io, 2, 127, patch.settings);
        wetChain.process (io, 2, wet, 2, 127, patch.settings);
        expect (left == right && left == std::array<float, 127> {}, "Factory preset emitted sound on silent input");
        bool audible = false, bounded = true;
        for (int start = 0; start < 96000; start += 127)
        {
            for (int j = 0; j < 127; ++j)
            {
                const double t = ((start + j) % 12000) / 48000.;
                left[j] = right[j] = start < 48000 ? static_cast<float> (2 * std::exp (-12 * t)
                    * (std::cos (2 * std::numbers::pi * 110 * t) + std::cos (2 * std::numbers::pi * 329.63 * t))) : 0.f;
            }
            // The 4x full-scale attack bypasses the wet limiter on the dry path.
            const auto dry = left;
            wetChain.process (io, 2, wet, 2, 127, patch.settings);
            chain.process (io, 2, io, 2, 127, patch.settings);
            for (int ch = 0; ch < 2; ++ch)
                for (int j = 0; j < 127; ++j)
                {
                    bounded &= std::abs (wet[ch][j]) <= .944061f;
                    const float expected = std::lerp (dry[j], wet[ch][j], mix);
                    bounded &= std::abs (io[ch][j] - expected) < 1e-6f;
                    audible |= wet[ch][j] != 0;
                }
        }
        expect (bounded && audible, patch.name);
    }
}

void testStaccatoAttack()
{
    const auto preset = staccatoPatch();
    for (const int rate : { 44100, 48000, 96000 })
    {
        softlotus::EffectChain dsp;
        // Sustain the note through both delay taps and several modulation peaks.
        for (const int hz : { 110, 220 })
        {
            dsp.reset (rate, preset.settings, true, preset.fx);
            std::vector<float> left (rate), right (rate);
            for (int i = 0; i < rate; ++i)
                left[i] = right[i] = 0.89f * std::sin (2 * std::numbers::pi * hz * i / rate);
            float* channels[] { left.data(), right.data() };
            dsp.process (channels, 2, channels, 2, rate, preset.settings);
            for (const auto* channel : channels)
            {
                float peak = 0;
                for (int i = 0; i < rate; ++i)
                    peak = std::max (peak, std::abs (channel[i]));
                expect (peak > 0.25f && peak < 0.82f, "Staccato Vibe peak outside expected range");
            }
        }
    }
}
}

void runFactoryTests()
{
    testFactoryTransitions();
    testDelayedPresetTransitions();
    testFactoryHeadroom();
    testStaccatoAttack();
}
