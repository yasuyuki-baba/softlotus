#pragma once

#include "dsp/effects/FXParameters.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace softlotus
{
enum Parameter
{
    decay, preDelay, feedback, parameterCount
};

struct ParameterSpec
{
    std::string_view id;
    const char* name;
    float defaultValue, minimum, maximum, skew;
    const char* unit;
};

inline constexpr std::array<ParameterSpec, parameterCount> parameterSpecs {{
    { "decay",      "Decay",      3.4f,   .3f,    40, .35f,   "s" },
    { "predelay",   "PreDelay",      0,    0,    120,   1,   "ms" },
    { "feedback",   "Feedback",     72,    0,    100, .65f,   "%" },
}};

using Parameters = std::array<float, parameterCount>;
inline constexpr float maxDelayFeedback = 0.92f;

constexpr Parameters defaultParameters()
{
    Parameters values {};
    for (int index = 0; index < parameterCount; ++index)
        values[index] = parameterSpecs[index].defaultValue;
    return values;
}

inline float constrainParameter (int index, float value)
{
    const auto& spec = parameterSpecs[index];
    return std::isfinite (value) ? std::clamp (value, spec.minimum, spec.maximum) : spec.defaultValue;
}

struct FactoryPreset
{
    const char* name = "";
    Parameters settings;
    effects::FXParameters fx = effects::defaultFXParameters();

    float value (int id) const
    {
        return id < parameterCount ? settings[id] : fx[id - parameterCount];
    }

    bool differs (int id, double current) const
    {
        // Ignore float storage and host normalization round-off, but keep
        // the tolerance well below a single editable step.
        const double step = id < parameterCount ? .01 : effects::fxSpecs[id - parameterCount].step;
        return std::abs (current - value (id)) > step * .001;
    }

    bool modified (auto readValue) const
    {
        for (int id = 0; id < static_cast<int> (settings.size() + fx.size()); ++id)
            if (differs (id, readValue (id))) return true;
        return false;
    }
};

constexpr std::string_view parameterKey (int id)
{
    return id < parameterCount ? parameterSpecs[id].id : effects::fxSpecs[id - parameterCount].id;
}

consteval FactoryPreset makeFactoryPreset (const char* name,
    std::array<float, parameterSpecs.size() + effects::fxSpecs.size()> values)
{
    FactoryPreset preset { name, {} };
    for (int i = 0; i < static_cast<int> (values.size()); ++i)
    {
        const float value = values[i];
        const auto check = [value] (const auto& spec) {
            if (value < spec.minimum || value > spec.maximum) throw "Factory parameter out of range";
        };
        if (i < parameterCount)
        {
            check (parameterSpecs[i]);
            preset.settings[i] = value;
        }
        else
        {
            const auto& spec = effects::fxSpecs[i - parameterCount];
            check (spec);
            if (spec.isToggle() && value != 0 && value != 1) throw "Invalid factory switch";
            preset.fx[i - parameterCount] = value;
        }
    }
    return preset;
}

#include "FactoryPresets.inc"
}
