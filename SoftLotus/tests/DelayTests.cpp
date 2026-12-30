#include "TestSupport.h"

namespace
{
void testDelayHistory()
{
    using namespace softlotus;
    using namespace softlotus::effects;
    constexpr int rate = 48000, blockMs = 10, block = rate * blockMs / 1000;
    for (bool parallel : { false, true })
        for (bool longTap : { false, true })
        {
            auto params = defaultParameters();
            auto fx = defaultFXParameters();
            params[feedback] = 0;
            fx[compOn] = fx[eqOn] = fx[symMix] = fx[symLevel] = fx[reverbShare] = 0;
            fx[symOn] = parallel; // Also exercise tiled processing.
            fx[reverbFirst] = fx[delaySync] = 1;
            fx[delayMix] = fx[parallelMix] = 100;
            fx[delayRightNote] = 9;
            fx[delayLeftNote] = longTap ? 1 : 9;
            double tempo = longTap ? 30 : 120;
            EffectChain chain;
            chain.reset (rate, params, true, fx, tempo);

            std::array<float, block> left {}, right {};
            float* io[] { left.data(), right.data() };
            for (int ms = 0; ms <= 14250; ms += blockMs)
            {
                left.fill (0);
                right.fill (0);
                if (ms == 0 || ms == 3000 || ms == 14000)
                    left[0] = right[0] = .1f;
                if (ms == 50)
                {
                    if (parallel) fx[reverbMix] = 0;
                    else fx[reverbOn] = 0;
                }
                // At 2 s, all short taps and their feedback filters are clean.
                // Feedback from the dry attack at 3 s must not renew wet history.
                if (ms == 2000 && !longTap) params[feedback] = 50;
                if (ms == 12000 && longTap)
                {
                    // Only the fading left head reads the original wet return.
                    tempo = 120;
                    fx[delayLeftNote] = 9;
                }
                // Wait until that head is silent. Only the feedback filter
                // can still copy its wet history into the opposite channel.
                if (ms == 12030 && longTap) params[feedback] = 50;
                if (ms == 14100)
                {
                    fx[reverbFirst] = 0;
                    fx[parallelOn] = parallel;
                }
                chain.setFXParameters (fx, tempo);
                chain.process (io, 2, io, 2, block, params);
            }
            // The attack at 14 s would first repeat 250 ms later.
            for (const auto* channel : io)
                if (longTap)
                    expect (std::abs (channel[0]) < .0001f, "A retimed wet repeat survived a route change");
                else
                    expect (channel[0] > .09f, "Dry feedback falsely renewed an expired reverb return");
        }
}

void testDelayBypassHistory()
{
    using namespace softlotus::effects;
    auto parameters = softlotus::defaultParameters();
    parameters[softlotus::feedback] = 0;
    auto fx = defaultFXParameters();
    fx[compOn] = fx[eqOn] = fx[reverbOn] = fx[symOn] = 0;
    fx[delayLeft] = fx[delayRight] = 250;
    fx[delayMix] = 100;
    for (int silence : { 2400, 96000 })
    {
        softlotus::IsolatedEffects chain;
        fx[delayOn] = 1;
        chain.reset (48000, parameters, true, fx);
        const auto render = [&] (int frames, float impulse) {
            std::vector<float> left (frames), right (frames);
            left.front() = right.front() = impulse;
            float* audio[] { left.data(), right.data() };
            chain.process (audio, 2, audio, 2, frames, parameters);
            return left;
        };
        render (4800, .5f);
        fx[delayOn] = 0;
        chain.setFXParameters (fx);
        render (silence, 0);
        fx[delayOn] = 1;
        chain.setFXParameters (fx);
        const auto opening = render (1440, 0);
        expect (std::all_of (opening.begin(), opening.end(), [] (float x) { return x == 0; }),
                "Delay leaked audio while fading in");
        auto echoes = render (24000, .25f);
        expect (echoes[12000] == .25f, "New impulse missing after delay bypass");
        echoes[12000] = 0;
        expect (std::all_of (echoes.begin(), echoes.end(), [] (float x) { return x == 0; }),
                "Bypassed delay replayed old audio");
    }
}

void testDelaySync()
{
    using namespace softlotus::effects;
    auto parameters = softlotus::defaultParameters();
    parameters[softlotus::feedback] = 0;
    auto fx = defaultFXParameters();
    fx[compOn] = fx[eqOn] = fx[reverbOn] = fx[symOn] = 0;
    fx[delayMix] = 100;
    fx[delaySync] = 1;
    softlotus::IsolatedEffects chain;
    chain.reset (48000, parameters, true, fx, 90);
    const auto impulse = [&] (int l, int r) {
        const int length = std::max (l, r) + 1;
        std::vector<float> left (length), right (length);
        left[0] = right[0] = .25f;
        float* audio[] { left.data(), right.data() };
        chain.process (audio, 2, audio, 2, length, parameters);
        expect (left[l] == .25f && right[r] == .25f, "Delay taps missed expected sample positions");
    };
    impulse (16000, 24000);
    chain.setFXParameters (fx, 120);
    impulse (12000, 18000);
    fx[delayLeftNote] = 1; // Dotted whole.
    fx[delayRightNote] = 11; // Eighth triplet.
    chain.setFXParameters (fx, 120);
    impulse (144000, 8000);
    fx[delaySync] = 0;
    chain.setFXParameters (fx, 60);
    impulse (12000, 18240);
    fx[delaySync] = 1;
    fx[delayLeftNote] = fx[delayRightNote] = 17;
    chain.reset (48000, parameters, true, fx);
    chain.setFXParameters (fx, 200);
    impulse (1200, 1200);
    expect (noteMilliseconds (1, 10) == 12000 && noteMilliseconds (9, 0) == 250
            && noteMilliseconds (10, NAN) == 375, "Unexpected delay limit or tempo fallback");
}

void testTimeCrossfade()
{
    using namespace softlotus::effects;
    for (int mode : { 0, 1, 2 })
    {
        auto parameters = softlotus::defaultParameters();
        parameters[softlotus::feedback] = 0;
        auto fx = defaultFXParameters();
        fx[compOn] = fx[eqOn] = fx[reverbOn] = fx[symOn] = 0;
        const bool chainDelay = mode == 1;
        fx[delaySync] = mode == 2;
        fx[delayLeftNote] = fx[delayRightNote] = 17; // 1/32T, 25 ms at 200 BPM.
        fx[delayOn] = chainDelay ? 0 : 1;
        fx[delayMix] = 100;
        fx[delayLeft] = fx[delayRight] = 1;
        softlotus::IsolatedEffects chain;
        chain.reset (48000, parameters, true, fx, 200);
        std::array<float, 1440> left, right;
        float* audio[] { left.data(), right.data() };
        const auto run = [&] {
            left.fill (.25f);
            right.fill (.25f);
            chain.process (audio, 2, audio, 2, 1440, parameters);
        };
        run();
        // The new tap initially reads silence. A sweeping head would jump
        // when it passes the start of the recorded constant signal.
        if (chainDelay) parameters[softlotus::preDelay] = 100;
        else if (mode == 0) fx[delayLeft] = fx[delayRight] = 100;
        chain.setFXParameters (fx, 50);
        run();
        expect (left.front() > .249f && std::abs (left[719] - .125f) < .0001f
                && left.back() == 0 && left == right, "Delay time change did not crossfade fixed taps");
    }
}

void testStereoEchoTiming()
{
    for (const double rate : { 44100.0, 96000.0 })
    {
        const auto frames = static_cast<int> (0.65 * rate);
        auto render = [&] (float feedback, float rightInput, float leftDelay = 250.0f)
        {
            softlotus::EffectChain dsp;
            auto parameters = softlotus::factoryPresets.front().settings;
            parameters[softlotus::preDelay] = 0.0f;
            parameters[softlotus::feedback] = feedback;
            dsp.reset (rate, parameters);
            std::vector<float> left (frames), right (frames);
            // Opposite inputs cancel in the mono-driven reverb until the
            // separate left and right echo taps arrive.
            float* channels[] { left.data(), right.data() };
            dsp.process (channels, 2, channels, 2, 1, parameters);
            auto fx = softlotus::effects::defaultFXParameters();
            fx[softlotus::effects::delayLeft] = leftDelay;
            dsp.setFXParameters (fx);
            std::fill (left.begin(), left.end(), 0.0f);
            std::fill (right.begin(), right.end(), 0.0f);
            left.front() = 0.5f;
            right.front() = rightInput;
            dsp.process (channels, 2, channels, 2, frames, parameters);
            return left;
        };
        // The parallel all-pass cascade has a direct term, so the first
        // nonzero reverb sample coincides with the echo tap.
        const auto left = render (36.0f, -0.5f);
        const auto first = std::find_if (left.begin(), left.end(), [] (float v) { return std::abs (v) > 1.0e-8f; });
        expect (first - left.begin() == std::lround (0.250 * rate), "First echo time changed with sample rate");

        const auto moved = render (36.0f, -0.5f, 123.0f);
        const auto movedFirst = std::find_if (moved.begin(), moved.end(), [] (float v) { return std::abs (v) > 1.0e-8f; });
        expect (movedFirst - moved.begin() == std::lround (0.123 * rate),
                "Changing delay time did not update the echo tap");

        const auto singlePass = render (0.0f, 0.5f);
        const auto repeating = render (72.0f, 0.5f);
        const auto divergence = std::mismatch (singlePass.begin(), singlePass.end(), repeating.begin());
        const auto expected = std::lround (0.250 * rate) + std::lround (0.380 * rate);
        expect (divergence.first - singlePass.begin() == expected, "Cross-feedback return time changed");
    }
}

double delayRepeatEnergyRatio (int frequency, int rate = 48000)
{
    using namespace softlotus::effects;
    const int pulse = rate / 50;
    const int frames = 3 * rate;
    const auto& preset = softlotus::factoryPresets.front();
    auto fx = preset.fx;
    fx[delaySync] = 0;
    fx[compOn] = fx[eqOn] = fx[reverbOn] = fx[symOn] = 0.0f;
    softlotus::EffectChain dsp;
    dsp.reset (rate, preset.settings, true, fx);

    std::vector<float> left (frames), right (frames);
    for (int i = 0; i < pulse; ++i)
    {
        const auto window = 0.5 * (1.0 - std::cos (2 * std::numbers::pi * i / (pulse - 1)));
        left[i] = static_cast<float> (0.02 * window * std::sin (2 * std::numbers::pi * frequency * i / rate));
    }
    float* channels[] { left.data(), right.data() };
    dsp.process (channels, 2, channels, 2, frames, preset.settings);
    const auto energy = [&] (int milliseconds) {
        double sum = 0;
        const int start = rate * milliseconds / 1000;
        for (int i = start; i < start + 3 * pulse / 2; ++i)
            sum += left[i] * left[i];
        return sum;
    };

    // Four cross-feed round trips after the initial left echo.
    const auto first = energy (250);
    const auto ninth = energy (250 + 4 * (380 + 250));
    expect (first > 0, "Missing first delay tap");
    return ninth / first;
}

void testDelayRepeatSustain()
{
    const auto lowE = delayRepeatEnergyRatio (82);
    expect (lowE >= 0.035 * 0.035 && lowE <= 0.05 * 0.05,
            "Delay feedback should gently thin out low E repeats");
    for (int rate : { 44100, 48000, 96000 })
    {
        const auto g = delayRepeatEnergyRatio (196, rate);
        expect (g >= 0.057 * 0.057 && g <= 0.0595 * 0.0595,
                "Delay feedback should gently reduce G3 buildup");
        const auto a = delayRepeatEnergyRatio (220, rate);
        expect (a >= 0.06 * 0.06 && a <= 0.09 * 0.09,
                "Soft Lotus delay lost its calibrated low-note repeat level");
    }
    const auto treble = delayRepeatEnergyRatio (6000);
    expect (treble >= 0.055 * 0.055 && treble <= 0.07 * 0.07,
            "Delay feedback should retain treble with mild roll-off across repeats");
}

void testChainDelayRange()
{
    using namespace softlotus::effects;
    auto params = softlotus::defaultParameters();
    params[softlotus::preDelay] = 120;
    auto fx = defaultFXParameters();
    fx[compOn] = fx[eqOn] = fx[delayOn] = fx[reverbOn] = fx[symOn] = 0;
    softlotus::IsolatedEffects chain;
    // At high rates a fixed 64k ring would silently shorten the maximum delay.
    for (int rate : { 768000, 48000 })
    {
        chain.reset (rate, params, true, fx);
        const int offset = rate * 120 / 1000;
        std::vector<float> mono (offset + 64);
        mono[0] = .1f;
        float* io[] { mono.data() };
        chain.process (io, 1, io, 1, static_cast<int> (mono.size()), params);
        const auto first = std::find_if (mono.begin(), mono.end(), [] (float v) { return std::abs (v) > .001f; });
        expect (first == mono.begin() + offset, "Chain pre-delay cannot reach 120 ms at this rate");
    }
}

void testWetTapRetarget()
{
    using namespace softlotus::effects;
    const auto params = softlotus::defaultParameters();
    auto fx = defaultFXParameters();
    fx[delayOn] = fx[symOn] = fx[reverbDelay] = 0;
    fx[reverbOn] = 1;
    fx[reverbMix] = 100;
    softlotus::IsolatedEffects chain;
    chain.reset (48000, params, true, fx);
    const auto advance = [&] (float delay, int ms) {
        fx[reverbDelay] = delay;
        chain.setFXParameters (fx);
        chain.process<float> (nullptr, 0, nullptr, 0, ms * 48, params);
    };
    advance (30, 10);
    advance (60, 10);
    expect (chain.tailTransitioning(), "Wet tap fade ended too early");
    advance (30, 10);
    expect (!chain.tailTransitioning(), "Returning to the active tap must cancel a queued change");
    advance (60, 10);
    advance (90, 20);
    expect (chain.tailTransitioning(), "The latest wet tap was lost during a fade");
    advance (90, 30);
    expect (!chain.tailTransitioning(), "Wet tap did not settle on the latest target");
}

void testWetPreDelay()
{
    using namespace softlotus::effects;
    for (const int rate : { 48000, 96000 })
    {
        const auto render = [&] (FXParameters fx) {
            softlotus::IsolatedEffects dsp;
            dsp.reset (rate, softlotus::defaultParameters(), true, fx);
            std::vector<float> left (rate / 2), right (rate / 2);
            left[0] = right[0] = .25f;
            float* io[] { left.data(), right.data() };
            dsp.process (io, 2, io, 2, static_cast<int> (left.size()), softlotus::defaultParameters());
            for (const auto* channel : io)
                expect (std::all_of (channel, channel + left.size(), [] (float x) {
                    return std::isfinite (x) && std::abs (x) <= 0.944061f;
                }), "Unsafe reverb output");
            return left;
        };
        auto fx = defaultFXParameters();
        fx[delayOn] = 0;
        fx[compOn] = fx[eqOn] = fx[symOn] = fx[reverbLevel] = fx[reverbDelay] = 0;
        fx[reverbMix] = 100;
        const auto direct = render (fx);
        fx[reverbMix] = 50;
        for (int ms : { 30, 125, 335 })
        {
            fx[reverbDelay] = static_cast<float> (ms);
            const auto delayed = render (fx);
            const int offset = rate * ms / 1000;
            expect (delayed[0] == 0.125f && std::all_of (delayed.begin() + 1, delayed.begin() + offset,
                        [] (float v) { return v == 0; }), "Pre-delay shifted the direct signal");
            expect (direct[0] != 0 && std::abs (delayed[offset] - 0.5f * direct[0]) < 1e-7f,
                    "Incorrect wet pre-delay");
        }
    }
}
}

void runDelayTests()
{
    testDelayHistory();
    testDelayBypassHistory();
    testDelaySync();
    testTimeCrossfade();
    testStereoEchoTiming();
    testDelayRepeatSustain();
    testChainDelayRange();
    testWetTapRetarget();
    testWetPreDelay();
}
