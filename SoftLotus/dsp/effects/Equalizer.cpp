#include "../EffectChain.h"

namespace softlotus
{
void EffectChain::configureEQ (EQChanges changes)
{
    using namespace effects;
    const auto [initial, lowChanged, highChanged, midChanged, levelChanged] = changes;
    // Retain the destinations of other controls, even during an unfinished ramp.
    auto target = eqTarget;
    const auto shelfCoefficient = [this] (double hz, double scale) {
        const double g = std::tan (std::numbers::pi * std::min (hz / sampleRate, 0.45)) * scale;
        return static_cast<float> (g / (1.0 + g));
    };
    // Shift the poles with gain so opposite shelf settings are reciprocal.
    if (lowChanged)
    {
        target.low = decibels (fx[eqLow]);
        target.bassPole = shelfCoefficient (280.6, 1.0 / std::sqrt (target.low));
    }
    if (highChanged)
    {
        target.high = decibels (fx[eqHigh]);
        target.treblePole = shelfCoefficient (6349.6, std::sqrt (target.high));
    }
    if (levelChanged) target.level = decibels (fx[eqLevel]);
    if (midChanged) eqBellGain = std::pow (10.0, fx[eqMid] / 40.0);
    if (midChanged || eqBellFrequency != fx[eqFrequency])
    {
        // Mid gain and frequency are controls. The bandwidth is an estimate.
        eqBellFrequency = fx[eqFrequency];
        const double omega = 2.0 * std::numbers::pi * std::min (eqBellFrequency / sampleRate, 0.45);
        constexpr double midQ = 1.0;
        const double alpha = std::sin (omega) / (2.0 * midQ);
        const double denominator = 1.0 + alpha / eqBellGain;
        target.bell = {
            (1.0 + alpha * eqBellGain) / denominator,
            -2.0 * std::cos (omega) / denominator,
            (1.0 - alpha * eqBellGain) / denominator,
            (1.0 - alpha / eqBellGain) / denominator
        };
    }
    if (!initial && target == eqTarget) return;
    // A frequency sweep can retarget a shelf or level ramp already in flight.
    eqShelvesMoving = !initial && (lowChanged || highChanged || levelChanged
                                   || (eqBlend.remaining && eqShelvesMoving));
    if (initial)
    {
        eq = target;
        for (size_t i = 0; i < eq.bell.size(); ++i)
            bellCoefficients[i] = static_cast<float> (eq.bell[i]);
    }
    eqStart = eq;
    eqTarget = target;
    eqBlend.reset (initial ? 1.f : 0.f, static_cast<int> (sampleRate * 0.03));
    eqBlend.setTarget (1.f);
}

// Interpolate both channels' coefficients together. Retarget from the
// current response when another edit arrives before the ramp completes.
void EffectChain::advanceEQ()
{
    const float t = std::min (1.f, eqBlend.next());
    if (eqShelvesMoving)
    {
        eq.low = std::lerp (eqStart.low, eqTarget.low, t);
        eq.high = std::lerp (eqStart.high, eqTarget.high, t);
        eq.level = std::lerp (eqStart.level, eqTarget.level, t);
        eq.bassPole = std::lerp (eqStart.bassPole, eqTarget.bassPole, t);
        eq.treblePole = std::lerp (eqStart.treblePole, eqTarget.treblePole, t);
    }
    // Near DC the stability margin 1 + b1 + a2 is small. Repeatedly using
    // the rounded audio coefficients as the next start can erase that margin.
    if (t == 1.f)
        eq.bell = eqTarget.bell;
    else
    {
#if SOFTLOTUS_HAS_SIMD4
        const auto values = simd::interpolateFour (eqStart.bell.data(), eqTarget.bell.data(), t, eq.bell.data());
        simd::store (bellCoefficients.data(), values);
        return;
#else
        for (size_t i = 0; i < eq.bell.size(); ++i)
            eq.bell[i] = eqStart.bell[i] + t * (eqTarget.bell[i] - eqStart.bell[i]);
#endif
    }
    for (size_t i = 0; i < eq.bell.size(); ++i)
        bellCoefficients[i] = static_cast<float> (eq.bell[i]);
}

float EffectChain::equalizeInput (int channel, float input)
{
    // Trapezoidal one-pole low-pass. Its complement supplies the high shelf.
    const auto lowPass = [] (float x, float coefficient, float& state) {
        const float delta = coefficient * (x - state);
        const float low = state + delta;
        state = flushTiny (low + delta);
        return low;
    };
    input += (eq.low - 1.0f) * lowPass (input, eq.bassPole, bass[channel]);
    const auto& [b0, b1, b2, a2] = bellCoefficients;
    const float output = b0 * input + eqState1[channel];
    eqState1[channel] = flushTiny (b1 * (input - output) + eqState2[channel]);
    eqState2[channel] = flushTiny (b2 * input - a2 * output);
    const float high = output - lowPass (output, eq.treblePole, treble[channel]);
    const float result = (output + (eq.high - 1.0f) * high) * eq.level;
    if (std::isfinite (result)) return result;

    // Discard only the failed channel's recursive state before the next sample.
    bass[channel] = eqState1[channel] = eqState2[channel] = treble[channel] = 0;
    return 0;
}

}
