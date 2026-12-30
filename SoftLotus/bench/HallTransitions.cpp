#include "../dsp/EffectChain.h"
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace
{
using Clock = std::chrono::steady_clock;

// Time only the block that enters idle, including the tail's final sample.
// Silence from startup never exercises this transition.
double measure (int rate, int frames, bool bypass)
{
    using namespace softlotus;
    using namespace softlotus::effects;
    auto parameters = defaultParameters();
    parameters[decay] = .3f;
    auto fx = defaultFXParameters();
    fx[compOn] = fx[eqOn] = fx[delayOn] = fx[symOn] = 0;
    fx[reverbOn] = 1;
    EffectChain dsp;
    dsp.reset (rate, parameters, true, fx);
    std::vector<float> input (frames), left (frames), right (frames);
    float* in[] { input.data(), input.data() };
    float* out[] { left.data(), right.data() };
    const auto block = [&] { dsp.process (in, 2, out, 2, frames, parameters); };
    input[0] = .5f;
    block();
    input[0] = 0;
    if (bypass)
    {
        for (int i = 0; i < rate / (5 * frames); ++i) block();
        fx[reverbOn] = 0;
        dsp.setFXParameters (fx);
    }
    if (dsp.reverbIdle()) throw std::runtime_error ("No active tail");
    for (int i = 0; i < rate * 10 / frames; ++i)
    {
        const auto start = Clock::now();
        block();
        const auto end = Clock::now();
        if (dsp.reverbIdle())
            return std::chrono::duration<double, std::micro> (end - start).count();
    }
    throw std::runtime_error ("Reverb did not enter idle");
}
}

int main()
{
    std::cout << "rate,frames,transition,median_us,max_us,budget_us\n";
    for (int rate : { 96000, 192000 })
        for (int frames : { 64, 128 })
            for (bool bypass : { true, false })
            {
                std::array<double, 7> times {};
                for (auto& time : times) time = measure (rate, frames, bypass);
                std::sort (times.begin(), times.end());
                std::cout << rate << ',' << frames << ',' << (bypass ? "bypass" : "tail")
                          << ',' << times[times.size() / 2] << ',' << times.back()
                          << ',' << 1.e6 * frames / rate << std::endl;
            }
}
