#include "TestSupport.h"

namespace
{
void testSymphonicResume()
{
    using namespace softlotus::effects;
    auto fx = defaultFXParameters();
    fx[compOn] = fx[eqOn] = fx[delayOn] = 0;
    fx[reverbMix] = 50;
    auto params = softlotus::defaultParameters();
    params[softlotus::decay] = .3f;
    softlotus::EffectChain chain;
    chain.reset (48000, params, true, fx);
    std::array<float, 128> left {}, right {};
    float* io[] { left.data(), right.data() };
    for (int block = 0; block < 1500; ++block)
    {
        if (block == 100 || block == 1300)
        {
            fx[symOn] = block != 100;
            chain.setFXParameters (fx);
        }
        for (int j = 0; j < 128; ++j)
            left[j] = right[j] = block < 108 ? .2f * std::sin (.4f * (block * 128 + j)) : 0.f;
        chain.process (io, 2, io, 2, 128, params);
        if (block >= 1299)
            for (auto channel : io)
                if (!std::all_of (channel, channel + 128, [] (float s) { return std::abs (s) < 1e-6f; }))
                {
                    expect (false, "Re-enabling Symphonic replayed old Symphonic audio");
                    return;
                }
    }
}

void testSerialSymphonic()
{
    using namespace softlotus::effects;
    const auto parameters = softlotus::defaultParameters();
    auto fx = defaultFXParameters();
    fx[compOn] = fx[eqOn] = fx[delayOn] = fx[reverbOn] = fx[symDepth] = fx[symLevel] = 0;
    softlotus::IsolatedEffects chain;
    constexpr int frames = 1024;
    std::array<float, frames> left {}, right {};
    float* channels[] { left.data(), right.data() };
    const auto render = [&] (float mix, float rightInput) {
        fx[symMix] = mix;
        chain.reset (48000, parameters, true, fx);
        left.fill (0);
        right.fill (0);
        left[0] = 0.1f;
        right[0] = rightInput;
        chain.process (channels, 2, channels, 2, frames, parameters);
    };

    render (100, 0);
    // With zero depth all three voices coincide at twice 4.064 ms.
    expect (left == right && std::max_element (left.begin(), left.end()) - left.begin() == 390,
            "Symphonic base delays must align at 8.128 ms");

    fx[symSpeed] = 0.1f;
    // Measure fractional motion with impulse centroids. At 1-2% the voices
    // overlap enough for interference compensation to shift the centroids,
    // so check proportionality at 4% and 8%.
    const auto separation = [&] (float amount) {
        fx[symDepth] = amount;
        render (100, 0);
        const auto centroid = [] (const auto& signal) {
            double moment = 0, sum = 0;
            for (size_t i = 0; i < signal.size(); ++i)
            {
                moment += static_cast<double> (i) * signal[i];
                sum += signal[i];
            }
            return moment / sum;
        };
        return centroid (left) - centroid (right);
    };
    const double shallow = separation (4);
    expect (separation (1) > 0.5 && shallow > 0 && std::abs (separation (8) / shallow - 2) < 0.02,
            "Symphonic excursion should grow linearly from minimum Depth");

    fx[symDepth] = 75;
    render (100, 0);
    // Cubic interpolation has signed lobes on both sides of the peak.
    // Measure each voice separately so interference cannot hide treble loss.
    int arrivals = 0;
    for (int i = 0; i < frames; )
    {
        if (left[i] == 0 && right[i] == 0)
        {
            ++i;
            continue;
        }
        ++arrivals;
        double dc = 0, real = 0, imag = 0;
        while (i < frames && (left[i] != 0 || right[i] != 0))
        {
            expect ((left[i] != 0) == (arrivals >= 2) && (right[i] != 0) == (arrivals <= 2),
                    "Unexpected Symphonic routing");
            if (arrivals == 2)
                expect (left[i] == right[i], "Symphonic center voice must be shared");
            const double sample = arrivals == 1 ? right[i] : left[i];
            const double angle = 2 * std::numbers::pi * 8000 * i / 48000;
            dc += sample;
            real += sample * std::cos (angle);
            imag += sample * std::sin (angle);
            ++i;
        }
        expect (dc > 0 && std::hypot (real, imag) > .94 * dc, "Symphonic lost too much level at 8 kHz");
    }
    expect (arrivals == 3, "Expected three independent Symphonic paths");

    // Sum the fractional impulse taps, skipping the direct sample.
    // Only the center arrival is present on both channels.
    const auto centerRatio = [&] (float mix) {
        render (mix, 0);
        float shared = 0, outer = 0;
        for (int i = 1; i < frames; ++i)
        {
            if (right[i] != 0)
                shared += left[i];
            else
                outer += left[i];
        }
        return shared / outer;
    };
    expect (std::abs (centerRatio (100) - 1.f) < 1e-3f, "Full wet voice weights must match");
    expect (std::abs (centerRatio (55) - 0.802f) < 1e-3f, "Incorrect partial-mix center weight");

    // A faster LFO must reduce delay excursion. Compare the first arrival
    // with the unmodulated tap without prescribing its absolute time.
    const auto firstArrival = [&] (float speed, float depth) {
        fx[symSpeed] = speed;
        fx[symDepth] = depth;
        render (100, 0);
        return std::find_if (right.begin(), right.end(), [] (float x) { return x > 1e-5f; }) - right.begin();
    };
    const auto fixed = firstArrival (1.6f, 0);
    const auto normal = firstArrival (1.6f, 75);
    const auto fast = firstArrival (3.2f, 75);
    expect (normal < fast && fast < fixed, "Fast Symphonic must limit delay excursion");

    fx[symDepth] = 0;
    render (100, -0.1f);
    expect (left == std::array<float, frames> {} && right == left, "Symphonic wet input must sum to mono");
    render (55, -0.1f);
    expect (std::abs (left[0] - 0.045f) < 1e-6f && right[0] == -left[0],
            "Symphonic Mix at 55% must retain 45% of the direct stereo input");
}

void testSymphonicPeriod()
{
    using namespace softlotus::effects;
    auto fx = defaultFXParameters();
    fx[compOn] = fx[eqOn] = fx[delayOn] = fx[reverbOn] = 0;
    fx[symSpeed] = 2.4f;
    fx[symMix] = 100;
    const auto parameters = softlotus::defaultParameters();
    for (int rate : { 48000, 96000 })
    {
        // 240 Hz completes exactly 100 cycles per modulation period.
        const int period = rate * 5 / 12;
        // Compare one settled cycle against the same point 51 fast cycles later.
        const int frames = 53 * period;
        std::vector<float> left (frames), right (frames);
        for (int i = 0; i < frames; ++i)
            left[i] = right[i] = 0.04f * std::sin (2 * std::numbers::pi * 240 * (i % period) / rate);
        softlotus::EffectChain chain;
        chain.reset (rate, parameters, true, fx);
        float* channels[] { left.data(), right.data() };
        chain.process (channels, 2, channels, 2, frames, parameters);
        float error = 0, motion = 0;
        for (int i = frames - period; i < frames; ++i)
            for (const auto* channel : channels)
            {
                error = std::max (error, std::abs (channel[i] - channel[i - 51 * period]));
                motion = std::max (motion, std::abs (channel[i] - channel[i - 10 * period]));
            }
        expect (motion > 0.001f && error < 0.0001f, "Symphonic must repeat after 51 fast LFO cycles, not ten");
    }
}

void testSymphonicWithoutPitchShift()
{
    using namespace softlotus::effects;
    const auto parameters = softlotus::defaultParameters();
    for (int rate : { 44100, 48000, 96000 })
    {
        auto fx = defaultFXParameters();
        fx[compOn] = fx[eqOn] = fx[delayOn] = fx[reverbOn] = fx[symLevel] = 0;
        fx[symDepth] = 1;
        softlotus::IsolatedEffects chain;
        chain.reset (rate, parameters, true, fx);
        std::vector<float> left (rate), right (rate);
        float* channels[] { left.data(), right.data() };
        const double omega = 2 * std::numbers::pi * 400 / rate;
        for (int i = 0; i < rate; ++i)
            left[i] = right[i] = 0.1f * std::sin (omega * i);
        chain.process (channels, 2, channels, 2, rate, parameters);

        // Measure the octave over an integral number of cycles after startup.
        double real = 0, imag = 0;
        for (int i = rate / 2; i < rate; ++i)
        {
            real += left[i] * std::cos (2 * omega * i);
            imag += left[i] * std::sin (2 * omega * i);
        }
        expect (4 * std::hypot (real, imag) / rate < 0.0001, "Unexpected octave in Symphonic output");

        for (auto control : { symMix, symOn })
        {
            fx[control] = 0;
            chain.setFXParameters (fx);
            // A live bypass or Mix edit fades over 30 ms before reaching exact unity.
            chain.process (channels, 2, channels, 2, rate * 30 / 1000, parameters);
            std::fill_n (left.begin(), 32, 0.125f);
            std::fill_n (right.begin(), 32, -0.25f);
            chain.process (channels, 2, channels, 2, 32, parameters);
            for (int i = 0; i < 32; ++i)
                expect (left[i] == 0.125f && right[i] == -0.25f, "Symphonic wet signal leaked into dry path");
            fx[control] = defaultFXParameters()[control];
        }
    }
}

void testSymphonicLevelMotion()
{
    using namespace softlotus::effects;
    auto fx = defaultFXParameters();
    fx[compOn] = fx[eqOn] = fx[delayOn] = fx[reverbOn] = 0;
    const auto parameters = softlotus::defaultParameters();
    softlotus::EffectChain chain;
    chain.reset (48000, parameters, true, fx);

    // A 50 ms window spans 11 cycles at 220 Hz. Ignore the initial fill.
    constexpr int frames = 2400;
    std::array<float, frames> left, right;
    float* audio[] { left.data(), right.data() };
    float low = 1, high = 0;
    for (int window = 0; window < 120; ++window)
    {
        for (int i = 0; i < frames; ++i)
            left[i] = right[i] = 0.04f * std::sin (2 * std::numbers::pi * 220 * i / 48000);
        chain.process (audio, 2, audio, 2, frames, parameters);
        if (window < 20)
            continue;
        float power = 0;
        for (int i = 0; i < frames; ++i)
            power += left[i] * left[i] + right[i] * right[i];
        power /= 2 * frames;
        expect (std::isfinite (power) && power > 0, "Invalid Symphonic output power");
        low = std::min (low, power);
        high = std::max (high, power);
    }
    // Report the listening metric while the voicing is still under review.
    std::cout << "Symphonic 220 Hz level range " << 10 * std::log10 (high / low) << " dB\n";
    expect (high > low, "Symphonic lost its modulation");
}

void testSymphonicBypassHistory()
{
    constexpr int frames = 256;
    const auto parameters = softlotus::defaultParameters();
    // Isolate modulation history from the delayed stereo reflections.
    auto enabled = softlotus::effects::defaultFXParameters();
    enabled[softlotus::effects::reverbOn] = 0;
    auto bypassed = enabled;
    bypassed[softlotus::effects::symOn] = 0.0f;
    softlotus::EffectChain reference, toggled;
    reference.reset (48000.0, parameters, true, enabled);
    toggled.reset (48000.0, parameters, true, bypassed);

    std::array<float, frames> left {}, right {};
    const float* input[] { left.data(), right.data() };
    std::array<std::array<float, frames>, 2> referenceAudio {}, toggledAudio {};
    float* referenceOutput[] { referenceAudio[0].data(), referenceAudio[1].data() };
    float* toggledOutput[] { toggledAudio[0].data(), toggledAudio[1].data() };
    for (int block = 0; block < 24; ++block)
    {
        for (int frame = 0; frame < frames; ++frame)
        {
            left[frame] = 0.3f * std::sin (0.11f * (block * frames + frame));
            right[frame] = 0.2f * std::sin (0.07f * (block * frames + frame));
        }
        reference.process (input, 2, referenceOutput, 2, frames, parameters);
        toggled.process (input, 2, toggledOutput, 2, frames, parameters);
    }
    expect (referenceAudio != toggledAudio, "Symphonic bypass had no effect on the test input");

    toggled.setFXParameters (enabled);
    for (int block = 0; block < 6; ++block)
    {
        reference.process (input, 2, referenceOutput, 2, frames, parameters);
        toggled.process (input, 2, toggledOutput, 2, frames, parameters);
    }
    left.fill (0.0f);
    right.fill (0.0f);
    reference.process (input, 2, referenceOutput, 2, frames, parameters);
    toggled.process (input, 2, toggledOutput, 2, frames, parameters);
    expect (referenceAudio == toggledAudio, "Symphonic lost its phase or delay history during bypass");
}
}

void runSymphonicTests()
{
    testSymphonicResume();
    testSerialSymphonic();
    testSymphonicPeriod();
    testSymphonicWithoutPitchShift();
    testSymphonicLevelMotion();
    testSymphonicBypassHistory();
}
