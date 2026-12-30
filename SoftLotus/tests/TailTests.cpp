#include "TestSupport.h"
#include "../dsp/Tail.h"

namespace
{
void testTail()
{
    using namespace softlotus;
    for (double rate : { 0., -1., std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN() })
        expect (tailSamples (rate, defaultParameters(), effects::defaultFXParameters()) == 0,
                "Invalid host sample rate should have no tail");
    using namespace softlotus::effects;
    for (int rate : { 44100, 48000, 96000 })
    {
        auto params = defaultParameters();
        auto fx = defaultFXParameters();
        const auto tail = [&] { return tailSamples (rate, params, fx); };
        fx[outputMix] = 0;
        expect (tail() == 0, "Dry output should have no tail");
        fx[outputMix] = 100;
        fx[eqOn] = fx[symOn] = fx[delayOn] = fx[reverbOn] = 0;
        expect (tail() == rate / 10, "Compressor lost the filter margin");
        fx[compOn] = 0;
        expect (tail() == rate / 10, "Bypass lost the emphasis filter margin");
        params[preDelay] = 100;
        fx[delayOn] = 1;
        params[feedback] = 0;
        expect (tail() == rate * 58 / 100, "First echo or chain predelay missing");
        params[feedback] = 100;
        fx[delayLeft] = fx[delayRight] = 1000;
        const int echoes = tail();
        params[feedback] = 92;
        expect (echoes == tail() && echoes > 120 * rate, "Delay feedback cap or long tail incorrect");
        fx[reverbOn] = 1;
        fx[reverbDelay] = 300;
        params[decay] = 40;
        const int serial = tail();
        fx[reverbFirst] = 1;
        expect (tail() == serial && serial > echoes + 60 * rate, "Serial tail must include both stages");
        fx[parallelOn] = 1;
        expect (tail() == echoes, "Parallel tail should follow the longer branch");
        fx[reverbShare] = 100;
        // Include the resonance allowance, both pre-delays and filter margin.
        constexpr double reverbSeconds = (1.5 * 40 + .25) * (1. + 24. / 90.) + .3 + .1 + .1;
        expect (std::abs (tail() - reverbSeconds * rate) <= 1, "Muted delay should not extend the reverb");
    }

    // The longest synced taps can exceed a signed sample count at high rates.
    auto fx = defaultFXParameters();
    fx[delaySync] = 1;
    fx[delayLeftNote] = fx[delayRightNote] = 1;
    fx[delayLevel] = fx[reverbLevel] = fx[symLevel] = 30;
    const Parameters params { 40, 120, 100 };
    expect (tailSamples (384000, params, fx, 30) > 1000000000, "Long tail wrapped at high rate");
    expect (tailSamples (768000, params, fx, 30) == std::numeric_limits<int>::max(),
            "Unrepresentable tail should saturate");
}

void testDownstreamTailGain()
{
    using namespace softlotus;
    using namespace softlotus::effects;
    auto params = defaultParameters();
    params[feedback] = 50;
    auto fx = defaultFXParameters();
    fx[reverbOn] = 0;
    fx[delayLeft] = fx[delayRight] = 250;
    fx[delayMix] = 50; // Isolate downstream gain from the shelf's peak allowance.
    fx[symLevel] = fx[symMix] = 0;
    const auto tail = [&] { return tailSamples (48000, params, fx); };
    const int plain = tail();
    fx[symMix] = 100;
    expect (tail() > plain, "Coherent Symphonic voices did not extend the echo estimate");
    fx[symMix] = 0;
    fx[symLevel] = 30;
    const int post = tail();
    expect (post > plain, "Post-delay Symphonic gain did not extend the echo estimate");
    fx[modPre] = 1;
    expect (tail() == post, "Symphonic between Delay and Reverb lost the boost");
    fx[reverbFirst] = 1;
    expect (tail() == plain, "Symphonic before Delay counted as a downstream gain");
    fx[parallelOn] = 1;
    fx[parallelLevel] = 6;
    expect (tail() > plain && tail() < post, "Parallel gain missing or includes upstream Symphonic");
    fx[modPre] = 0;
    expect (tail() > post, "Parallel and Symphonic gain did not combine");
    fx[symOn] = 0;
    fx[parallelOn] = 0;
    fx[reverbOn] = 1;
    fx[reverbMix] = 0;
    fx[reverbLevel] = 30;
    expect (tail() == plain, "Upstream reverb gain affected the delay estimate");
    fx[reverbFirst] = 0;
    expect (tail() == post, "Serial reverb gain ignored on direct signal");

    fx[reverbMix] = 100;
    fx[reverbLevel] = 0;
    fx[delayMix] = 0;
    const int hall = tail();
    fx[delayLevel] = 30;
    const int boosted = tail();
    expect (boosted > hall, "Upstream delay gain missing from the reverb estimate");
    fx[reverbFirst] = 1;
    expect (tail() == boosted, "Serial delay gain ignored on the reverb return");
    fx[parallelOn] = 1;
    fx[parallelLevel] = 0;
    expect (tail() == hall, "Delay gain leaked across parallel branches");
    fx[parallelLevel] = 6;
    expect (tail() > hall, "Parallel gain ignored on the reverb return");
    fx[parallelLevel] = 0;
    fx[symOn] = 1;
    expect (tail() == boosted, "Post-reverb Symphonic gain missing");
    fx[modPre] = 1;
    expect (tail() == boosted, "Pre-reverb Symphonic gain missing");
    fx[symOn] = 0;
    fx[eqLow] = fx[eqMid] = fx[eqHigh] = 15;
    expect (tail() > boosted, "EQ boosts missing from the reverb send");
    fx[eqOn] = 0;
    expect (tail() < hall, "Bypassed EQ extended the reverb");
}

void testReportedTails()
{
    using namespace softlotus;
    using namespace softlotus::effects;
    for (int rate : { 44100, 48000, 96000 })
    {
        auto params = defaultParameters();
        auto fx = defaultFXParameters();
        fx[compOn] = fx[eqOn] = fx[delayOn] = fx[symOn] = 0;
        const auto check = [&] (int duration, int hz, const char* failure) {
            EffectChain chain;
            chain.reset (rate, params, true, fx);
            const int end = duration + tailSamples (rate, params, fx);
            const int frames = end + rate;
            std::vector<float> left (frames), right (frames);
            for (int i = 0; i < duration; ++i)
                left[i] = right[i] = .4f * std::sin (2 * std::numbers::pi * hz * i / rate);
            float* io[] { left.data(), right.data() };
            chain.process (io, 2, io, 2, frames, params);
            float peak = 0;
            for (int i = end; i < frames; ++i)
                peak = std::max ({ peak, std::abs (left[i]), std::abs (right[i]) });
            expect (peak < decibels (-90), failure);
        };
        // Sustained notes excite the fixed diffusers more strongly than an impulse.
        params[decay] = .3f;
        for (float level : { 0.f, 12.f, 30.f })
        {
            fx[reverbLevel] = level;
            check (rate, 110, "Host tail would truncate a short reverb");
        }
        params[decay] = 1;
        fx[reverbLevel] = 30;
        check (rate, 880, "Host tail would truncate a boosted reverb");

        // Narrow resonances in the tank take longer to decay than a broadband
        // impulse. Exercise both a long tail and a boosted return.
        params[decay] = 8;
        fx[reverbLevel] = 0;
        check (2 * rate, 1346, "Host tail would truncate a sustained reverb resonance");
        params[decay] = 3.4f;
        fx[reverbLevel] = 30;
        check (2 * rate, 1395, "Host tail would truncate a boosted reverb resonance");

        params[feedback] = 50;
        fx[reverbOn] = 0;
        fx[delayOn] = 1;
        fx[delayMix] = 100;
        fx[delayLeft] = fx[delayRight] = 250;
        for (float level : { 0.f, 12.f, 30.f })
        {
            fx[delayLevel] = level;
            check (rate / 5, 880, "Host tail would truncate a boosted delay");
        }
        fx[delayLevel] = 0;
        fx[compOn] = 1;
        fx[compRatio] = 1;
        fx[compLevel] = 30;
        check (rate / 5, 220, "Host tail would truncate a feedback shelf transient");
        fx[compOn] = 0;
        fx[symOn] = 1;
        fx[symLevel] = 30;
        check (rate / 5, 880, "Host tail would truncate echoes boosted by Symphonic");
        fx[compOn] = 1;
        fx[compRatio] = 1;
        fx[compLevel] = 15;
        fx[symLevel] = 0;
        fx[symMix] = 100;
        check (rate / 5, 880, "Host tail would truncate the sum of two Symphonic voices");
        fx[compOn] = 0;
        fx[symLevel] = 30;
        fx[symMix] = fxSpecs[symMix].defaultValue;
        fx[delayOn] = 0;
        fx[reverbOn] = 1;
        params[decay] = .3f;
        check (rate, 110, "Host tail would truncate diffusers after two level boosts");
        fx[symOn] = 0;
        fx[compOn] = fx[eqOn] = 1;
        fx[compRatio] = 1;
        fx[compLevel] = fx[eqLevel] = 30;
        check (rate, 110, "Host tail would truncate reverb after compressor and EQ boosts");
        fx[reverbOn] = fx[eqOn] = 0;
        check (rate, 110, "Host tail would truncate compressor filter ringing");
        fx[eqOn] = fx[delayOn] = fx[reverbOn] = fx[symOn] = 1;
        fx[eqFrequency] = 100;
        fx[eqLow] = fx[eqMid] = fx[eqHigh] = 15;
        fx[delayMix] = fx[reverbMix] = fx[symMix] = 0;
        fx[delayLevel] = 30;
        check (rate, 100, "Host tail would truncate the boosted low-frequency EQ band");
    }
}

void testTailTransitions()
{
    using namespace softlotus;
    using namespace softlotus::effects;
    constexpr int frames = 480;
    auto params = defaultParameters();
    auto fx = defaultFXParameters();
    fx[delaySync] = 1;
    EffectChain chain;
    chain.reset (48000, params, true, fx);
    const auto advance = [&] (int count) {
        std::array<float, frames> left {}, right {};
        float* io[] { left.data(), right.data() };
        for (int i = 0; i < count; ++i) chain.process (io, 2, io, 2, frames, params);
    };
    advance (1);
    chain.setFXParameters (fx, 60);
    advance (1);
    chain.setFXParameters (fx, 90);
    advance (2);
    expect (chain.tailTransitioning(), "Queued echo taps could sleep between two crossfades");
    advance (3);
    expect (!chain.tailTransitioning(), "Settled echo taps kept the host awake");
    fx[parallelOn] = 1;
    chain.setFXParameters (fx, 90);
    advance (4);
    fx[reverbShare] = 0;
    chain.setFXParameters (fx, 90);
    advance (1);
    expect (chain.tailTransitioning(), "Parallel routing could sleep before fading out Reverb");
    advance (2);
    fx[reverbMix] = 0;
    chain.setFXParameters (fx, 90);
    expect (!chain.tailTransitioning(), "An inaudible parallel return kept the host awake");
    fx[delayOn] = 0;
    chain.setFXParameters (fx, 90);
    advance (3);
    chain.setFXParameters (fx, 120);
    expect (!chain.tailTransitioning(), "A bypassed delay followed tempo changes while asleep");
    fx[outputMix] = 0;
    chain.setFXParameters (fx);
    advance (3);
    fx[delayOn] = 1;
    chain.setFXParameters (fx);
    expect (!chain.tailTransitioning(), "Delay automation kept fully dry output awake");
}
}

void runTailTests()
{
    testTail();
    testDownstreamTailGain();
    testReportedTails();
    testTailTransitions();
}
