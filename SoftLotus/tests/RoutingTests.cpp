#include "TestSupport.h"

namespace
{
void testReverbFirst()
{
    using namespace softlotus::effects;
    auto fx = defaultFXParameters();
    fx[compOn] = fx[eqOn] = fx[symOn] = 0;
    fx[reverbFirst] = 1;
    fx[delayMix] = 100;
    fx[delayRight] = 10;
    fx[delayPan] = 50;
    auto params = softlotus::defaultParameters();
    params[softlotus::feedback] = 0;
    const auto render = [&] (bool echo) {
        fx[delayOn] = echo ? 1 : 0;
        softlotus::EffectChain chain;
        chain.reset (48000, params, true, fx);
        std::array<std::array<float, 4800>, 2> out {};
        out[0][0] = out[1][0] = 0.1f;
        float* io[] { out[0].data(), out[1].data() };
        chain.process (io, 2, io, 2, 4800, params);
        return out;
    };
    const auto hall = render (false), echoes = render (true);
    expect (std::any_of (echoes[1].begin(), echoes[1].end(), [] (float x) { return x != 0; }),
            "Reverb before delay lost the tail");
    for (int i = 0; i < 4800; ++i)
        expect (echoes[0][i] == 0 && echoes[1][i] == (i < 480 ? 0 : hall[1][i - 480]),
                "The final delay must shift and pan the entire reverb return");
}

void testParallelPrograms()
{
    using namespace softlotus::effects;
    const auto& prism = softlotus::factoryPresets[3].fx;
    expect (prism[outputMix] == 45 && prism[symDepth] == 72 && prism[symSpeed] == .9f, "Prism Drift mismatch");
    const auto& warm = softlotus::factoryPresets[4].fx;
    const auto& hall = softlotus::factoryPresets[5].fx;
    expect (warm[compThreshold] + warm[thresholdTrim] == -4 && !warm[compInfiniteRatio]
            && warm[compRatio] == 4 && warm[compAttack] == 9
            && warm[modPre] && !warm[delayOn] && warm[reverbDelay] == 108
            && warm[reverbMix] == 100 && warm[outputMix] == 55, "Velvet Haze mismatch");
    expect (hall[parallelOn] && hall[modPre] && hall[delayPan] == 6 && hall[reverbShare] == 72
            && hall[parallelMix] == 100 && hall[reverbDelay] == 30 && hall[outputMix] == 45, "Crystal Rain mismatch");

    // Isolate the two wet returns and check their sum against an independent mix.
    for (int rate : { 48000, 96000 })
    {
        auto fx = hall;
        fx[outputMix] = 100;
        fx[modPre] = 0;
        fx[compOn] = fx[eqOn] = fx[symOn] = fx[parallelLevel] = 0;
        fx[delayLeft] = fx[delayRight] = 10;
        fx[delaySync] = 0;
        fx[delayPan] = 6;
        fx[reverbDelay] = 15;
        const auto render = [&] (float share, float mix) {
            fx[reverbShare] = share;
            fx[parallelMix] = mix;
            const auto params = softlotus::factoryPresets[5].settings;
            softlotus::IsolatedEffects chain;
            chain.reset (rate, params, true, fx);
            std::array<std::vector<float>, 2> output;
            for (auto& channel : output)
            {
                channel.resize (rate / 8);
                channel.front() = 0.1f;
            }
            float* io[] { output[0].data(), output[1].data() };
            chain.process (io, 2, io, 2, rate / 8, params);
            return output;
        };
        const auto echo = render (0, 100), tail = render (100, 100), both = render (64, 59);
        expect (echo[0][0] == 0 && std::abs (echo[0][rate / 100] - 0.088f) < 1e-6f
                && std::abs (echo[1][rate / 100] - 0.1f) < 1e-6f, "R6 delay balance mismatch");
        expect (tail[0][rate * 15 / 1000] != 0, "Parallel reverb received the delayed signal");
        float error = 0;
        for (int ch = 0; ch < 2; ++ch)
            for (size_t i = 0; i < both[ch].size(); ++i)
            {
                const float wet = 0.36f * echo[ch][i] + 0.64f * tail[ch][i];
                const float expected = (i == 0 ? 0.041f : 0.f) + 0.59f * wet;
                error = std::max (error, std::abs (both[ch][i] - expected));
            }
        expect (error < 1e-6f, "R+D mix duplicated the dry path or changed return balance");
    }
}

void testParallelEditsInSerial()
{
    using namespace softlotus;
    using namespace softlotus::effects;
    auto params = defaultParameters();
    params[feedback] = 0;
    auto fx = defaultFXParameters();
    fx[compOn] = fx[eqOn] = fx[reverbOn] = fx[symMix] = fx[symLevel] = 0;
    fx[delayLeft] = fx[delayRight] = 30;
    fx[delayMix] = fx[parallelMix] = 100;
    fx[reverbShare] = 0;
    for (float modulation : { 0.f, 1.f })
    {
        fx[symOn] = modulation;
        const auto render = [&] (bool edit) {
            auto settings = fx;
            if (edit)
            {
                settings[delayOn] = settings[parallelMix] = 0;
                settings[reverbShare] = 100;
                settings[parallelLevel] = -30;
            }
            IsolatedEffects chain;
            chain.reset (48000, params, true, settings);
            std::array<float, 4800> input, left, right;
            for (size_t i = 0; i < input.size(); ++i)
                input[i] = .05f * std::sin (2 * std::numbers::pi * 440 * i / 48000);
            const float* source[] { input.data() };
            float* output[] { left.data(), right.data() };
            settings = fx;
            for (float parallel : { 0.f, 1.f })
            {
                settings[parallelOn] = parallel;
                chain.setFXParameters (settings);
                chain.process (source, 1, output, 2, 4800, params);
            }
            return left;
        };
        expect (render (true) == render (false), "Serial edits left stale controls in the parallel fade");
    }
}

void testRouteChanges()
{
    using namespace softlotus::effects;
    auto fx = defaultFXParameters();
    fx[symDepth] = 0; // Isolate direct gain from the interference detector.
    fx[compOn] = fx[eqOn] = fx[delayOn] = fx[reverbOn] = fx[symLevel] = 0;
    fx[symMix] = 75;
    fx[modPre] = 1;
    const auto parameters = softlotus::defaultParameters();
    softlotus::IsolatedEffects chain;
    chain.reset (48000, parameters, true, fx);
    std::array<float, 128> left {}, right {};
    float* io[] { left.data(), right.data() };
    const auto run = [&] (float input) {
        left.fill (input);
        right.fill (input);
        chain.process (io, 2, io, 2, 128, parameters);
    };
    for (int i = 0; i < 20; ++i) run (0.2f);
    fx[modPre] = 0;
    chain.setFXParameters (fx);
    for (int i = 0; i < 40; ++i) run (i < 10 ? 0.2f : 0);
    fx[modPre] = 1;
    chain.setFXParameters (fx);
    for (int i = 0; i < 40; ++i)
    {
        run (0);
        expect (left == std::array<float, 128> {} && left == right, "Routing replayed stale samples");
    }
    run (0.2f);
    expect (std::abs (left[0] - 0.05f) < 1e-6f, "Routing did not return to Symphonic");

    // Keep the modulation position unchanged as the two space stages
    // switch order. A step on the new send would appear about 8 ms later.
    fx[symMix] = 100;
    for (bool parallel : { false, true })
    {
        fx[reverbFirst] = fx[parallelOn] = 0;
        chain.reset (48000, parameters, true, fx);
        for (int i = 0; i < 20; ++i) run (.15f);
        fx[reverbFirst] = !parallel;
        fx[parallelOn] = parallel;
        chain.setFXParameters (fx);
        float last = left.back(), step = 0;
        for (int i = 0; i < 20; ++i)
        {
            run (.15f);
            for (float sample : left)
            {
                step = std::max (step, std::abs (sample - last));
                last = sample;
            }
        }
        expect (step < .001f, "Symphonic replayed an abrupt change after switching the space stages");
    }
}

void testRouteEchoHistory()
{
    using namespace softlotus;
    using namespace softlotus::effects;
    constexpr int rate = 48000, block = rate / 20;
    auto params = defaultParameters();
    params[feedback] = 0;
    const auto check = [&] (bool tiled, bool parallel, bool enabled, bool mixed, bool overwrite = false) {
        auto fx = defaultFXParameters();
        fx[compOn] = fx[eqOn] = fx[symMix] = fx[symLevel] = fx[reverbShare] = 0;
        fx[symOn] = tiled; // Select both processing paths with the same sound.
        fx[reverbFirst] = 1;
        fx[reverbOn] = enabled;
        fx[reverbMix] = mixed ? 100 : 0;
        fx[delayMix] = fx[parallelMix] = 100;
        fx[delayLeft] = fx[delayRight] = 250;
        IsolatedEffects chain;
        chain.reset (rate, params, true, fx);
        std::array<float, block * 6> left {}, right {};
        left[0] = right[0] = .1f;
        if (overwrite)
        {
            // Record a return, then replace the entire ring before the next attack.
            // With feedback the original return can survive multiple full rotations.
            float* io[] { left.data(), right.data() };
            chain.process (io, 2, io, 2, block, params);
            if (parallel) fx[reverbMix] = 0;
            else fx[reverbOn] = 0;
            chain.setFXParameters (fx);
            chain.process<float> (nullptr, 0, nullptr, 0, 13 * rate, params);
            left.fill (0);
            right.fill (0);
            left[0] = right[0] = .1f;
        }
        for (int i = 0; i < 6; ++i)
        {
            // A previous return remains unsafe even after the bypass fade.
            if (i == 1 && !overwrite) fx[reverbOn] = 0;
            if (i == 2)
            {
                fx[reverbFirst] = 0;
                fx[parallelOn] = parallel;
            }
            chain.setFXParameters (fx);
            float* io[] { &left[i * block], &right[i * block] };
            chain.process (io, 2, io, 2, block, params);
        }
        for (const auto* channel : { left.data(), right.data() })
        {
            if (enabled && mixed && (!overwrite || params[feedback] > 0))
                expect (std::all_of (channel + 5 * block, channel + 6 * block, [] (float x) { return x == 0; }),
                        "A stored reverb return survived a route change after bypass");
            else
                expect (channel[5 * block] == .1f, "A route change lost an independent echo");
        }
    };
    for (bool tiled : { false, true })
        for (bool parallel : { false, true })
            for (bool enabled : { false, true })
                for (bool mixed : { false, true })
                    check (tiled, parallel, enabled, mixed);
    check (false, false, true, true, true);
    check (true, true, true, true, true);
    params[feedback] = 92;
    check (false, false, true, true, true);
}

void testRouteFeedback()
{
    using namespace softlotus;
    using namespace softlotus::effects;
    constexpr int rate = 48000, interval = rate / 4;
    for (int scenario = 0; scenario < 4; ++scenario)
    {
        auto patch = factoryPresets.front();
        auto& fx = patch.fx;
        if (scenario)
        {
            // No user feedback. A return recorded after Reverb used to
            // re-enter that same tank when the two stages traded places.
            fx[compOn] = fx[eqOn] = fx[delaySync] = 0;
            fx[symOn] = scenario == 3;
            patch.settings[feedback] = 0;
            fx[delayMix] = 100;
            fx[delayLeft] = fx[delayRight] = 250;
            fx[delayLevel] = fx[reverbLevel] = 6;
        }
        EffectChain chain;
        chain.reset (rate, patch.settings, true, fx);
        std::array<float, 256> left {}, right {};
        float* io[] { left.data(), right.data() };
        float early = 0, late = 0, fresh = 0;
        for (int step = 0; step < 44; ++step)
        {
            fx[reverbFirst] = step < 40 && step % 2;
            fx[parallelOn] = scenario >= 2 && step < 40 && step % 4 == 2;
            if (scenario == 3) fx[modPre] = (step / 3) % 2;
            chain.setFXParameters (fx);
            for (int pos = 0; pos < interval; pos += 256)
            {
                left.fill (0);
                right.fill (0);
                if (!pos && (step == 0 || step == 40)) left[0] = right[0] = .1f;
                const int frames = std::min (256, interval - pos);
                chain.process (io, 2, io, 2, frames, patch.settings);
                auto& peak = step < 20 ? early : step < 40 ? late : fresh;
                for (int i = 0; i < frames; ++i)
                    peak = std::max ({ peak, std::abs (left[i]), std::abs (right[i]) });
            }
        }
        expect (early > 1e-5f && late < 1e-5f, "Routing recirculated a fading tail");
        expect (fresh > 1e-5f, "Repeated route changes muted subsequent input");
    }

    // Simulate an internal overflow at the stereo send. Check the wet
    // return directly, before the output limiter and sample sanitation.
    IsolatedEffects stages;
    auto fx = defaultFXParameters();
    fx[reverbDelay] = 0;
    stages.reset (rate, defaultParameters(), true, fx);
    bool finite = true;
    float fresh = 0;
    for (int i = 0; i < rate; ++i)
    {
        const float hit = i == 0 ? std::numeric_limits<float>::max() : i == rate / 2 ? .1f : 0.f;
        for (float sample : stages.tankReturn (hit))
        {
            finite &= std::isfinite (sample);
            if (i > rate / 2) fresh = std::max (fresh, std::abs (sample));
        }
    }
    expect (finite && fresh > 1e-5f, "Reverb failed to recover from an internal overflow");
}
}

void runRoutingTests()
{
    testReverbFirst();
    testParallelPrograms();
    testParallelEditsInSerial();
    testRouteChanges();
    testRouteEchoHistory();
    testRouteFeedback();
}
