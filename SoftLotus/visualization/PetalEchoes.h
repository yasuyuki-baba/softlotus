#pragma once

#include "../Parameters.h"

namespace softlotus::visualization
{
// A visual pulse follows each stereo tap, then crosses to the opposite side.
// Keep a bounded number of pulses even at maximum feedback and minimum delay.
class PetalEchoes
{
public:
    using Values = std::array<float, static_cast<int> (parameterCount) + effects::fxParameterCount>;

    std::array<float, 2> advance (const Values& values, float seconds, float input)
    {
        using namespace effects;
        const auto fx = [&] (FXParameter id) { return values[static_cast<int> (parameterCount) + id]; };
        float mix = fx (delayMix) * fx (outputMix) * .0001f;
        if (fx (parallelOn) >= .5f)
            mix *= fx (parallelMix) * (100 - fx (reverbShare)) * .0001f;
        if (fx (delayOn) < .5f || mix <= 0)
        {
            *this = {};
            return {};
        }

        std::array<float, 2> peaks {};
        const float delay[] { .001f * fx (delayLeft), .001f * fx (delayRight) };
        const float gain = std::clamp (.01f * values[feedback], 0.f, maxDelayFeedback);
        const float pan = .02f * fx (delayPan);
        for (auto& tap : taps)
        {
            if (!tap.remaining) continue;
            tap.elapsed += seconds;
            // Merge repeats that land in the same display frame.
            while (tap.remaining && tap.elapsed >= delay[tap.side])
            {
                const float balance = 1 - std::max (0.f, tap.side ? -pan : pan);
                peaks[tap.side] = std::max (peaks[tap.side], tap.strength * balance * mix);
                tap.elapsed -= delay[tap.side];
                tap.side ^= 1;
                tap.strength *= gain;
                --tap.remaining;
                if (tap.strength < .06f) tap.remaining = 0;
            }
        }

        // Prefer attacks, with occasional pulses for held notes.
        sincePulse += seconds;
        if (input > .005f && sincePulse >= pulseInterval && (input > previous * 1.6f || sincePulse >= .6f))
        {
            for (int side = 0; side < 2; ++side)
            {
                taps[next] = { 0, std::sqrt (input), side, maxReturns };
                next = (next + 1) % taps.size();
            }
            sincePulse = 0;
        }
        previous = input;
        return peaks;
    }

private:
    struct Tap { float elapsed, strength; int side, remaining; };
    // Keep both sides of every pulse through the last repeat at the slowest tempo.
    static constexpr double pulseInterval = .15;
    static constexpr int maxReturns = 6;
    static constexpr size_t pulses = 1 + static_cast<size_t> (effects::maxDelaySeconds * maxReturns / pulseInterval);
    std::array<Tap, 2 * pulses> taps {};
    size_t next = 0;
    float sincePulse = 1, previous = 0;
};
}
