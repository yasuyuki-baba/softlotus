#pragma once

#include "../Parameters.h"

namespace softlotus::visualization
{
// Artistic diffusion controls, not a physical stereo/impulse-response plot.
// Order: spread, height, density, hue, separation, contour, asymmetry, softness.
using DiffusionShape = std::array<float, 8>;
inline DiffusionShape diffusionShape (const std::array<float, static_cast<int> (parameterCount) + effects::fxParameterCount>& values)
{
    using namespace effects;
    const auto unit = [] (float value, const auto& spec) {
        return std::isfinite (value) ? std::clamp ((value - spec.minimum) / (spec.maximum - spec.minimum), 0.f, 1.f) : .5f;
    };
    const auto core = [&] (Parameter id) { return unit (values[id], parameterSpecs[id]); };
    const auto fx = [&] (FXParameter id) { return unit (values[static_cast<int> (parameterCount) + id], fxSpecs[id]); };
    const float c = .15f + .85f * fx (compOn), e = .15f + .85f * fx (eqOn), d = .15f + .85f * fx (delayOn);
    const float r = .15f + .85f * fx (reverbOn), s = .15f + .85f * fx (symOn);
    DiffusionShape shape {
        static_cast<float> (.08 + .60 * std::sqrt (core (decay)) * (.2 + .8 * fx (reverbMix)) + .10 * core (feedback) + .06 * r * fx (reverbMix)),
        static_cast<float> (.13 + .18 * fx (symMix) * fx (reverbMix) + .07 * s * fx (symDepth) + .06 * e * fx (eqLow) + .04 * r * fx (reverbHigh)),
        static_cast<float> (.35 + .16 * c * fx (compLevel) + .10 * e * fx (eqLevel) + .10 * d * fx (delayLevel) + .10 * r * fx (reverbLevel) + .10 * s * fx (symLevel) - .08 * fx (compAttack)),
        static_cast<float> (.65 * fx (symMix) * fx (reverbMix) + .15 * fx (eqMid) + .10 * e * fx (eqHigh) + .10 * r * fx (reverbHigh)),
        static_cast<float> (.15 + .35 * core (preDelay) + .20 * d * fx (delayMix) + .15 * fx (delayLeft) + .10 * c * fx (compAttack)),
        static_cast<float> (.10 + .35 * s * fx (symDepth) + .15 * fx (symDepth) + .15 * e * fx (eqMid) + .15 * c * fx (compRatio)),
        static_cast<float> (.10 + .35 * d * fx (delayRight) + .20 * d * fx (delayLeft) + .15 * s * fx (symSpeed) + .10 * e * fx (eqFrequency)),
        static_cast<float> (.20 + .20 * fx (eqLow) + .20 * fx (eqHigh) + .15 * c * fx (compThreshold) + .15 * s * fx (symMix) + .10 * d * fx (delayMix))
    };
    shape[1] += .24f * fx (reverbOn) * fx (shimmer);
    // Increase contrast without clipping away individual parameter contributions.
    for (auto& value : shape)
        value = std::clamp (.5f + .5f * std::tanh (3.f * (value - .5f)), 0.f, 1.f);
    return shape;
}
}
