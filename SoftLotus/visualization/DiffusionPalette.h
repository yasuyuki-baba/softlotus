#pragma once

#include "../Parameters.h"

namespace softlotus::visualization
{
struct DiffusionPalette
{
    // Hue angles share a continuous range from turquoise to violet.
    float wings, haze, center, variation, saturation;

    bool operator== (const DiffusionPalette&) const = default;

    void approach (const DiffusionPalette& target, float seconds)
    {
        const float amount = 1.f - std::exp (-seconds / .09f);
        const auto fade = [amount] (float& value, float goal) {
            value = std::abs (goal - value) < .001f ? goal : std::lerp (value, goal, amount);
        };
        fade (wings, target.wings);
        fade (haze, target.haze);
        fade (center, target.center);
        fade (variation, target.variation);
        fade (saturation, target.saturation);
    }
};

inline DiffusionPalette diffusionPalette (const std::array<float, static_cast<int> (parameterCount) + effects::fxParameterCount>& values)
{
    using namespace effects;
    const auto fx = [&] (FXParameter id) {
        const float v = values[static_cast<int> (parameterCount) + id];
        return std::isfinite (v) ? v : fxSpecs[id].defaultValue;
    };
    const auto unit = [&] (FXParameter id) { return std::clamp (fx (id) * .01f, 0.f, 1.f); };
    const bool reverb = fx (reverbOn) >= .5f, mod = fx (symOn) >= .5f;
    struct Hues { float wings, haze, center, variation; };
    constexpr Hues colors[2][2] {
        { { 210, 210, 210, 0 }, { 242, 250, 267, .45f } },
        { { 229, 222, 211, .35f }, { 190, 252, 305, 1 } },
    };
    const auto& c = colors[reverb][mod];
    const float wet = unit (outputMix);
    const float depth = mod ? .7f + .4f * unit (symDepth) : 1.f;
    return { c.wings, c.haze, c.center, c.variation, reverb || mod ? wet * depth : 0.f };
}
}
