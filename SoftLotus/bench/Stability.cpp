#include "../dsp/EffectChain.h"

#include <iostream>
#include <random>

namespace
{
using namespace softlotus;
constexpr int seconds = 600;
constexpr std::array blocks { 64, 128, 256, 512, 137 };

bool exercise (int rate)
{
    std::array<EffectChain, 3> chains;
    std::array<float, 512> left, right;
    float* channels[] { left.data(), right.data() };
    std::array<float, chains.size()> peaks {};
    std::mt19937 random (rate);
    int switches = 0;
    for (int offset = 0, block = 0; offset < seconds * rate; ++block)
    {
        const int frames = std::min (blocks[block % blocks.size()], seconds * rate - offset);
        for (int i = 0; i < static_cast<int> (chains.size()); ++i)
        {
            auto& chain = chains[i];
            // Different recall periods keep the three instances out of phase.
            const int period = 7 + 13 * i;
            const auto& patch = factoryPresets[(block / period + i) % factoryPresets.size()];
            if (block == 0) chain.reset (rate, patch.settings, true, patch.fx);
            else if (block % period == 0) ++switches;

            auto params = patch.settings;
            auto fx = patch.fx;
            const float sweep = std::abs ((block + 71 * i) % 200 - 100);
            params[preDelay] = sweep;
            params[feedback] = 100 - sweep;
            fx[effects::symDepth] = sweep;
            chain.setFXParameters (fx);
            for (int j = 0; j < frames; ++j)
            {
                const bool silent = ((offset + j) / rate + i) % 10 == 9;
                left[j] = silent ? 0.f : static_cast<float> (random() >> 8) / 8388608.f - 1.f;
                right[j] = -left[j] * .6f;
            }
            chain.process (channels, 2, channels, 2, frames, params);
            for (auto* channel : channels)
                for (int j = 0; j < frames; ++j)
                {
                    const auto magnitude = std::abs (channel[j]);
                    if (!(magnitude <= 1.f))
                    {
                        std::cerr << rate << " Hz instance " << i << " frame " << offset + j
                                  << " invalid output " << channel[j] << '\n';
                        return false;
                    }
                    peaks[i] = std::max (peaks[i], magnitude);
                }
        }
        offset += frames;
    }
    std::cout << rate << " Hz, " << seconds << " s per instance, " << switches << " recalls, peaks";
    for (const auto peak : peaks) std::cout << " " << peak;
    std::cout << std::endl;
    return *std::min_element (peaks.begin(), peaks.end()) > 0;
}
}

int main()
{
    return exercise (48000) && exercise (96000) ? 0 : 1;
}
