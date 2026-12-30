#include "TestSupport.h"
#include "../ParameterBatch.h"
#include "../bench/BlockTiming.h"

#include <cfenv>
#include <random>

void runTailTests();
void runVisualizationTests();
void runFactoryTests();
void runDelayTests();
void runSymphonicTests();
void runDynamicsTests();
void runReverbTests();
void runRoutingTests();
void runSimdTests();

namespace
{
int failures = 0;
}

void expect (bool condition, const char* message)
{
    if (! condition)
    {
        ++failures;
        std::cerr << message << '\n';
    }
}

namespace
{
void testBlockTiming()
{
    using namespace softlotus::bench;
    std::vector<double> wall, cpu;
    for (int i = 1000; i > 0; --i) wall.push_back (i);
    expect (!summarizeThread (wall, cpu), "Missing thread clock should leave CPU statistics unavailable");
    cpu.assign (wall.size(), 3);
    cpu[10] = 101;
    cpu[11] = 100;
    const auto thread = summarizeThread (wall, cpu);
    expect (thread && thread->cpu.peak == 101 && thread->cpuAtWallPeak == 3 && thread->overruns == 1,
            "CPU and wall peaks must be paired by block index");
    const auto timing = summarize (wall);
    expect (timing.average == 500.5 && timing.p99 == 990 && timing.p999 == 999 && timing.peak == 1000,
            "Incorrect nearest-rank block timing statistics");

    for (const CpuLimits limits : { CpuLimits { 5, 8 }, CpuLimits { 9, 14 } })
    {
        // With 100 blocks, the second slowest block sets P99.
        wall.assign (100, 1.);
        wall[0] = 101.;
        wall[1] = limits.p99;
        const auto isolated = summarize (wall);
        expect (isolated.p999 == 101. && isolated.peak == 101. && limits.failures (isolated).empty(),
                "An isolated peak failed the CPU budget at the P99 limit");
        wall[50] = limits.p99 + .01;
        expect (limits.failures (summarize (wall)) == "cpu_p99", "P99 above the CPU limit passed");
        expect (limits.failures ({ limits.average, limits.p99, 30, 50 }).empty(), "Exact CPU limits failed");
        expect (limits.failures ({ limits.average + .01, limits.p99, 30, 50 }) == "cpu_avg",
                "The average CPU limit was lost");
        expect (limits.failures ({ 20, 25, 30, 50 }) == "cpu_avg,cpu_p99", "Missing combined CPU failure");
    }
}

void testSilentDecay()
{
    using namespace softlotus;
    using namespace softlotus::effects;
    // Start with gradual underflow so the host cannot hide a missing flush.
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
    const auto saved = _mm_getcsr();
    _mm_setcsr (saved & ~0x8040u);
#endif
    for (auto stage : { compOn, eqOn, reverbOn })
    {
        auto fx = defaultFXParameters();
        fx[eqOn] = stage == eqOn;
        fx[delayOn] = 0;
        fx[reverbOn] = stage == reverbOn;
        fx[shimmer] = stage == reverbOn ? 100.f : 0.f;
        auto params = defaultParameters();
        if (stage == reverbOn) params[decay] = .3f;
        EffectChain chain;
        chain.reset (48000, params, true, fx);
        std::array<float, 128> input {}, left {}, right {};
        float* in[] { input.data(), input.data() };
        float* out[] { left.data(), right.data() };
        input[0] = .5f;
        const int decayBlocks = (stage == reverbOn ? 12 : 3) * 48000 / 128;
        for (int block = 0; block < decayBlocks; ++block)
        {
            chain.process (in, 2, out, 2, 128, params);
            input[0] = 0;
#if defined(SOFTLOTUS_FORCE_SOFTWARE_FLUSH)
            // A pulse below the software flush threshold every 480 ms keeps
            // the reverb awake so idle shutdown cannot hide a decaying delay line.
            if (stage == reverbOn && block % 180 == 0) input[0] = 1.e-27f;
#endif
        }
#if defined(SOFTLOTUS_FORCE_SOFTWARE_FLUSH)
        if (stage == reverbOn) expect (!chain.reverbIdle(), "Shimmer test entered idle mode");
#endif
        // Check after the transient. The power detector can keep underflowing
        // indefinitely even when both output channels have reached zero.
#if defined(SOFTLOTUS_FORCE_SOFTWARE_FLUSH) && defined(FE_UNDERFLOW)
        std::feclearexcept (FE_UNDERFLOW);
#endif
        for (int block = 0; block < 32; ++block)
            chain.process (in, 2, out, 2, 128, params);
#if defined(SOFTLOTUS_FORCE_SOFTWARE_FLUSH) && defined(FE_UNDERFLOW)
        expect (!std::fetestexcept (FE_UNDERFLOW), "Recurring underflow after the signal has decayed");
#endif
        const auto silent = [] (float x) { return std::abs (x) < 1.e-30f && std::fpclassify (x) != FP_SUBNORMAL; };
        expect (std::all_of (left.begin(), left.end(), silent) && std::all_of (right.begin(), right.end(), silent),
                "Subnormal samples persisted after decay");
    }
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
    expect ((_mm_getcsr() & 0x8040u) == 0, "DSP changed host denormal handling");
    _mm_setcsr (saved);
#endif
}

void testParameterBatch()
{
    using namespace softlotus;
    ParameterBatch batch;
    ParameterSnapshot audio;
    const auto& a = factoryPresets.front();
    const auto& b = factoryPresets.back();
    const ParameterSnapshot first { a.settings, a.fx }, last { b.settings, b.fx };
    std::array<double, parameterCount + static_cast<int> (effects::fxParameterCount)> host {};
    const auto read = [&] (int id) { return host[id]; };
    for (int id = 0; id < int (host.size()); ++id) host[id] = a.value (id);
    expect (batch.read (audio, read) && audio == first, "Initial sound missing");

    // Force a block boundary after each individual parameter write.
    {
        ParameterBatch::Edit outer (batch);
        for (int id = 0; id < int (host.size()); ++id)
        {
            {
                ParameterBatch::Edit nested (batch);
                host[id] = b.value (id);
            }
            expect (!batch.read (audio, read) && audio == first, "Partial preset reached the audio block");
        }
    }
    expect (batch.read (audio, read) && audio == last, "Completed preset was not applied");

    // A complete edit can also start and finish between the core and FX reads.
    const bool accepted = batch.read (audio, [&] (int id) {
        if (id == parameterCount)
        {
            ParameterBatch::Edit edit (batch);
            for (int i = 0; i < int (host.size()); ++i) host[i] = a.value (i);
        }
        return read (id);
    });
    expect (!accepted && audio == last, "A block combined core and FX values from different presets");
    expect (batch.read (audio, read) && audio == first, "Next block missed the completed edit");
    host[decay] = 7;
    expect (batch.read (audio, read) && audio.core[decay] == 7, "Host automation stopped after recall");

    std::atomic<bool> bypass { false };
    const auto previous = audio;
    uint64_t stamp = 0;
    expect (batch.read (audio, read, &bypass, &stamp), "Missing generation before restore");
    {
        ParameterBatch::Edit restore (batch);
        bypass.store (true);
        expect (!batch.publishAudio (stamp, [] () noexcept {}), "Processor recall interrupted an active edit");
        expect (!batch.read (audio, read, &bypass) && audio == previous, "Bypass escaped a grouped restore");
    }
    expect (!batch.publishAudio (stamp, [] () noexcept {}), "Stale block overwrote a completed restore");
    expect (batch.read (audio, read, &bypass, &stamp) && audio.bypass, "Completed restore lost bypass");
    {
        ParameterBatch::Edit restore (batch);
        bypass.store (true); // Even a restore with the same bypass bit supersedes the old block.
    }
    expect (!batch.publishAudio (stamp, [&] () noexcept { bypass.store (false); }) && bypass.load(),
            "Stale automation overwrote restored bypass");
    expect (batch.read (audio, read, &bypass, &stamp), "Could not resume after restore");
    int attempts = 0;
    double saved = 0;
    batch.captureSession ([&] {
        saved = read (decay);
        if (++attempts == 1)
            expect (batch.publishAudio (stamp, [&] () noexcept {
                host[decay] = 9;
                expect (!batch.read (audio, read, &bypass), "Partial processor program reached audio");
            }), "Processor recall stayed blocked after restore");
    });
    expect (attempts == 2 && saved == 9, "Session save mixed two processor programs");

    // A single UI write may already be in flight when a callback starts.
    // Only its lane is protected. Automation can resume on the next block.
    const auto protectedLanes = [&] {
        auto generation = batch.beginAutomation();
        uint64_t lanes = 0;
        expect (batch.publishAudio (generation, [&] () noexcept { lanes = batch.manualEdits(); }),
                "An editor gesture blocked all automation");
        return lanes;
    };
    constexpr int lastId = static_cast<int> (softlotus::parameterCount) + effects::delayRightNote;
    batch.editOne (lastId, [&] {
        expect (protectedLanes() == (uint64_t { 1 } << lastId), "An in-flight edit lost its protection");
    });
    expect (protectedLanes() == 0, "An old editor gesture blocked new automation");
}

void testSameRateReset()
{
    using namespace softlotus;
    using namespace softlotus::effects;
    constexpr int rate = 48000;
    auto patch = factoryPresets[1]; // Exercise both the choir and the delay rings.
    EffectChain chain;
    chain.reset (rate, patch.settings, true, patch.fx);
    // Fill even the 12-second rings, then interrupt an automation ramp.
    std::vector<float> signal (rate), output (rate);
    for (int i = 0; i < rate; ++i)
        signal[i] = .2f * std::sin (2 * std::numbers::pi * 220 * i / rate);
    float* source[] { signal.data() };
    float* dest[] { output.data() };
    for (int i = 0; i < 12; ++i)
        chain.process (source, 1, dest, 1, rate, patch.settings);
    chain.setFXParameters (factoryPresets.back().fx);
    chain.process (source, 1, dest, 1, 127, patch.settings);

    patch.settings[preDelay] = 120;
    patch.fx[reverbDelay] = 335;
    const auto render = [&] (EffectChain& dsp) {
        dsp.reset (rate, patch.settings, true, patch.fx, 90);
        std::array<std::vector<float>, 2> samples;
        for (auto& channel : samples)
        {
            channel.resize (rate * 2);
            channel[rate / 2] = .4f;
        }
        float* io[] { samples[0].data(), samples[1].data() };
        dsp.process (io, 2, io, 2, rate * 2, patch.settings);
        return samples;
    };
    EffectChain fresh;
    const auto expected = render (fresh);
    expect (render (chain) == expected, "Same-rate reset leaked history or changed the next attack");
    expect (render (chain) == expected, "Successive resets changed the next attack");
}

void testStereoSpread()
{
    using namespace softlotus;
    using namespace softlotus::effects;
    const auto& preset = factoryPresets.front();
    for (int rate : { 44100, 48000, 96000 })
    {
        const auto render = [&] (bool enabled, FXParameters fx) {
            IsolatedEffects chain;
            chain.reset (rate, preset.settings, true, fx);
            if (!enabled) chain.disableSpread();
            std::array<std::vector<float>, 2> audio;
            for (auto& channel : audio)
            {
                channel.resize (rate);
                channel.front() = .05f;
            }
            float* io[] { audio[0].data(), audio[1].data() };
            chain.process (io, 2, io, 2, rate, preset.settings);
            return audio;
        };
        const auto base = render (false, preset.fx);
        const auto wide = render (true, preset.fx);
        double original = 0, expanded = 0;
        for (int i = 0; i < rate; ++i)
        {
            const auto mid = base[0][i] + base[1][i];
            expect (std::abs (.91f * mid - (wide[0][i] + wide[1][i])) < 1.e-7f,
                    "Stereo reflections must cancel in the mono sum below the limiter knee");
            if (i < rate / 20) continue;
            const double a = base[0][i] - base[1][i], b = wide[0][i] - wide[1][i];
            original += a * a;
            expanded += b * b;
        }
        expect (expanded > 1.2 * original * .91 * .91, "Stereo reflections lost their late side energy");
        for (auto control : { symOn, symMix, reverbOn, reverbMix, outputMix })
        {
            auto fx = preset.fx;
            fx[control] = 0;
            expect (render (true, fx) == render (false, fx), "Stereo reflections leaked through bypass");
        }
    }
}

void testInitialWidth()
{
    using namespace softlotus;
    using namespace softlotus::effects;
    auto fx = defaultFXParameters();
    fx[compOn] = fx[eqOn] = fx[symOn] = fx[delayOn] = 0;
    const auto params = defaultParameters();
    const auto render = [&] (bool warm) {
        EffectChain chain;
        chain.reset (44100, params, true, fx);
        std::array<std::array<float, 441>, 2> audio {};
        float* io[] { audio[0].data(), audio[1].data() };
        if (warm) chain.process (io, 2, io, 2, 441, params);
        audio[0][0] = audio[1][0] = .5f;
        chain.process (io, 2, io, 2, 441, params);
        return audio;
    };
    const auto first = render (false);
    expect (first[0] != first[1] && first == render (true),
            "Early stereo reflections should not depend on silence before the attack");
}

void testParameters()
{
    constexpr std::array<std::string_view, 3> ids { "decay", "predelay", "feedback" };
    constexpr softlotus::Parameters defaults { 3.4f, 0, 72 };

    expect (softlotus::defaultParameters() == defaults, "Parameter defaults changed");
    for (size_t index = 0; index < ids.size(); ++index)
        expect (softlotus::parameterSpecs[index].id == ids[index], "Parameter order or internal key changed");

    expect (std::string_view (softlotus::effects::fxSpecs[softlotus::effects::compLevel].name) == "Level",
        "FX Level display name should not be abbreviated");
    expect (std::string_view (softlotus::effects::fxSpecs[softlotus::effects::compThreshold].name) == "Threshold",
        "FX Threshold display name should not be abbreviated");
    constexpr std::array<std::string_view, 6> presetNames { "Soft Lotus", "Lotus Choir", "Endless Bloom", "Prism Drift",
        "Velvet Haze", "Crystal Rain" };
    expect (softlotus::factoryPresets.size() == presetNames.size(), "Factory preset count changed");
    for (size_t index = 0; index < presetNames.size(); ++index)
        expect (softlotus::factoryPresets[index].name == presetNames[index], "Factory preset names or order changed");
    for (const auto& preset : softlotus::factoryPresets)
    {
        for (int id = 0; id < static_cast<int> (preset.settings.size() + preset.fx.size()); ++id)
        {
            const int fx = id - softlotus::parameterCount;
            const double original = fx < 0 ? preset.settings[id] : preset.fx[fx];
            const double step = fx < 0 ? .01 : softlotus::effects::fxSpecs[fx].step;
            const double maximum = fx < 0 ? softlotus::parameterSpecs[id].maximum : softlotus::effects::fxSpecs[fx].maximum;
            const double delta = original + step <= maximum ? step : -step;
            expect (!preset.differs (id, original), "Factory value marked as edited");
            expect (preset.differs (id, original + delta), "One-step preset edit went undetected");
            expect (!preset.differs (id, std::round (original / step) * step), "Restored value marked as edited");
        }
    }
    for (int slot : { 1, 2, 3 })
    {
        const auto& fx = softlotus::factoryPresets[slot].fx;
        expect (fx[softlotus::effects::reverbFirst] == (slot == 2 ? 0.f : 1.f)
                    && !fx[softlotus::effects::parallelOn] && !fx[softlotus::effects::modPre],
                "Unexpected Shimmer preset routing");
    }
    auto startupFX = softlotus::effects::defaultFXParameters();
    startupFX[softlotus::effects::delayLevel] = -1.f;
    startupFX[softlotus::effects::delaySync] = 1.f;
    startupFX[softlotus::effects::reverbFirst] = 1.f;
    expect (softlotus::factoryPresets.front().settings == defaults
                && softlotus::factoryPresets.front().fx == startupFX,
            "Soft Lotus startup sound changed");
}

void testSafety()
{
    std::mt19937 rng (42);
    std::uniform_real_distribution<float> noise (-4.0f, 4.0f);
    for (const auto rate : { 44100.0, 48000.0, 96000.0 })
    {
        for (const auto frames : { 128, 256, 512 })
        {
            softlotus::EffectChain dsp;
            auto parameters = softlotus::defaultParameters();
            dsp.reset (rate, parameters);
            expect (dsp.latencySamples() == 0, "Incorrect latency");

            std::vector<float> left (frames), right (frames);
            float* channels[] { left.data(), right.data() };
            for (int index = 0; index < softlotus::parameterCount; ++index)
            {
                const auto& spec = softlotus::parameterSpecs[index];
                for (auto limit : { spec.minimum, spec.maximum })
                {
                    parameters[index] = limit;
                    for (int block = 0; block < 6; ++block)
                    {
                        for (auto* channel : channels)
                            std::generate_n (channel, frames, [&] { return noise (rng); });
                        left[0] = std::numeric_limits<float>::infinity();
                        right[1] = std::numeric_limits<float>::quiet_NaN();
                        dsp.process (channels, 2, channels, 2, frames, parameters);
                        for (auto* channel : channels)
                            expect (std::all_of (channel, channel + frames, [] (float sample) {
                                return std::isfinite (sample) && std::abs (sample) <= 0.945f;
                            }), "Non-finite or clipped output");
                    }
                }
                parameters[index] = spec.defaultValue;
            }
        }
    }
}

void testLiveBypass()
{
    using namespace softlotus::effects;
    const auto parameters = softlotus::defaultParameters();
    for (int rate : { 44100, 48000, 96000 })
    {
        const int frames = rate * 30 / 1000;
        std::vector<float> left (frames), right (frames);
        float* audio[] { left.data(), right.data() };
        for (auto id : { compOn, eqOn, delayOn, reverbOn, symOn })
        {
            // Isolate each stage as a 6 dB gain. No tail or envelope should
            // disguise a discontinuity in either direction.
            auto fx = defaultFXParameters();
            fx[compOn] = fx[eqOn] = fx[delayOn] = fx[reverbOn] = fx[symOn] = 0;
            fx[compRatio] = 1;
            fx[eqLow] = fx[eqMid] = fx[eqHigh] = 0;
            fx[delayMix] = fx[reverbMix] = fx[symMix] = 0;
            fx[compLevel] = fx[eqLevel] = fx[delayLevel] = fx[reverbLevel] = fx[symLevel] = 6;
            softlotus::IsolatedEffects chain;
            chain.reset (rate, parameters, true, fx);
            float previous = .1f;
            for (int enabled : { 1, 0 })
            {
                fx[id] = static_cast<float> (enabled);
                chain.setFXParameters (fx);
                std::fill (left.begin(), left.end(), .1f);
                std::fill (right.begin(), right.end(), .1f);
                chain.process (audio, 2, audio, 2, frames, parameters);
                float jump = 0;
                for (float sample : left)
                {
                    jump = std::max (jump, std::abs (sample - previous));
                    previous = sample;
                }
                expect (jump < .0002f && left == right, "Stage bypass introduced a step or stereo skew");
                expect (std::abs (previous - .1f * decibels (enabled ? 6.f : 0.f)) < 1e-6f,
                        "Stage bypass did not settle in 30 ms");
            }
        }
    }
}

void testLiveFXChanges()
{
    auto parameters = softlotus::defaultParameters();
    softlotus::EffectChain dsp;
    dsp.reset (48000, parameters);
    auto fx = softlotus::effects::defaultFXParameters();
    std::array<float, 256> left {}, right {};
    float* channels[] { left.data(), right.data() };
    for (int index = 0; index < softlotus::effects::fxParameterCount; ++index)
        for (float value : { softlotus::effects::fxSpecs[index].minimum, softlotus::effects::fxSpecs[index].maximum })
        {
            fx[index] = value;
            dsp.setFXParameters (fx);
            left.fill (0.1f); right.fill (-0.1f);
            dsp.process (channels, 2, channels, 2, 256, parameters);
            for (const auto& channel : { left, right })
                expect (std::all_of (channel.begin(), channel.end(), [] (float v) {
                    return std::isfinite (v) && std::abs (v) <= 0.945f;
                }), "Live FX change produced unsafe output");
        }
}

void testRendering()
{
    // Span the 190 ms harmonic return when checking reset and block boundaries.
    constexpr int frames = 16384;
    constexpr double rate = 48000.0;
    auto defaults = softlotus::defaultParameters();
    auto wet = defaults;
    wet[softlotus::preDelay] = 0.0f;

    std::array<double, frames> input {}, monoOutput {}, splitOutput {}, rightOutput {};
    input.front() = 0.5;
    const double* inputs[] { input.data() };
    double* outputs[] { monoOutput.data() };
    softlotus::EffectChain dsp;
    dsp.reset (rate, wet);
    dsp.process (inputs, 1, outputs, 1, frames, wet);
    expect (std::any_of (monoOutput.begin(), monoOutput.end(), [] (double value) {
        return std::abs (value) > 0.001;
    }), "Mono impulse did not produce a reverb tail");

    dsp.reset (rate, wet);
    for (int offset = 0; offset < frames; offset += 127)
    {
        const double* stereoInputs[] { input.data() + offset, input.data() + offset };
        double* stereoOutputs[] { splitOutput.data() + offset, rightOutput.data() + offset };
        dsp.process (stereoInputs, 2, stereoOutputs, 2, std::min (127, frames - offset), wet);
    }
    bool folded = true;
    for (int i = 0; i < frames; ++i)
        folded &= std::abs (monoOutput[i] - 0.5 * (splitOutput[i] + rightOutput[i])) < 1e-6;
    expect (folded, "Mono output must average both returns");
    expect (splitOutput != rightOutput, "Stereo spread did not produce a different right response");

    dsp.reset (rate, wet);
    std::vector<double> inPlace (input.begin(), input.end()), expandedRight (frames);
    const double* mono[] { inPlace.data() };
    double* stereo[] { inPlace.data(), expandedRight.data() };
    dsp.process (mono, 1, stereo, 2, frames, wet);
    expect (std::equal (inPlace.begin(), inPlace.end(), splitOutput.begin())
            && std::equal (expandedRight.begin(), expandedRight.end(), rightOutput.begin()),
            "Mono input must match duplicated stereo input across block boundaries");

    auto fx = softlotus::effects::defaultFXParameters();
    fx[softlotus::effects::outputMix] = 0;
    dsp.reset (rate, wet, true, fx);
    std::copy (input.begin(), input.end(), inPlace.begin());
    dsp.process (mono, 1, stereo, 2, frames, wet);
    expect (std::equal (inPlace.begin(), inPlace.end(), input.begin())
            && std::equal (expandedRight.begin(), expandedRight.end(), input.begin()),
            "Dry mono input must reach both outputs at unity gain");
    dsp.process (inputs, 1, outputs, 1, frames, wet);
    expect (monoOutput == input, "Dry mono fold-down changed the input");

}
}

int main()
{
    testBlockTiming();
    testSilentDecay();
    testParameterBatch();
    testSameRateReset();
    testStereoSpread();
    testInitialWidth();
    testParameters();
    testSafety();
    testLiveBypass();
    testLiveFXChanges();
    testRendering();
    runTailTests();
    runVisualizationTests();
    runFactoryTests();
    runDelayTests();
    runSymphonicTests();
    runDynamicsTests();
    runReverbTests();
    runRoutingTests();
    runSimdTests();
    if (failures == 0)
        std::cout << "Parameter, safety, and mono/stereo rendering tests passed\n";
    return failures != 0;
}
