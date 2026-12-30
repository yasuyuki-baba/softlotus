#include "TestSupport.h"

namespace
{
void testInfiniteCompressorRatio()
{
    using namespace softlotus::effects;
    constexpr int frames = 4096;
    const auto parameters = softlotus::defaultParameters();
    auto fx = defaultFXParameters();
    fx[eqOn] = fx[delayOn] = fx[reverbOn] = fx[symOn] = 0.0f;
    fx[compThreshold] = -20.0f;
    fx[compAttack] = 1.0f;
    fx[compLevel] = 0.0f;
    fx[compRatio] = 2.0f;
    fx[compInfiniteRatio] = 1.0f;
    const float threshold = decibels (fx[compThreshold]);
    softlotus::IsolatedEffects dsp;
    dsp.reset (48000, parameters, true, fx);

    std::array<float, frames> left, right, wetLeft, wetRight;
    const float* inputs[] { left.data(), right.data() };
    float* outputs[] { wetLeft.data(), wetRight.data() };
    const auto process = [&] (float level)
    {
        left.fill (level);
        right.fill (-0.5f * level);
        dsp.process (inputs, 2, outputs, 2, frames, parameters);
    };
    process (0.05f);
    expect (wetLeft.back() == 0.05f, "Infinite ratio reduced a signal below threshold");
    for (float level : { 0.25f, 0.8f })
    {
        process (level);
        expect (std::abs (wetLeft.back() - threshold) < 2e-6f
                    && std::abs (wetRight.back() + 0.5f * threshold) < 2e-6f,
                "Infinite ratio did not hold the settled envelope at threshold with linked stereo gain");
    }

    fx[compInfiniteRatio] = 0.0f;
    dsp.setFXParameters (fx);
    process (0.8f);
    expect (std::abs (wetLeft.back() - 0.8f * std::sqrt (threshold / 0.8f)) < 2e-6f,
            "Turning off infinite ratio did not restore the finite ratio");
}

void testChainEmphasis()
{
    using namespace softlotus::effects;
    const auto parameters = softlotus::defaultParameters();
    auto fx = defaultFXParameters();
    fx[compOn] = fx[eqOn] = fx[delayOn] = fx[reverbOn] = fx[symOn] = 0;
    softlotus::EffectChain chain;
    for (int rate : { 44100, 48000, 96000 })
    {
        // With all stages off the two shelves leave about -0.29 dB at 5 kHz.
        std::array<float, 256> left {}, right {};
        left[0] = .25f;
        float* audio[] { left.data(), right.data() };
        chain.reset (rate, parameters, true, fx);
        chain.process (audio, 2, audio, 2, 256, parameters);
        double dc = 0, real = 0, imag = 0;
        for (size_t i = 0; i < left.size(); ++i)
        {
            const double phase = 2 * std::numbers::pi * 5000 * i / rate;
            dc += left[i];
            real += left[i] * std::cos (phase);
            imag -= left[i] * std::sin (phase);
        }
        expect (std::abs (dc - .25) < 1e-6 && std::abs (std::hypot (real, imag) / dc - .967) < .001,
                "Processed path lost the paired emphasis response");
        expect (right == std::array<float, 256> {}, "Emphasis leaked between channels");
    }
}

void testDetectorEmphasis()
{
    using namespace softlotus::effects;
    const auto parameters = softlotus::defaultParameters();
    auto fx = defaultFXParameters();
    fx[eqOn] = fx[delayOn] = fx[reverbOn] = fx[symOn] = 0;
    fx[compThreshold] = -20;
    fx[compAttack] = 1;
    fx[compLevel] = 0;
    fx[compInfiniteRatio] = 1;
    softlotus::EffectChain chain;
    for (int rate : { 44100, 48000, 96000 })
    {
        // Both tones peak below threshold. Only the emphasized high tone should trigger gain reduction.
        for (int hz : { 250, 8000 })
        {
            chain.reset (rate, parameters, true, fx);
            std::vector<float> left (rate / 5, .04f), right (left.size());
            for (size_t i = 0; i < right.size(); ++i)
                right[i] = .08f * std::sin (2 * std::numbers::pi * hz * i / rate);
            float* audio[] { left.data(), right.data() };
            chain.process (audio, 2, audio, 2, static_cast<int> (left.size()), parameters);
            if (hz == 250)
                expect (std::abs (left.back() - .04f) < 1e-6f, "Low tone triggered detector emphasis");
            else
                expect (left.back() < .035f && left.back() > .02f, "High tone did not drive linked compression");
        }
    }
}

void testPeakLimiter()
{
    using namespace softlotus::effects;
    const auto parameters = softlotus::defaultParameters();
    auto fx = defaultFXParameters();
    fx[compOn] = fx[eqOn] = fx[delayOn] = fx[reverbOn] = fx[symOn] = 0;
    softlotus::IsolatedEffects dsp;
    for (int rate : { 44100, 48000, 96000 })
    {
        dsp.reset (rate, parameters, true, fx);
        std::array<float, 2> frame;
        float* channels[] { &frame[0], &frame[1] };
        const auto process = [&] (float left, float right) {
            frame = { left, right };
            dsp.process (channels, 2, channels, 2, 1, parameters);
        };
        process (0.6f, -0.3f);
        expect (frame[0] == 0.6f && frame[1] == -0.3f, "Limiter changed a quiet signal");
        process (0.75f, -3.0f);
        expect (frame[1] >= -0.944061f && frame[1] < -0.85f && frame[0] == -0.25f * frame[1],
                "Limiter failed to catch a right-channel peak with linked gain");
        process (0.5f, 0);
        const float held = frame[0];
        expect (held > 0 && held < 0.2f, "Limiter released immediately");
        for (int i = 1; i < rate / 10; ++i)
            process (0.5f, 0);
        expect (frame[0] > 0.42f && frame[0] < 0.48f, "Unexpected limiter recovery");
        dsp.reset (rate, parameters, true, fx);
        process (0.5f, 0);
        expect (frame[0] == 0.5f, "Limiter retained gain reduction after reset");
    }
}

void testOutputMix()
{
    using namespace softlotus::effects;
    constexpr int rate = 48000, rampFrames = 1440;
    const auto parameters = softlotus::defaultParameters();
    auto fx = defaultFXParameters();
    fx[compOn] = fx[eqOn] = fx[delayOn] = fx[reverbOn] = fx[symOn] = 0.0f;
    std::vector<double> left (rampFrames, .8123456789), right (rampFrames, -.7321456789);
    std::vector<double> leftWet (rampFrames), rightWet (rampFrames);
    const double* inputs[] { left.data(), right.data() };
    double* outputs[] { leftWet.data(), rightWet.data() };
    softlotus::EffectChain dsp;
    dsp.reset (rate, parameters, true, fx);
    dsp.process (inputs, 2, outputs, 2, rampFrames, parameters);
    const double wetLeft = leftWet.front(), wetRight = rightWet.front();

    fx[outputMix] = 50;
    dsp.reset (rate, parameters, true, fx);
    dsp.process (inputs, 2, outputs, 2, rampFrames, parameters);
    expect (leftWet.front() == std::lerp (left.front(), wetLeft, 0.5)
                && rightWet.front() == std::lerp (right.front(), wetRight, 0.5), "Output Mix is not a linear blend");

    fx[outputMix] = 0;
    dsp.setFXParameters (fx);
    dsp.process (inputs, 2, outputs, 2, rampFrames, parameters);
    expect (leftWet.front() < left.front() && rightWet.front() > right.front(), "Output Mix changed abruptly");
    expect (leftWet.back() == left.back() && rightWet.back() == right.back(), "Output Mix did not reach dry");

    dsp.reset (rate, parameters, true, fx);
    dsp.process (inputs, 2, outputs, 2, rampFrames, parameters);
    expect (leftWet == left && rightWet == right, "Zero Output Mix did not preserve the stereo dry signal");
}

void testEqResponse()
{
    using namespace softlotus::effects;
    const auto parameters = softlotus::defaultParameters();
    auto fx = defaultFXParameters();
    fx[compOn] = fx[delayOn] = fx[reverbOn] = fx[symOn] = 0.0f;
    fx[eqLow] = fx[eqHigh] = 0.0f;
    const auto measureGain = [&] (double hz, int rate = 48000) {
        const int frames = rate / 5;
        softlotus::IsolatedEffects dsp;
        dsp.reset (rate, parameters, true, fx);
        std::vector<float> input (frames), output (frames);
        for (int i = 0; i < frames; ++i)
            input[i] = static_cast<float> (0.002 * std::sin (2 * std::numbers::pi * hz * i / rate));
        const float* inputs[] { input.data() };
        float* outputs[] { output.data() };
        dsp.process (inputs, 1, outputs, 1, frames, parameters);

        double energyIn = 0, energyOut = 0;
        for (int i = frames / 2; i < frames; ++i)
        {
            energyIn += input[i] * input[i];
            energyOut += output[i] * output[i];
        }
        return 10 * std::log10 (energyOut / energyIn);
    };

    expect (std::abs (measureGain (1000) + 5.0) < 0.05, "Mid EQ must preserve the 1 kHz cut");
    expect (std::abs (measureGain (500) + 1.58) < 0.05, "Mid EQ bandwidth changed below center");
    expect (std::abs (measureGain (2000) + 1.58) < 0.05, "Mid EQ bandwidth changed above center");

    fx[eqMid] = 0;
    for (int rate : { 44100, 48000, 96000 })
        for (auto band : { eqLow, eqHigh })
        {
            const double corner = band == eqLow ? 280.6 : 6349.6;
            for (float db : { -10.f, 10.f })
            {
                fx[band] = db;
                expect (std::abs (measureGain (corner, rate) - db / 2) < 0.05, "Shelf midpoint changed");
                expect (std::abs (measureGain (band == eqLow ? 30 : 20000, rate)) > 8.,
                        "Shelf no longer reaches the intended band");
            }
            fx[band] = 0;
        }
}

// A slow sweep can retarget the 30 ms fade on every sample. At high rates,
// rounding that starting point to float moves the poles outside the unit circle.
void testLowFrequencySweep()
{
    using namespace softlotus;
    using namespace softlotus::effects;
    auto fx = defaultFXParameters();
    const auto params = defaultParameters();
    fx[compOn] = fx[delayOn] = fx[reverbOn] = fx[symOn] = 0;
    fx[eqLow] = fx[eqHigh] = 0;
    fx[eqFrequency] = 100;
    constexpr int block = 256;
    std::array<EffectChain::Automation, block> automation;
    std::array<float, block> left, right;
    float* io[] { left.data(), right.data() };
    EffectChain chain;
    for (int rate : { 48000, 88200, 96000, 192000 })
        for (int gain : { 6, 15 })
        {
            fx[eqMid] = static_cast<float> (gain);
            chain.reset (rate, params, true, fx);
            float peak = 0, tail = 0, second = 0;
            bool finite = true;
            for (int start = 0; start < rate * 2 + block; start += block)
            {
                for (int i = 0; i < block; ++i)
                {
                    const int frame = start + i;
                    automation[i] = { 100, 100.f + 100.f * frame / rate, params[decay], 120. };
                    left[i] = right[i] = (frame == rate / 10 || frame == rate * 2) ? .1f : 0.f;
                }
                chain.process (io, 2, io, 2, block, params, automation.data());
                for (const auto* channel : io)
                    for (int i = 0; i < block; ++i)
                    {
                        const int frame = start + i;
                        const float level = std::abs (channel[i]);
                        finite &= std::isfinite (level);
                        if (frame < rate / 5) peak = std::max (peak, level);
                        else if (frame < rate * 2) tail = std::max (tail, level);
                        else second = std::max (second, level);
                    }
            }
            expect (finite, "Mid EQ sweep produced a non-finite sample");
            expect (peak > .08f && peak < .13f && tail < .0001f,
                    "A low-frequency Mid EQ sweep amplified a single impulse during silence");
            expect (second > .08f && second < .13f, "Mid EQ sweep lost the next attack");
        }
}

void testEqRecovery()
{
    using namespace softlotus;
    using namespace softlotus::effects;
    auto fx = defaultFXParameters();
    fx[eqLow] = fx[eqMid] = fx[eqHigh] = 0;
    IsolatedEffects chain;
    chain.reset (96000, defaultParameters(), true, fx);
    expect (chain.eqRecovers(), "A non-finite EQ state persisted or affected the other channel");
}

void testEQRetarget()
{
    using namespace softlotus;
    using namespace softlotus::effects;
    const auto params = defaultParameters();
    auto fx = defaultFXParameters();
    fx[compOn] = fx[delayOn] = fx[reverbOn] = fx[symOn] = 0;
    IsolatedEffects automated;
    for (int rate : { 48000, 96000 })
    {
        automated.reset (rate, params, false, fx);
        // Sweep frequency while all the gain targets are still moving.
        fx[eqLow] = -fx[eqLow];
        fx[eqHigh] = 7 - fx[eqHigh];
        fx[eqMid] = -fx[eqMid];
        fx[eqLevel] = -4 - fx[eqLevel];
        for (int i = 0; i < 512; ++i)
        {
            fx[eqFrequency] = 100.f + 10.f * i;
            automated.setFXParameters (fx);
            automated.process<float> (nullptr, 0, nullptr, 0, 1, params);
        }
        automated.process<float> (nullptr, 0, nullptr, 0, rate / 25, params);
        IsolatedEffects reference;
        reference.reset (rate, params, false, fx);
        std::array<float, 128> actual {}, expected {};
        actual[0] = expected[0] = .05f;
        float* a[] { actual.data() };
        float* b[] { expected.data() };
        automated.process (a, 1, a, 1, 128, params);
        reference.process (b, 1, b, 1, 128, params);
        expect (actual == expected, "Frequency automation lost a pending EQ gain target");
    }
}
}

void runDynamicsTests()
{
    testInfiniteCompressorRatio();
    testChainEmphasis();
    testDetectorEmphasis();
    testPeakLimiter();
    testOutputMix();
    testEqResponse();
    testEQRetarget();
    testLowFrequencySweep();
    testEqRecovery();
}
