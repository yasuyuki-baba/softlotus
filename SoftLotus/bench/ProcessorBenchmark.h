#pragma once

#include "../dsp/EffectChain.h"
#include "BlockTiming.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace softlotus::bench
{
struct Thresholds
{
    CpuLimits cpu48k { 5.0, 8.0 };
    CpuLimits cpu96k { 9.0, 14.0 };
    double latencyMilliseconds = 20.0;
};

struct Options
{
    Thresholds thresholds;
    std::vector<double> sampleRates { 48000., 96000. };
    std::vector<int> bufferSizes { 256, 128 };
    std::filesystem::path output = "benchmarks/metrics.csv";
    std::filesystem::path render, checklist, report;
    bool behaviorOnly = false;
    bool spikeCheck = false;
};

class StereoBuffer
{
public:
    StereoBuffer() = default;

    explicit StereoBuffer (int frames)
        : channels { std::vector<float> (frames), std::vector<float> (frames) }
    {
    }

    int getNumSamples() const { return static_cast<int> (channels[0].size()); }
    float* getWritePointer (int channel) { return channels[channel].data(); }
    const float* getReadPointer (int channel) const { return channels[channel].data(); }

    void clear()
    {
        for (auto& channel : channels)
            std::fill (channel.begin(), channel.end(), 0.0f);
    }

    void copyFrom (int channel, int start, const StereoBuffer& source, int sourceStart, int frames)
    {
        std::copy_n (source.getReadPointer (channel) + sourceStart, frames,
                     getWritePointer (channel) + start);
    }

    void process (softlotus::EffectChain& dsp, const softlotus::Parameters& parameters, int frames)
    {
        float* pointers[] { getWritePointer (0), getWritePointer (1) };
        dsp.process (pointers, 2, pointers, 2, frames, parameters);
    }

private:
    std::array<std::vector<float>, 2> channels;
};

using ParameterOverrides = std::initializer_list<std::pair<const char*, float>>;

bool configureParameters (Parameters& parameters, effects::FXParameters& fx,
                          ParameterOverrides overrides, std::string& errorMessage);
int runTimingBenchmark (const Options& options);
int runBehaviorBenchmark (const Options& options);
}
