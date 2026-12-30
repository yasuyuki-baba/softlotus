#include "ProcessorBenchmark.h"

#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <optional>
#include <sstream>
#include <stdexcept>

namespace softlotus::bench
{
namespace
{
struct CaseConfig
{
    std::string name;
    double sampleRate = 48000.0;
    int bufferSize = 256;
    int seconds = 8;
    bool enforceCpuThreshold = true;
    bool stressPreset = false;
    int program = -1;
    bool silence = false;
    bool bypass = false;
    bool arithmeticOnly = false;
};

struct CaseResult
{
    std::string name;
    double sampleRate = 0.0;
    int bufferSize = 0;
    double latencyMilliseconds = 0.0;
    int overruns = 0;
    bool passed = true;
    std::string failReason;
    Distribution wall {};
    std::optional<ThreadTiming> thread;
    size_t peakBlock = 0;
};

std::string sampleRateTag (double sampleRate)
{
    const auto rounded = static_cast<int> (std::round (sampleRate));
    if (rounded == 44100)
        return "44k1";
    if (rounded == 48000)
        return "48k";
    if (rounded == 96000)
        return "96k";

    std::ostringstream tag;
    tag << rounded << "hz";
    return tag.str();
}

std::vector<CaseConfig> buildCases (const std::vector<double>& sampleRates,
                                    const std::vector<int>& bufferSizes, bool spikeCheck)
{
    std::vector<CaseConfig> cases;
    cases.reserve (sampleRates.size() * bufferSizes.size() * (softlotus::factoryPresets.size() + 4));

    for (const auto sampleRate : sampleRates)
    {
        for (const auto bufferSize : bufferSizes)
        {
            const auto rateTag = sampleRateTag (sampleRate);
            const auto cpuGate = ((std::abs (sampleRate - 48000.0) < 1.0 || std::abs (sampleRate - 96000.0) < 1.0)
                                  && bufferSize == 256);

            if (spikeCheck)
            {
                // Rotate the order so no workload always runs first.
                struct Workload { const char* label; int program; bool arithmetic; };
                constexpr Workload workloads[] { { "velvet_haze", 4, false }, { "soft_lotus", 0, false },
                                                 { "arithmetic", 0, true } };
                for (int round = 0; round < 10; ++round)
                    for (size_t j = 0; j < std::size (workloads); ++j)
                    {
                        const auto& work = workloads[(round + j) % std::size (workloads)];
                        const auto name = std::string (work.label) + "_" + rateTag + "_"
                                        + std::to_string (bufferSize) + "_" + std::to_string (round);
                        cases.push_back ({ .name = name, .sampleRate = sampleRate, .bufferSize = bufferSize,
                                           .enforceCpuThreshold = cpuGate && !work.arithmetic,
                                           .program = work.program, .arithmeticOnly = work.arithmetic });
                    }
                continue;
            }

            cases.push_back ({ "reference_" + rateTag + "_" + std::to_string (bufferSize),
                               sampleRate,
                               bufferSize,
                               8,
                               cpuGate,
                               false });
            cases.push_back ({ "stress_" + rateTag + "_" + std::to_string (bufferSize),
                               sampleRate,
                               bufferSize,
                               8,
                               false,
                               true });
            cases.push_back ({ "silence_" + rateTag + "_" + std::to_string (bufferSize),
                               sampleRate, bufferSize, 8, false, false, 0, true });
            cases.push_back ({ "bypass_" + rateTag + "_" + std::to_string (bufferSize),
                               sampleRate, bufferSize, 8, false, false, 0, false, true });
            constexpr std::array names { "soft_lotus_", "lotus_choir_", "endless_bloom_", "prism_drift_",
                                         "velvet_haze_", "crystal_rain_" };
            static_assert (names.size() == softlotus::factoryPresets.size());
            for (int program = 0; program < static_cast<int> (softlotus::factoryPresets.size()); ++program)
                cases.push_back ({ std::string (names.at (program)) + rateTag + "_"
                                   + std::to_string (bufferSize), sampleRate, bufferSize, 8, cpuGate, false, program });
        }
    }

    return cases;
}

bool configurePreset (softlotus::Parameters& parameters, softlotus::effects::FXParameters& fx, bool stressPreset, std::string& errorMessage)
{
    if (stressPreset)
    {
        return configureParameters (parameters, fx,
                                    {
                                        { "reverbMix", 100.0f },
                                        { "decay", 12.0f },
                                        { "symMix", 90.0f },
                                        { "feedback", 48.0f },
                                        { "compLevel", 0.0f },
                                        { "eqHigh", 15.0f },
                                        { "predelay", 24.0f },
                                    },
                                    errorMessage);
    }

    return configureParameters (parameters, fx,
                                {
                                    { "reverbMix", 35.0f },
                                    { "decay", 8.0f },
                                    { "symMix", 45.0f },
                                    { "feedback", 35.0f },
                                    { "compLevel", 30.0f },
                                    { "eqHigh", 10.0f },
                                    { "predelay", 20.0f },
                                },
                                errorMessage);
}

CaseResult runCase (const CaseConfig& config, const Thresholds& thresholds)
{
    auto parameters = softlotus::defaultParameters();
    auto fx = softlotus::effects::defaultFXParameters();
    std::string parameterError;
    if (config.program >= 0)
    {
        const auto& patch = softlotus::factoryPresets[config.program];
        parameters = patch.settings;
        fx = patch.fx;
        if (config.bypass)
        {
            using namespace softlotus::effects;
            for (auto id : { compOn, eqOn, delayOn, reverbOn, symOn }) fx[id] = 0;
        }
    }
    else if (! configurePreset (parameters, fx, config.stressPreset, parameterError))
        return { config.name, config.sampleRate, config.bufferSize, 0.0, 0, false, parameterError, {}, {} };

    softlotus::EffectChain processor;
    processor.reset (config.sampleRate, parameters, true, fx);
    StereoBuffer buffer (config.bufferSize);

    const auto totalBlocks = static_cast<int> ((config.sampleRate * static_cast<double> (config.seconds)) / static_cast<double> (config.bufferSize));
    const auto warmupBlocks = static_cast<int> (config.sampleRate / static_cast<double> (config.bufferSize));

    double phase = 0.0;
    const auto twoPi = (2.0 * std::numbers::pi);
    const auto baseIncrement = twoPi * 220.0 / config.sampleRate;
    const auto blockDurationSeconds = static_cast<double> (config.bufferSize) / config.sampleRate;

    std::vector<double> wall, cpu;
    wall.reserve (totalBlocks);
    cpu.reserve (totalBlocks);
    const double percent = 100.0 / blockDurationSeconds;
    int overruns = 0;

    for (int block = 0; block < totalBlocks + warmupBlocks; ++block)
    {
        auto* left = buffer.getWritePointer (0);
        auto* right = buffer.getWritePointer (1);

        for (int sample = 0; sample < config.bufferSize; ++sample)
        {
            const auto mod = 0.45 + 0.55 * std::sin (phase * 0.125);
            const auto burst = ((sample + block * config.bufferSize) % 4096) < 384 ? 0.35 : 0.0;
            const auto signal = config.silence ? 0.f : static_cast<float> (0.22 * std::sin (phase) * mod + burst);
            left[sample] = signal;
            right[sample] = signal * 0.92f;
            phase += baseIncrement;
            if (phase >= twoPi)
                phase -= twoPi;
        }

        const auto cpuStart = threadSeconds();
        const auto start = std::chrono::steady_clock::now();
        if (config.arithmeticOnly)
        {
            // A fixed dependency chain without DSP, buffer wrap or mode changes.
            // Keep the result observable even under whole-program optimization.
            float value = left[0];
            for (int i = 0; i < config.bufferSize; ++i)
                for (int j = 0; j < 150; ++j)
                    value = value * .9999f + .001f;
            [[maybe_unused]] volatile float sink = value;
        }
        else
            buffer.process (processor, parameters, config.bufferSize);
        const auto end = std::chrono::steady_clock::now();
        const auto cpuEnd = threadSeconds();
        const auto blockProcessingSeconds = std::chrono::duration<double> (end - start).count();

        if (block < warmupBlocks)
            continue;

        wall.push_back (blockProcessingSeconds * percent);
        if (cpuStart >= 0 && cpuEnd >= cpuStart)
            cpu.push_back ((cpuEnd - cpuStart) * percent);
        if (blockProcessingSeconds > blockDurationSeconds)
            ++overruns;
    }

    CaseResult result;
    result.name = config.name;
    result.sampleRate = config.sampleRate;
    result.bufferSize = config.bufferSize;
    result.peakBlock = std::max_element (wall.begin(), wall.end()) - wall.begin();
    result.thread = summarizeThread (wall, cpu);
    result.wall = summarize (wall);
    result.latencyMilliseconds = (static_cast<double> (processor.latencySamples()) * 1000.0) / config.sampleRate;
    result.overruns = overruns;

    if (result.latencyMilliseconds > thresholds.latencyMilliseconds) result.failReason = "latency";

    if (config.enforceCpuThreshold)
    {
        const auto is48k = std::abs (config.sampleRate - 48000.0) < 1.0;
        const auto& limits = is48k ? thresholds.cpu48k : thresholds.cpu96k;
        const auto failures = limits.failures (result.wall);
        if (!result.failReason.empty() && !failures.empty()) result.failReason += ',';
        result.failReason += failures;
    }
    result.passed = result.failReason.empty();
    return result;
}

bool writeCsv (const std::filesystem::path& outputPath, const std::vector<CaseResult>& results)
{
    std::error_code error;
    std::filesystem::create_directories (outputPath.parent_path(), error);

    std::ofstream out (outputPath);
    if (! out.is_open())
        return false;

    out << "case,sample_rate,buffer_size,avg_cpu_percent,peak_cpu_percent,latency_ms,overruns,passed,fail_reason,"
           "wall_p99_percent,wall_p999_percent,thread_avg_percent,thread_p99_percent,thread_p999_percent,"
           "thread_peak_percent,thread_at_wall_peak_percent,thread_overruns,peak_block\n";
    for (const auto& result : results)
    {
        out << result.name << ","
            << result.sampleRate << ","
            << result.bufferSize << ","
            << result.wall.average << ","
            << result.wall.peak << ","
            << result.latencyMilliseconds << ","
            << result.overruns << ","
            << (result.passed ? "true" : "false") << ","
            << std::quoted (result.failReason) << "," << result.wall.p99 << "," << result.wall.p999 << ",";
        if (result.thread)
        {
            const auto& t = *result.thread;
            out << t.cpu.average << "," << t.cpu.p99 << "," << t.cpu.p999 << "," << t.cpu.peak << "," << t.cpuAtWallPeak << "," << t.overruns;
        }
        else out << ",,,,,";
        out << "," << result.peakBlock << "\n";
    }

    out.close();
    return static_cast<bool> (out);
}
}

int runTimingBenchmark (const Options& options)
{
    const auto cases = buildCases (options.sampleRates, options.bufferSizes, options.spikeCheck);
    for (const auto& config : cases)
        if (config.bufferSize > config.sampleRate * config.seconds)
            throw std::invalid_argument ("--buffer-sizes must allow at least one measured block for " + config.name);

    std::vector<CaseResult> results;
    results.reserve (cases.size());

    bool allPassed = true;
    for (const auto& config : cases)
    {
        auto result = runCase (config, options.thresholds);
        std::cout << result.name
                  << " | avg wall: " << std::fixed << std::setprecision (4) << result.wall.average
                  << "% | wall p99/p99.9: " << result.wall.p99 << "%/" << result.wall.p999
                  << "% | peak wall: " << result.wall.peak << "%";
        if (result.thread)
            std::cout << " | thread at wall peak: " << result.thread->cpuAtWallPeak << "%";
        std::cout << " | latency: " << result.latencyMilliseconds
                  << "ms | overruns: " << result.overruns
                  << " | " << (result.passed ? "PASS" : "FAIL");

        if (! result.passed)
            std::cout << " (" << result.failReason << ")";
        std::cout << "\n";

        allPassed = allPassed && result.passed;
        results.push_back (std::move (result));
    }

    if (! writeCsv (options.output, results))
    {
        std::cerr << "Failed to write benchmark CSV: " << options.output << "\n";
        return 1;
    }

    std::cout << "CSV: " << options.output << "\n";
    return allPassed ? 0 : 2;
}
}
