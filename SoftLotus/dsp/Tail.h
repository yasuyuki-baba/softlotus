#pragma once

#include "../Parameters.h"
#include "Routing.h"

#include <limits>
#include <numbers>

namespace softlotus
{
// Estimate the time to -90 dB for the current controls, including the first
// echo at zero feedback. The delay alternates channels on every repeat.
inline int tailSamples (double rate, const Parameters& parameters, const effects::FXParameters& fx, double bpm = 120.)
{
    using namespace effects;
    if (!std::isfinite (rate) || rate <= 0 || fx[outputMix] == 0) return 0;

    const auto route = Routing::from (fx);
    const bool parallel = route.parallel();
    const bool space = !parallel || fx[parallelMix] > 0;
    // A stage's Level applies even to its direct path at zero Mix.
    const auto boost = [&] (FXParameter on, FXParameter level) {
        return fx[on] >= .5f ? std::max (0.f, fx[level]) : 0.f;
    };
    const double delayBoost = boost (delayOn, delayLevel);
    const double reverbBoost = boost (reverbOn, reverbLevel);
    const double symBoost = boost (symOn, symLevel);
    const double parallelBoost = boost (parallelOn, parallelLevel);
    const double inputBoost = boost (compOn, compLevel) + boost (eqOn, eqLevel)
                            + boost (eqOn, eqLow) + boost (eqOn, eqMid) + boost (eqOn, eqHigh);
    const bool delayFirst = route.order == SpaceOrder::delayFirst;

    double echo = 0, reverb = 0;
    if (space && fx[delayOn] >= .5f && fx[delayMix] > 0 && (!parallel || fx[reverbShare] < 100))
    {
        const double gain = std::clamp (.01f * parameters[feedback], 0.f, maxDelayFeedback);
        // The first feedback pass soft-clips the input. Count downstream
        // gains, including Symphonic between Delay and Reverb in Delay First.
        double attenuation = 90. + delayBoost + (delayFirst ? reverbBoost : parallelBoost);
        // Repeated bass subtraction can raise transient peaks on polarity
        // changes. Reserve up to 4 dB once, using any existing attenuation
        // on the audible return before adding more feedback passes.
        if (gain > 0)
        {
            const double trim = std::min (0.f, fx[delayLevel]) + 20. * std::log10 (.01 * fx[delayMix]);
            attenuation += std::max (0., 4. + trim);
        }
        if (fx[symOn] >= .5f && route.symphonicAfterDelay())
        {
            // At full Mix each channel sums two unit-power-normalized voices.
            // Allow for coherent peaks even at zero Depth and unity Level.
            const double peak = std::lerp (1., std::numbers::sqrt2, .01 * fx[symMix]);
            attenuation += symBoost + 20. * std::log10 (peak);
        }
        const int taps = gain > 0 ? static_cast<int> (std::ceil (attenuation / (-20. * std::log10 (gain)))) : 1;
        const auto samples = [rate] (double ms) { return std::max (1., std::round (.001 * rate * ms)); };
        const auto times = delayTimes (fx, bpm);
        const auto left = samples (times[0]), right = samples (times[1]);
        echo = (taps / 2) * (left + right) + (taps % 2) * std::max (left, right);
    }
    if (space && fx[reverbOn] >= .5f && fx[reverbMix] > 0 && (!parallel || fx[reverbShare] > 0))
    {
        // The tank is linear and the limiter follows it. Gains on the send
        // extend the tail just like return gains, in either serial order.
        const double gain = inputBoost + reverbBoost + symBoost + (parallel ? parallelBoost : delayBoost);
        // The fixed diffusers can ring for 1.48 s at minimum Decay and +30 dB.
        const double floor = 1.5 * (1. + std::max (0., gain - 30.) / 90.);
        // Sustained tones near 1.35 kHz can leave peaks about 20 dB above
        // the nominal decay curve. Scale the margin with Decay so long
        // tails have time to fall below -90 dB.
        constexpr double resonanceDb = 24.;
        const double nominal = 1.5 * parameters[decay] + .25;
        const double seconds = std::max (floor, nominal * (1. + (gain + resonanceDb) / 90.));
        reverb = rate * (.001 * fx[reverbDelay] + seconds + (fx[shimmer] > 0 ? 2.2 : 0.));
    }
    // Pre-emphasis and de-emphasis ring even with all five stages bypassed.
    double margin = .1;
    if (fx[eqOn] >= .5f && fx[eqMid] > 0)
    {
        // Near the low end the Q=1 bell decays at about pi*f/10^(dB/40)
        // nepers/s. Allow 30 ms beyond that for modulation and transitions.
        const double branchBoost = parallel ? parallelBoost + std::max (echo > 0 ? delayBoost : 0.,
                                                                        reverb > 0 ? reverbBoost : 0.)
                                            : delayBoost + reverbBoost;
        const double gain = inputBoost + symBoost + branchBoost;
        constexpr double secondsPerDbAt1Hz = .03665; // ln(10) / (20*pi)
        const double ring = (90. + gain) * secondsPerDbAt1Hz * decibels (.5f * fx[eqMid]) / fx[eqFrequency];
        margin = std::max (margin, ring + .03);
    }
    const double samples = rate * (.001 * parameters[preDelay] + margin)
                         + (parallel ? std::max (echo, reverb) : echo + reverb);
    return static_cast<int> (std::min<double> (std::numeric_limits<int>::max(), std::ceil (samples)));
}
}
