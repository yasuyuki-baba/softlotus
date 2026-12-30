#include "TestSupport.h"

namespace
{
// A retargeted decay ramp used to restart the normalization of the damping
// filter without restarting its pole. Repeated changes amplified old returns
// even with a silent input, no delay and no Shimmer.
void testDampingAutomation()
{
    using namespace softlotus;
    using namespace softlotus::effects;
    constexpr int frames = 256;
    for (int rate : { 44100, 48000, 96000 })
    {
        auto p = defaultParameters();
        auto fx = defaultFXParameters();
        p[feedback] = 0;
        p[decay] = 10;
        fx[compOn] = fx[eqOn] = fx[delayOn] = fx[symOn] = 0;
        EffectChain chain;
        chain.reset (rate, p, true, fx);
        const int interval = static_cast<int> (std::lround (.032 * rate / frames));
        std::array<float, frames> left {}, right {};
        float* io[] { left.data(), right.data() };
        float first = 0, last = 0;
        for (int start = 0; start < 6 * rate; start += frames)
        {
            left.fill (0);
            right.fill (0);
            if (start == 0) left[0] = right[0] = .1f;
            fx[reverbHigh] = (start / frames / interval) % 2 ? 1 : 10;
            chain.setFXParameters (fx);
            p[decay] = 10.f - float (start) / (16 * rate);
            chain.process (io, 2, io, 2, frames, p);
            for (const auto* channel : io)
                for (int i = 0; i < frames; ++i)
                {
                    const auto peak = std::abs (channel[i]);
                    if (!std::isfinite (peak) || peak > .01f)
                    {
                        expect (false, "Reverb grew after a single impulse during joint Decay and High Decay automation");
                        return;
                    }
                    if (start < rate) first = std::max (first, peak);
                    if (start >= 5 * rate) last = std::max (last, peak);
                }
        }
        expect (first > .0001f && last < first * .1f, "Automated reverb did not decay in silence");
    }
}

void testShimmer()
{
    using namespace softlotus::effects;
    for (int rate : { 44100, 48000, 96000 })
    {
        const auto& preset = softlotus::factoryPresets.front();
        auto fx = preset.fx;
        fx[compOn] = fx[eqOn] = fx[delayOn] = fx[symOn] = 0;
        softlotus::EffectChain chain;
        const auto render = [&] (float amount, int hz = 440) {
            fx[shimmer] = amount;
            chain.reset (rate, preset.settings, true, fx);
            std::vector<float> left (2 * rate), right (2 * rate);
            for (int i = 0; i < 2 * rate; ++i)
                left[i] = right[i] = .05f * std::sin (2 * std::numbers::pi * hz * i / rate);
            float* io[] { left.data(), right.data() };
            chain.process (io, 2, io, 2, 2 * rate, preset.settings);
            return left;
        };
        const auto original = render (0), choir = render (50);
        expect (render (50) == choir, "Reset retained Shimmer voice motion or formant history");
        // A one-period sinusoid changes sign after half a cycle. Its octave repeats.
        const int lag = int (std::lround (rate / 880.));
        double energy = 0, error = 0;
        for (int i = rate; i < 2 * rate; ++i)
        {
            const float octave = choir[i] - original[i];
            const float delta = octave - (choir[i - lag] - original[i - lag]);
            energy += octave * octave;
            error += delta * delta;
        }
        expect (energy > 1.e-6 && error < .1 * energy, "Shimmer must add an octave with modulation off");
        // Isolate the 4 kHz octave and divide out the linear return gain.
        const auto baseline = render (0, 2000);
        const auto brightness = [&] (float amount) {
            const auto shifted = render (amount, 2000);
            double power = 0;
            for (int i = rate; i < 2 * rate; ++i)
            {
                const double difference = shifted[i] - baseline[i];
                power += difference * difference;
            }
            return power / (amount * amount);
        };
        const double half = brightness (50), upper = brightness (75);
        expect (std::abs (brightness (25) - half) < .001 * half, "Shimmer changed tone below halfway");
        expect (upper > half && brightness (100) > upper, "Upper Shimmer range must open progressively");
        fx[reverbOn] = 0;
        expect (render (0) == render (100), "Bypassed reverb leaked Shimmer");
    }
}

void testReverbIdle()
{
    using namespace softlotus::effects;
    constexpr int rate = 48000;
    const auto& preset = softlotus::factoryPresets.front();
    auto fx = preset.fx;
    fx[compOn] = fx[eqOn] = fx[delayOn] = fx[symOn] = 0;
    fx[reverbDelay] = 335;
    fx[reverbMix] = 100;
    fx[reverbShare] = fx[parallelMix] = 100;
    softlotus::IsolatedEffects dsp;
    const auto render = [&] (int frames, float impulse = 0.f) {
        std::vector<float> left (frames), right (frames);
        left[0] = right[0] = impulse;
        float* audio[] { left.data(), right.data() };
        dsp.process (audio, 2, audio, 2, frames, preset.settings);
        float peak = 0;
        for (int i = 0; i < frames; ++i)
            peak = std::max ({ peak, std::abs (left[i]), std::abs (right[i]) });
        return peak;
    };
    for (float parallel : { 0.f, 1.f })
    {
        fx[parallelOn] = parallel;
        dsp.reset (rate, preset.settings, true, fx);
        expect (render (rate / 4, .5f) == 0, "Wet pre-delay leaked while waking");
        expect (render (rate) > .001f && render (rate) > .00001f, "Silence cut off the reverb tail");
        fx[reverbOn] = 0;
        dsp.setFXParameters (fx);
        render (rate * 30 / 1000, .5f);
        expect (render (128, .25f) == .25f, "Bypassed reverb changed the dry signal");
        fx[reverbDelay] = 0;
        dsp.setFXParameters (fx);
        render (rate / 10, .25f);
        fx[reverbOn] = 1;
        dsp.setFXParameters (fx);
        expect (render (rate) == 0, "Old or bypassed audio replayed on re-enable");
        expect (render (rate / 5, .25f) > .001f, "Reverb did not resume after bypass");
        fx[reverbDelay] = 335;
    }
    fx[parallelOn] = 0;
    fx[reverbDelay] = 0;
    dsp.reset (rate, preset.settings, true, fx);
    render (rate, .25f);
    render (rate * 16);
    expect (dsp.reverbIdle(), "Reverb did not suspend after its tail");
    expect (render (rate / 2) == 0, "Reverb did not settle to exact silence");
    expect (render (rate / 5, .25f) > .001f, "First attack lost after a silent tail");

    fx[reverbMix] = 50;
    dsp.reset (rate, preset.settings, true, fx);
    float left = .25f, right = -.25f;
    float* audio[] { &left, &right };
    dsp.process (audio, 2, audio, 2, 1, preset.settings);
    expect (left == .125f && right == -.125f, "Silent mono send lost the stereo dry mix");

    // Re-enable on the very next sample. The unprimed and primed histories
    // must be indistinguishable even after a fractional tap wraps around.
    for (const int hz : { 44100, 96000, 192000 })
    {
        fx[reverbDelay] = 334.7f;
        fx[reverbMix] = 100;
        const auto wake = [&] (float drive) {
            fx[reverbOn] = 1;
            dsp.reset (hz, preset.settings, true, fx);
            const int frames = hz / 2;
            std::array<std::vector<float>, 2> block;
            for (auto& channel : block) channel.assign (frames, drive);
            float* channels[] { block[0].data(), block[1].data() };
            const auto process = [&] (int n) { dsp.process (channels, 2, channels, 2, n, preset.settings); };
            process (frames);
            fx[reverbOn] = 0;
            dsp.setFXParameters (fx);
            process (hz * 30 / 1000);
            expect (dsp.reverbIdle(), "Reverb did not invalidate its history on bypass");
            fx[reverbOn] = 1;
            dsp.setFXParameters (fx);
            for (auto& channel : block)
            {
                std::fill (channel.begin(), channel.end(), 0.f);
                channel[0] = .25f;
            }
            process (frames);
            expect (!dsp.reverbIdle(), "Delayed attack did not wake the reverb");
            return block;
        };
        const auto clean = wake (0);
        expect (wake (.03f) == clean, "Reverb read stale samples after immediate re-enable");
    }
}

void testReverbDiffusion()
{
    using namespace softlotus::effects;
    const auto& preset = softlotus::factoryPresets.front();
    auto fx = preset.fx;
    fx[compOn] = fx[eqOn] = fx[delayOn] = fx[symOn] = 0;

    softlotus::IsolatedEffects dsp;
    for (const int rate : { 44100, 48000, 96000 })
    {
        const auto impulse = [&] () {
            dsp.reset (rate, preset.settings, true, fx);
            std::array<std::vector<float>, 2> audio;
            for (auto& channel : audio)
            {
                channel.resize (rate * 2);
                channel[0] = 0.8f;
            }
            float* channels[] { audio[0].data(), audio[1].data() };
            dsp.process (channels, 2, channels, 2, rate * 2, preset.settings);
            return audio;
        };
        const auto audio = impulse();
        expect (audio == impulse(), "Reverb reset retained a diffuser or modulation state");

        const auto onsetDb = [&] (double hz) {
            double power = 0;
            for (const auto& channel : audio)
            {
                double real = 0, imag = 0;
                for (int i = 0; i < rate / 100; ++i)
                {
                    const double phase = 2 * std::numbers::pi * hz * i / rate;
                    real += channel[i] * std::cos (phase);
                    imag += channel[i] * std::sin (phase);
                }
                power += real * real + imag * imag;
            }
            return 10 * std::log10 (power);
        };
        expect (std::abs (onsetDb (760) + 49.16) < 0.5, "Reverb warmth changed");
        expect (std::abs (onsetDb (2300) + 50.2) < 0.5, "Reverb presence changed");

        // Check tap timing independently of the overall reverb level.
        for (int tap : { 343, 390 })
        {
            const int start = tap * rate / 31250;
            const auto peak = [&] (int from) {
                float result = 0;
                for (const auto& channel : audio)
                    for (int i = from; i < from + rate / 3000; ++i)
                        result = std::max (result, std::abs (channel[i]));
                return result;
            };
            expect (peak (start) > peak (start - rate / 2500), "Missing reverb reflection");
        }

        // Normalized echo density in seven 20 ms windows starting at 10 ms.
        // Gaussian noise exceeds one standard deviation 31.73% of the time.
        const int window = rate / 50;
        int crossings = 0, firstWindow = 0;
        for (const auto& channel : audio)
            for (int j = 0; j < 7; ++j)
            {
                const auto* data = channel.data() + rate / 100 + window * j;
                double power = 0;
                for (int i = 0; i < window; ++i)
                    power += data[i] * data[i];
                const double rms = std::sqrt (power / window);
                int count = 0;
                for (int i = 0; i < window; ++i)
                    count += std::abs (data[i]) > rms;
                crossings += count;
                if (j == 0) firstWindow += count;
            }
        // The denser late windows can mask gaps in the first reflections.
        const double onsetDensity = firstWindow / (2 * window * 0.31731);
        expect (onsetDensity > 0.82 && onsetDensity < 1.1, "Reverb onset density changed");
        const double density = crossings / (14 * window * 0.31731);
        expect (density > 0.82 && density < 1.1, "Reverb early reflection density changed");

        // Independent all-pass lengths spread the reflections from 50 to 200 ms.
        double side = 0, mid = 0;
        for (int i = rate / 20; i < rate / 5; ++i)
        {
            const auto l = audio[0][i], r = audio[1][i];
            side += (l - r) * (l - r);
            mid += (l + r) * (l + r);
        }
        expect (side > 0.38 * mid && side < 0.52 * mid, "Reverb reflection width changed");

        // Integrate a band around 235 Hz to check bass decay independently
        // of cancellations in the single-note burst test.
        const double omega = 2 * std::numbers::pi * 235 / rate;
        const double alpha = std::sin (omega) / (2 * 4.3);
        const double pole = 2 * std::cos (omega);
        std::vector<double> energy (audio[0].size());
        for (const auto& channel : audio)
        {
            double y1 = 0, y2 = 0;
            for (size_t i = 2; i < channel.size(); ++i)
            {
                const double y = (alpha * (channel[i] - channel[i - 2]) + pole * y1
                                  - (1 - alpha) * y2) / (1 + alpha);
                energy[i] += y * y;
                y2 = y1;
                y1 = y;
            }
        }
        for (size_t i = energy.size() - 1; i > 0; --i)
            energy[i - 1] += energy[i];
        const auto crossing = [&] (double db) {
            const double threshold = energy.front() * std::pow (10.0, db / 10);
            return std::find_if (energy.begin(), energy.end(), [=] (double e) { return e <= threshold; });
        };
        const double decay = 2.0 * (crossing (-35) - crossing (-5)) / rate;
        expect (std::abs (decay - 2.70) < 0.15, "Reverb low-band impulse decay changed");
    }
}

void testReverbBandDecay()
{
    using namespace softlotus::effects;
    const auto& preset = softlotus::factoryPresets.front();
    auto fx = preset.fx;
    fx[compOn] = fx[eqOn] = fx[delayOn] = fx[symOn] = 0.0f;

    // Compare equal half-second windows after a 200 ms windowed tone burst.
    const auto decayDb = [&] (int frequency, int rate = 48000, float seconds = 3.4f) {
        auto settings = preset.settings;
        settings[softlotus::decay] = seconds;
        softlotus::EffectChain dsp;
        dsp.reset (rate, settings, true, fx);
        const int frames = 3 * rate / 2;
        const int pulse = rate / 5;
        std::vector<float> left (frames), right (frames);
        for (int i = 0; i < pulse; ++i)
        {
            const auto window = 0.5 * (1.0 - std::cos (2 * std::numbers::pi * i / (pulse - 1)));
            left[i] = right[i] = static_cast<float> (0.1 * window * std::sin (2 * std::numbers::pi * frequency * i / rate));
        }
        float* channels[] { left.data(), right.data() };
        dsp.process (channels, 2, channels, 2, frames, settings);
        const auto energy = [&] (int start) {
            double sum = 0;
            for (int i = start; i < start + rate / 2; ++i)
                sum += left[i] * left[i] + right[i] * right[i];
            return sum;
        };
        return 10 * std::log10 (energy (rate) / energy (pulse));
    };

    // The parallel reflections raise the first window. Band decay is checked separately.
    expect (std::abs (decayDb (235) + 20.44) < 0.8, "Reverb bass decay changed");
    expect (std::abs (decayDb (1000) + 15.37) < 1.0, "Reverb midrange decay changed");

    // Adjacent decay settings used to share the same feedback gain here.
    const double atThree = decayDb (1000, 48000, 3.f);
    expect (decayDb (1000, 48000, 2.9f) < atThree && atThree < decayDb (1000, 48000, 3.1f),
            "Adjacent Decay settings must give progressively longer tails");

    const double atFive = decayDb (1000, 48000, 5.f);
    const double atTwenty = decayDb (1000, 48000, 20.f);
    expect (decayDb (1000, 48000, 4.f) < atFive && atFive < atTwenty,
            "Longer Decay settings must extend the tail across 5 s");
    const double atForty = decayDb (1000, 48000, 40.f);
    expect (std::isfinite (atForty) && atTwenty < atForty && atForty < 0.,
            "Reverb must decay more slowly at 40 s than at 20 s");

    // Compare sample rates without prescribing a specific voicing.
    fx[reverbHigh] = 5;
    const double reference = decayDb (6000);
    for (int rate : { 44100, 48000, 96000 })
    {
        fx[reverbHigh] = 5;
        const double middle = decayDb (6000, rate);
        fx[reverbHigh] = 10;
        const double bright = decayDb (6000, rate);
        expect (bright > middle, "High Decay did not extend the treble tail");
        expect (std::abs (bright + 17.2) < 1.0, "Reverb treble tail changed at maximum HIGH");
        expect (std::abs (middle - reference) < 4.0, "Treble decay depends on sample rate");
    }
}

void testSoftLotusNoteBalance()
{
    const auto& preset = softlotus::factoryPresets.front();
    for (const int rate : { 44100, 48000, 96000 })
    {
        const auto tailEnergy = [&] (int midiNote) {
            softlotus::EffectChain dsp;
            dsp.reset (rate, preset.settings, true, preset.fx);
            const int frames = rate * 5 / 4;
            const int pulse = rate / 2;
            const int fade = rate / 50;
            const auto hz = 440.0 * std::exp2 ((midiNote - 69) / 12.0);
            std::vector<float> left (frames), right (frames);
            for (int i = 0; i < pulse; ++i)
            {
                const auto edge = std::min ({ i, pulse - 1 - i, fade });
                const auto window = 0.5 - 0.5 * std::cos (std::numbers::pi * edge / fade);
                left[i] = right[i] = static_cast<float> (0.1 * window * std::sin (2 * std::numbers::pi * hz * i / rate));
            }
            float* channels[] { left.data(), right.data() };
            dsp.process (channels, 2, channels, 2, frames, preset.settings);
            double energy = 0;
            for (int i = pulse + rate / 20; i < frames; ++i)
                energy += left[i] * left[i] + right[i] * right[i];
            return energy;
        };

        // C#4 and D4 previously differed by over 11 dB after note-off.
        const auto cs = tailEnergy (61);
        const auto d = tailEnergy (62);
        expect (cs > 0 && d > 0 && std::abs (10 * std::log10 (cs / d)) < 6.0,
                "Excessive Soft Lotus tail imbalance between C#4 and D4");
    }
}

void testSoftLotusBassDecay()
{
    constexpr int rate = 48000;
    auto parameters = softlotus::factoryPresets.front().settings;
    softlotus::EffectChain dsp;
    dsp.reset (rate, parameters);
    std::vector<float> left (4 * rate), right (4 * rate);
    for (int frame = 0; frame < rate / 2; ++frame)
        left[frame] = right[frame] = 0.1f * std::sin (2 * std::numbers::pi * 220 * frame / rate);
    float* channels[] { left.data(), right.data() };
    dsp.process (channels, 2, channels, 2, 4 * rate, parameters);
    const auto energy = [&] (int second)
    {
        double sum = 0;
        for (int i = second * rate; i < (second + 1) * rate; ++i)
            sum += left[i] * left[i] + right[i] * right[i];
        return sum;
    };
    // Compare full seconds to average over the alternating echo taps.
    const double early = energy (1);
    const double late = energy (3);
    expect (early > 0 && late > 0 && late < early * 0.012,
            "Soft Lotus low-frequency repeats linger after the guitar stops");
}
}

void runReverbTests()
{
    testDampingAutomation();
    testShimmer();
    testReverbIdle();
    testReverbDiffusion();
    testReverbBandDecay();
    testSoftLotusNoteBalance();
    testSoftLotusBassDecay();
}
