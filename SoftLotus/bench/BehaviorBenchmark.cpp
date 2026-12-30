#include "ProcessorBenchmark.h"

#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <numbers>
#include <random>
#include <sstream>

namespace softlotus::bench
{
namespace
{
struct RenderSpec
{
    const char* name = "";
    double durationSeconds = 4.0;
};

struct BehaviorCheck
{
    std::string name;
    bool passed = true;
    double baseline = 0.0;
    double candidate = 0.0;
    double threshold = 0.0;
    std::string detail;
};

enum class SignalKind
{
    impulse,
    sineSweep,
    padChord,
    staccato,
    noiseBurst
};

StereoBuffer generateSignalBuffer (SignalKind kind, double sampleRate, double seconds)
{
    const auto numSamples = std::max (1, static_cast<int> (std::round (sampleRate * seconds)));
    StereoBuffer buffer (numSamples);
    buffer.clear();

    auto* left = buffer.getWritePointer (0);
    auto* right = buffer.getWritePointer (1);

    const auto twoPi = (2.0 * std::numbers::pi);
    std::mt19937 rng (1337u);
    std::uniform_real_distribution<float> noiseDistribution (-1.0f, 1.0f);
    double phase = 0.0;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto t = static_cast<double> (sample) / sampleRate;
        float mono = 0.0f;

        switch (kind)
        {
            case SignalKind::impulse:
            {
                const auto clickStart = static_cast<int> (sampleRate * 0.05); // avoid transport-edge truncation
                constexpr int clickLength = 64;
                if (sample >= clickStart && sample < clickStart + clickLength)
                {
                    const auto index = static_cast<float> (sample - clickStart);
                    const auto clickPhase = index / static_cast<float> (clickLength - 1);
                    const auto window = 0.5f - 0.5f * std::cos (clickPhase * (2.0f * std::numbers::pi_v<float>));
                    mono = 0.9f * window;
                }
                else
                {
                    mono = 0.0f;
                }
                break;
            }
            case SignalKind::sineSweep:
            {
                const auto startHz = 30.0;
                const auto endHz = 12000.0;
                const auto ratio = std::pow (endHz / startHz, t / seconds);
                const auto hz = startHz * ratio;
                phase += twoPi * hz / sampleRate;
                mono = static_cast<float> (0.32 * std::sin (phase));
                break;
            }
            case SignalKind::padChord:
            {
                const auto attack = std::clamp (t / 0.35, 0.0, 1.0);
                const auto release = std::clamp ((seconds - t) / 0.7, 0.0, 1.0);
                const auto env = static_cast<float> (attack * release);
                const auto root = std::sin (twoPi * 220.0 * t);
                const auto third = std::sin (twoPi * 277.18 * t);
                const auto fifth = std::sin (twoPi * 329.63 * t);
                mono = env * static_cast<float> (0.18 * root + 0.15 * third + 0.14 * fifth);
                break;
            }
            case SignalKind::staccato:
            {
                const auto hitPeriod = 0.25;
                const auto local = std::fmod (t, hitPeriod);
                const auto envelope = local < 0.12 ? std::exp (-local * 30.0) : 0.0;
                mono = static_cast<float> (0.35 * std::sin (twoPi * 330.0 * t) * envelope);
                break;
            }
            case SignalKind::noiseBurst:
            {
                const auto on = std::fmod (t, 0.6) < 0.08;
                const auto envelope = on ? std::exp (-std::fmod (t, 0.6) * 25.0) : 0.0;
                mono = static_cast<float> (0.25 * envelope) * noiseDistribution (rng);
                break;
            }
        }

        left[sample] = mono;
        right[sample] = mono * 0.98f;
    }

    return buffer;
}

bool writeWav (const std::filesystem::path& path, const StereoBuffer& buffer, double sampleRate)
{
    std::error_code error;
    std::filesystem::create_directories (path.parent_path(), error);

    std::ofstream out (path, std::ios::binary | std::ios::trunc);
    if (! out)
        return false;

    const auto writeLE = [&out] (std::uint32_t value, int bytes)
    {
        for (int byte = 0; byte < bytes; ++byte)
            out.put (static_cast<char> ((value >> (8 * byte)) & 0xff));
    };

    constexpr std::uint32_t bytesPerFrame = 6;
    const auto rate = static_cast<std::uint32_t> (std::lround (sampleRate));
    const auto dataBytes = static_cast<std::uint32_t> (buffer.getNumSamples()) * bytesPerFrame;
    out.write ("RIFF", 4);
    writeLE (36 + dataBytes, 4);
    out.write ("WAVEfmt ", 8);
    writeLE (16, 4);
    writeLE (1, 2);
    writeLE (2, 2);
    writeLE (rate, 4);
    writeLE (rate * bytesPerFrame, 4);
    writeLE (bytesPerFrame, 2);
    writeLE (24, 2);
    out.write ("data", 4);
    writeLE (dataBytes, 4);

    for (int frame = 0; frame < buffer.getNumSamples(); ++frame)
        for (int channel = 0; channel < 2; ++channel)
        {
            const auto sample = std::clamp (buffer.getReadPointer (channel)[frame], -1.0f, 1.0f);
            const auto pcm = std::lround (sample * 8388607.0);
            writeLE (static_cast<std::uint32_t> (pcm), 3);
        }

    out.close();
    return static_cast<bool> (out);
}

StereoBuffer renderThroughProcessor (double sampleRate,
                                                 int bufferSize,
                                                 const StereoBuffer& inputBuffer,
                                                 ParameterOverrides overrides,
                                                 double tailSeconds,
                                                 std::string& errorMessage)
{
    auto parameters = softlotus::defaultParameters();
    auto fx = softlotus::effects::defaultFXParameters();
    if (! configureParameters (parameters, fx, overrides, errorMessage))
        return {};

    softlotus::EffectChain processor;
    processor.reset (sampleRate, parameters, true, fx);

    const auto tailSamples = std::max (0, static_cast<int> (std::round (sampleRate * tailSeconds)));
    const auto totalSamples = inputBuffer.getNumSamples() + tailSamples;
    StereoBuffer outputBuffer (totalSamples);
    outputBuffer.clear();

    StereoBuffer blockBuffer (bufferSize);

    int processed = 0;
    while (processed < totalSamples)
    {
        const auto remaining = totalSamples - processed;
        const auto thisBlock = std::min (bufferSize, remaining);

        blockBuffer.clear();
        if (processed < inputBuffer.getNumSamples())
        {
            const auto sourceSamples = std::min (thisBlock, inputBuffer.getNumSamples() - processed);
            for (int channel = 0; channel < 2; ++channel)
                blockBuffer.copyFrom (channel, 0, inputBuffer, processed, sourceSamples);
        }

        blockBuffer.process (processor, parameters, thisBlock);

        for (int channel = 0; channel < 2; ++channel)
            outputBuffer.copyFrom (channel, processed, blockBuffer, 0, thisBlock);

        processed += thisBlock;
    }

    return outputBuffer;
}

struct AudioFeatures
{
    double rms = 0.0;
    double tailRms = 0.0;
    double attackRms = 0.0;
    double brightnessProxy = 0.0;
    int onsetSample = -1;
    int lastActiveSample = -1;
};

double getMonoSample (const StereoBuffer& buffer, int sampleIndex)
{
    const auto left = buffer.getReadPointer (0);
    const auto right = buffer.getReadPointer (1);
    const auto rightSample = right != nullptr ? right[sampleIndex] : left[sampleIndex];
    return 0.5 * (static_cast<double> (left[sampleIndex]) + static_cast<double> (rightSample));
}

AudioFeatures analyseBuffer (const StereoBuffer& buffer, double sampleRate, double attackSeconds, double tailSeconds)
{
    AudioFeatures features;
    const auto numSamples = buffer.getNumSamples();
    if (numSamples <= 1)
        return features;

    const auto attackEnd = std::clamp (static_cast<int> (std::round (sampleRate * attackSeconds)), 0, numSamples);
    const auto tailStart = std::clamp (static_cast<int> (std::round (sampleRate * tailSeconds)), 0, numSamples - 1);
    double total = 0.0;
    double attackTotal = 0.0;
    double tailTotal = 0.0;
    double diffTotal = 0.0;
    double peak = 0.0;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto current = getMonoSample (buffer, sample);
        peak = std::max (peak, std::abs (current));
        total += current * current;

        if (sample < attackEnd)
            attackTotal += current * current;

        if (sample >= tailStart)
            tailTotal += current * current;

        if (sample > 0)
        {
            const auto previous = getMonoSample (buffer, sample - 1);
            const auto diff = current - previous;
            diffTotal += diff * diff;
        }
    }

    features.rms = std::sqrt (total / static_cast<double> (numSamples));
    features.attackRms = attackEnd > 0 ? std::sqrt (attackTotal / static_cast<double> (attackEnd)) : 0.0;
    const auto tailSamples = numSamples - tailStart;
    features.tailRms = tailSamples > 0 ? std::sqrt (tailTotal / static_cast<double> (tailSamples)) : 0.0;
    features.brightnessProxy = features.rms > 0.0 ? std::sqrt (diffTotal / static_cast<double> (numSamples - 1)) / features.rms : 0.0;

    const auto threshold = peak * 0.02;
    for (int sample = 0; sample < numSamples; ++sample)
    {
        if (std::abs (getMonoSample (buffer, sample)) >= threshold)
        {
            features.onsetSample = sample;
            break;
        }
    }

    for (int sample = numSamples - 1; sample >= 0; --sample)
    {
        if (std::abs (getMonoSample (buffer, sample)) >= threshold)
        {
            features.lastActiveSample = sample;
            break;
        }
    }

    return features;
}

BehaviorCheck makeGreaterThanCheck (const std::string& name, double baseline, double candidate, double threshold)
{
    BehaviorCheck check;
    check.name = name;
    check.baseline = baseline;
    check.candidate = candidate;
    check.threshold = threshold;
    check.passed = candidate >= baseline * threshold;
    if (! check.passed)
    {
        std::ostringstream detail;
        detail << "expected >= " << (baseline * threshold) << ", got " << candidate;
        check.detail = detail.str();
    }
    return check;
}

BehaviorCheck makeDeltaCheck (const std::string& name, double baseline, double candidate, double minDelta)
{
    BehaviorCheck check;
    check.name = name;
    check.baseline = baseline;
    check.candidate = candidate;
    check.threshold = minDelta;
    check.passed = (candidate - baseline) >= minDelta;
    if (! check.passed)
    {
        std::ostringstream detail;
        detail << "expected delta >= " << minDelta << ", got " << (candidate - baseline);
        check.detail = detail.str();
    }
    return check;
}

std::vector<BehaviorCheck> runBehaviorChecks (std::string& errorMessage)
{
    const auto mixZeroInput = generateSignalBuffer (SignalKind::padChord, 48000.0, 4.0);
    const auto impulseInput = generateSignalBuffer (SignalKind::impulse, 48000.0, 2.0);
    const auto staccatoInput = generateSignalBuffer (SignalKind::staccato, 48000.0, 4.0);
    const auto toneInput = generateSignalBuffer (SignalKind::noiseBurst, 48000.0, 4.0);

    std::vector<BehaviorCheck> checks;
    checks.reserve (6);

    auto render = [&] (const StereoBuffer& input, ParameterOverrides overrides, double tailSeconds) -> StereoBuffer
    {
        return renderThroughProcessor (48000.0, 256, input, overrides, tailSeconds, errorMessage);
    };

    const auto wetMix0 = render (mixZeroInput,
                                 {
                                     { "reverbMix", 0.0f },
                                     { "decay", 12.0f },
                                     { "symMix", 90.0f },
                                     { "delayOn", 0.0f },
                                     { "compLevel", 0.0f },
                                     { "eqHigh", 10.0f },
                                     { "predelay", 20.0f },
                                 },
                                 4.0);
    if (wetMix0.getNumSamples() == 0)
        return {};

    const auto wetMix100 = render (mixZeroInput,
                                   {
                                       { "reverbMix", 100.0f },
                                       { "decay", 12.0f },
                                       { "symMix", 90.0f },
                                       { "delayOn", 0.0f },
                                       { "compLevel", 0.0f },
                                       { "eqHigh", 10.0f },
                                       { "predelay", 20.0f },
                                   },
                                   4.0);
    if (wetMix100.getNumSamples() == 0)
        return {};

    // The input lasts four seconds. Measure after it and the short modulation taps end.
    const auto mix0Metrics = analyseBuffer (wetMix0, 48000.0, 1.0, 4.1);
    const auto mix100Metrics = analyseBuffer (wetMix100, 48000.0, 1.0, 4.1);
    {
        BehaviorCheck check;
        check.name = "mix_tail_rms";
        check.baseline = mix0Metrics.tailRms;
        check.candidate = mix100Metrics.tailRms;
        check.threshold = 1.8;
        check.passed = mix100Metrics.tailRms >= std::max (mix0Metrics.tailRms * 1.8, 0.005);
        if (! check.passed)
        {
            std::ostringstream detail;
            detail << "expected tailRms >= " << std::max (mix0Metrics.tailRms * 1.8, 0.005) << ", got " << mix100Metrics.tailRms;
            check.detail = detail.str();
        }
        checks.push_back (std::move (check));
    }

    const auto preDelay0 = render (impulseInput,
                                   {
                                       { "reverbMix", 100.0f },
                                       { "decay", 8.0f },
                                       { "symMix", 0.0f },
                                       { "feedback", 0.0f },
                                       { "compLevel", 0.0f },
                                       { "eqHigh", 0.0f },
                                       { "predelay", 0.0f },
                                   },
                                   3.0);
    const auto preDelay80 = render (impulseInput,
                                    {
                                        { "reverbMix", 100.0f },
                                        { "decay", 8.0f },
                                        { "symMix", 0.0f },
                                        { "feedback", 0.0f },
                                        { "compLevel", 0.0f },
                                        { "eqHigh", 0.0f },
                                        { "predelay", 80.0f },
                                    },
                                    3.0);
    if (preDelay0.getNumSamples() == 0 || preDelay80.getNumSamples() == 0)
        return {};

    const auto preDelay0Metrics = analyseBuffer (preDelay0, 48000.0, 0.15, 2.0);
    const auto preDelay80Metrics = analyseBuffer (preDelay80, 48000.0, 0.15, 2.0);
    const auto preDelay0Ms = preDelay0Metrics.onsetSample >= 0 ? (1000.0 * preDelay0Metrics.onsetSample) / 48000.0 : 0.0;
    const auto preDelay80Ms = preDelay80Metrics.onsetSample >= 0 ? (1000.0 * preDelay80Metrics.onsetSample) / 48000.0 : 0.0;
    checks.push_back (makeDeltaCheck ("predelay_onset_ms", preDelay0Ms, preDelay80Ms, 20.0));

    const auto compLow = render (staccatoInput,
                               {
                                   { "reverbMix", 100.0f },
                                   { "decay", 10.0f },
                                   { "symMix", 75.0f },
                                   { "feedback", 42.0f },
                                   { "compLevel", 0.0f },
                                   { "eqHigh", 12.0f },
                                   { "predelay", 20.0f },
                               },
                               4.0);
    const auto compHigh = render (staccatoInput,
                                 {
                                     { "reverbMix", 100.0f },
                                     { "decay", 10.0f },
                                     { "symMix", 75.0f },
                                     { "feedback", 42.0f },
                                     { "compLevel", 12.0f },
                                     { "eqHigh", 12.0f },
                                     { "predelay", 20.0f },
                                 },
                                 4.0);
    if (compLow.getNumSamples() == 0 || compHigh.getNumSamples() == 0)
        return {};

    const auto compLowMetrics = analyseBuffer (compLow, 48000.0, 0.15, 3.0);
    const auto compHighMetrics = analyseBuffer (compHigh, 48000.0, 0.15, 3.0);
    checks.push_back (makeGreaterThanCheck ("compressor_level_rms", compLowMetrics.attackRms, compHighMetrics.attackRms, 1.1));

    const auto toneLow = render (toneInput,
                                 {
                                     { "reverbMix", 100.0f },
                                     { "decay", 8.0f },
                                     { "symMix", 50.0f },
                                     { "feedback", 30.0f },
                                     { "compLevel", 0.0f },
                                     { "eqHigh", -15.0f },
                                     { "predelay", 20.0f },
                                 },
                                 4.0);
    const auto toneHigh = render (toneInput,
                                  {
                                      { "reverbMix", 100.0f },
                                      { "decay", 8.0f },
                                      { "symMix", 50.0f },
                                      { "feedback", 30.0f },
                                      { "compLevel", 0.0f },
                                      { "eqHigh", 15.0f },
                                      { "predelay", 20.0f },
                                  },
                                  4.0);
    if (toneLow.getNumSamples() == 0 || toneHigh.getNumSamples() == 0)
        return {};

    const auto toneLowMetrics = analyseBuffer (toneLow, 48000.0, 1.0, 3.0);
    const auto toneHighMetrics = analyseBuffer (toneHigh, 48000.0, 1.0, 3.0);
    checks.push_back (makeGreaterThanCheck ("eq_brightness_proxy", toneLowMetrics.brightnessProxy, toneHighMetrics.brightnessProxy, 1.05));

    const auto symLow = render (mixZeroInput, {{ "symLevel", -12.0f }}, 4.0);
    const auto symHigh = render (mixZeroInput, {{ "symLevel", 5.0f }}, 4.0);
    if (symLow.getNumSamples() == 0 || symHigh.getNumSamples() == 0)
        return {};
    checks.push_back (makeGreaterThanCheck ("symphonic_level_rms",
        analyseBuffer (symLow, 48000.0, 1.0, 3.0).tailRms,
        analyseBuffer (symHigh, 48000.0, 1.0, 3.0).tailRms, 1.5));

    // Keep the hall short enough to measure the decay of the echo feedback.
    const auto feedbackLow = render (mixZeroInput,
                                     {
                                         { "reverbMix", 100.0f },
                                         { "decay", 0.5f },
                                         { "symMix", 70.0f },
                                         { "feedback", 10.0f },
                                         { "compLevel", 0.0f },
                                         { "eqHigh", 10.0f },
                                         { "predelay", 20.0f },
                                     },
                                     4.0);
    const auto feedbackHigh = render (mixZeroInput,
                                      {
                                          { "reverbMix", 100.0f },
                                          { "decay", 0.5f },
                                          { "symMix", 70.0f },
                                          { "feedback", 55.0f },
                                          { "compLevel", 0.0f },
                                          { "eqHigh", 10.0f },
                                          { "predelay", 20.0f },
                                      },
                                      4.0);
    if (feedbackLow.getNumSamples() == 0 || feedbackHigh.getNumSamples() == 0)
        return {};

    const auto feedbackLowMetrics = analyseBuffer (feedbackLow, 48000.0, 1.0, 3.0);
    const auto feedbackHighMetrics = analyseBuffer (feedbackHigh, 48000.0, 1.0, 3.0);
    const auto feedbackLowMs = feedbackLowMetrics.lastActiveSample >= 0 ? (1000.0 * feedbackLowMetrics.lastActiveSample) / 48000.0 : 0.0;
    const auto feedbackHighMs = feedbackHighMetrics.lastActiveSample >= 0 ? (1000.0 * feedbackHighMetrics.lastActiveSample) / 48000.0 : 0.0;
    checks.push_back (makeDeltaCheck ("feedback_decay_ms", feedbackLowMs, feedbackHighMs, 80.0));

    return checks;
}

bool writeBehaviorReport (const std::filesystem::path& reportPath, const std::vector<BehaviorCheck>& checks)
{
    std::error_code error;
    std::filesystem::create_directories (reportPath.parent_path(), error);

    std::ofstream out (reportPath);
    if (! out.is_open())
        return false;

    out << "# Parameter response checks\n\n";
    out << "name,passed,baseline,candidate,threshold,detail\n";
    for (const auto& check : checks)
    {
        out << check.name << ","
            << (check.passed ? "true" : "false") << ","
            << check.baseline << ","
            << check.candidate << ","
            << check.threshold << ","
            << check.detail << "\n";
    }

    out << "\n## Summary\n\n";
    for (const auto& check : checks)
        out << "- " << check.name << ": " << (check.passed ? "PASS" : "FAIL") << "\n";

    out.close();
    return static_cast<bool> (out);
}

bool renderListeningAssets (const std::filesystem::path& renderRoot, std::string& errorMessage)
{
    const std::array<RenderSpec, 5> specs {{
        { "impulse", 3.0 },
        { "sine_sweep", 4.0 },
        { "pad_chord", 4.0 },
        { "staccato", 4.0 },
        { "noise_burst", 4.0 }
    }};

    const std::array<double, 2> sampleRates { 48000.0, 96000.0 };
    constexpr int bufferSize = 256;

    for (const auto sampleRate : sampleRates)
    {
        std::ostringstream rateFolder;
        rateFolder << static_cast<int> (sampleRate * 0.001) << "k";
        const auto folder = renderRoot / rateFolder.str();

        for (const auto& spec : specs)
        {
            SignalKind kind = SignalKind::impulse;
            if (std::string (spec.name) == "sine_sweep") kind = SignalKind::sineSweep;
            if (std::string (spec.name) == "pad_chord") kind = SignalKind::padChord;
            if (std::string (spec.name) == "staccato") kind = SignalKind::staccato;
            if (std::string (spec.name) == "noise_burst") kind = SignalKind::noiseBurst;

            const auto input = generateSignalBuffer (kind, sampleRate, spec.durationSeconds);
            if (input.getNumSamples() == 0)
            {
                errorMessage = "empty_input_buffer";
                return false;
            }

            const auto output = renderThroughProcessor (sampleRate,
                                                        bufferSize,
                                                        input,
                                                        {
                                                            { "reverbMix", 100.0f },
                                                            { "decay", 12.0f },
                                                            { "symMix", 90.0f },
                                                            { "feedback", 48.0f },
                                                            { "compLevel", 0.0f },
                                                            { "eqHigh", 15.0f },
                                                            { "predelay", 24.0f },
                                                        },
                                                        4.0,
                                                        errorMessage);
            if (output.getNumSamples() == 0)
            {
                if (errorMessage.empty())
                    errorMessage = "plugin_render_failed";
                return false;
            }

            const auto inputFile = folder / ("input_" + std::string (spec.name) + ".wav");
            const auto outputFile = folder / ("output_" + std::string (spec.name) + ".wav");

            if (! writeWav (inputFile, input, sampleRate) || ! writeWav (outputFile, output, sampleRate))
            {
                errorMessage = "wav_write_failed";
                return false;
            }
        }
    }

    return true;
}

bool writeListeningChecklist (const std::filesystem::path& checklistPath, const std::filesystem::path& renderRoot)
{
    std::error_code error;
    std::filesystem::create_directories (checklistPath.parent_path(), error);

    std::ofstream out (checklistPath);
    if (! out.is_open())
        return false;

    out << "# Listening review suggestion (beta-preview)\n\n";
    out << "- Render root: `" << renderRoot.string() << "`\n";
    out << "- Files: `48k/` and `96k/` contain `input_*.wav` + `output_*.wav`\n\n";
    out << "- Output renders use the Soft Lotus Reverb effect chain with +4s tail flush.\n\n";
    out << "## What to listen for\n\n";
    out << "1. Listen to the Symphonic movement as the reverb tail decays\n";
    out << "2. No runaway feedback, crackle, or unstable clipping tails\n";
    out << "3. Upward airy tail quality remains musical across 48k/96k\n";
    out << "4. No obvious parameter-zipper style artifacts on repeated material\n";

    out.close();
    return static_cast<bool> (out);
}
}

int runBehaviorBenchmark (const Options& options)
{
    const auto& renderDirectory = options.render;
    const auto& checklistPath = options.checklist;
    const auto& behaviorReportPath = options.report;
    std::string renderError;
    if (! renderListeningAssets (renderDirectory, renderError))
    {
        std::cerr << "Failed to render listening assets: " << renderError << "\n";
        return 1;
    }

    if (! writeListeningChecklist (checklistPath, renderDirectory))
    {
        std::cerr << "Failed to write listening checklist: " << checklistPath << "\n";
        return 1;
    }

    std::string behaviorError;
    const auto behaviorChecks = runBehaviorChecks (behaviorError);
    if (! behaviorError.empty())
    {
        std::cerr << "Failed to run behavior checks: " << behaviorError << "\n";
        return 1;
    }

    if (! writeBehaviorReport (behaviorReportPath, behaviorChecks))
    {
        std::cerr << "Failed to write behavior report: " << behaviorReportPath << "\n";
        return 1;
    }

    bool behaviorPassed = true;
    for (const auto& check : behaviorChecks)
    {
        behaviorPassed = behaviorPassed && check.passed;
        std::cout << "behavior " << check.name << ": " << (check.passed ? "PASS" : "FAIL");
        if (! check.passed)
            std::cout << " (" << check.detail << ")";
        std::cout << "\n";
    }

    std::cout << "Audio: " << renderDirectory << "\n";
    std::cout << "Checklist: " << checklistPath << "\n";
    std::cout << "Behavior report: " << behaviorReportPath << "\n";
    return behaviorPassed ? 0 : 2;
}
}
