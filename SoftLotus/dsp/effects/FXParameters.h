#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace softlotus::effects
{
// Shared FX controls, appended after the plugin's original parameter IDs.
enum FXParameter
{
    compOn, compThreshold, compRatio, compAttack, compLevel,
    eqOn, eqLow, eqMid, eqFrequency, eqHigh, eqLevel,
    delayOn, delayLeft, delayRight, delayMix, delayLevel,
    reverbOn, reverbHigh, reverbMix, reverbLevel,
    symOn, symSpeed, symDepth, symMix, symLevel, outputMix, compInfiniteRatio,
    modPre, reverbDelay,
    thresholdTrim, delayPan, reverbShare, parallelMix, parallelLevel, parallelOn, reverbFirst, shimmer,
    delaySync, delayLeftNote, delayRightNote, fxParameterCount
};

// Persisted indices are grouped by denominator, then straight, dotted and triplet.
inline constexpr std::array delayNotes {
    "1/1", "1/1D", "1/1T", "1/2", "1/2D", "1/2T", "1/4", "1/4D", "1/4T",
    "1/8", "1/8D", "1/8T", "1/16", "1/16D", "1/16T", "1/32", "1/32D", "1/32T"
};
inline constexpr double maxDelaySeconds = 12.; // Dotted whole at 30 BPM.
inline double validTempo (double bpm) { return std::isfinite (bpm) && bpm > 0 ? bpm : 120.; }

struct FXSpec
{
    const char* id;
    const char* name;
    float defaultValue, minimum, maximum, step;
    const char* unit;
    const char* group;

    constexpr bool isToggle() const { return minimum == 0 && maximum == 1 && step == 1; }
};

inline constexpr std::array<FXSpec, fxParameterCount> fxSpecs {{
    { "compOn", "ON", 1, 0, 1, 1, "", "Compressor" },
    { "compThreshold", "Threshold", -40, -48, -6, 1, "dB", "Compressor" },
    { "compRatio", "Ratio", 2, 1, 20, 0.1f, ":1", "Compressor" },
    { "compAttack", "Attack", 1.1f, 0.1f, 50, 0.1f, "ms", "Compressor" },
    { "compLevel", "Level", 15, -30, 30, 1, "dB", "Compressor" },
    { "eqOn", "ON", 1, 0, 1, 1, "", "Equalizer" },
    { "eqLow", "Low Gain", 1, -15, 15, 1, "dB", "Equalizer" },
    { "eqMid", "Mid Gain", -5, -15, 15, 1, "dB", "Equalizer" },
    { "eqFrequency", "Mid Frequency", 1000, 100, 8000, 10, "Hz", "Equalizer" },
    { "eqHigh", "High Gain", 0, -15, 15, 1, "dB", "Equalizer" },
    { "eqLevel", "Level", 0, -30, 30, 1, "dB", "Equalizer" },
    { "delayOn", "ON", 1, 0, 1, 1, "", "Stereo Delay" },
    { "delayLeft", "Left Delay", 250, 0.1f, 1000, 0.1f, "ms", "Stereo Delay" },
    { "delayRight", "Right Delay", 380, 0.1f, 1000, 0.1f, "ms", "Stereo Delay" },
    { "delayMix", "Mix", 70, 0, 100, 1, "%", "Stereo Delay" },
    { "delayLevel", "Level", 0, -30, 30, 1, "dB", "Stereo Delay" },
    { "reverbOn", "ON", 1, 0, 1, 1, "", "Reverb" },
    { "reverbHigh", "High Decay", 10, 1, 10, 1, "", "Reverb" },
    { "reverbMix", "Reverb Mix", 100, 0, 100, 1, "%", "Reverb" },
    { "reverbLevel", "Level", 0, -30, 30, 1, "dB", "Reverb" },
    { "symOn", "ON", 1, 0, 1, 1, "", "Symphonic" },
    { "symSpeed", "Speed", 1.6f, 0.1f, 20, 0.1f, "Hz", "Symphonic" },
    { "symDepth", "Depth", 75, 0, 100, 1, "%", "Symphonic" },
    { "symMix", "Mix", 55, 0, 100, 1, "%", "Symphonic" },
    { "symLevel", "Level", 5, -30, 30, 1, "dB", "Symphonic" },
    { "outputMix", "Mix", 100, 0, 100, 1, "%", "Output" },
    { "compInfiniteRatio", "Infinite Ratio", 0, 0, 1, 1, "", "Compressor" },
    { "modPre", "Pre Reverb", 0, 0, 1, 1, "", "Symphonic" },
    { "reverbDelay", "Wet PreDelay", 0, 0, 335, 0.1f, "ms", "Reverb" },
    { "thresholdTrim", "Threshold Trim", 0, -12, 6, 1, "dB", "Compressor" },
    { "delayPan", "Balance L/R", 0, -50, 50, 1, "", "Stereo Delay" },
    { "reverbShare", "Reverb Share", 50, 0, 100, 1, "%", "Output" },
    { "parallelMix", "R+D Mix", 50, 0, 100, 1, "%", "Output" },
    { "parallelLevel", "R+D Level", 0, -30, 6, 1, "dB", "Output" },
    { "parallelOn", "Parallel", 0, 0, 1, 1, "", "Output" },
    { "reverbFirst", "Reverb First", 0, 0, 1, 1, "", "Output" },
    { "shimmer", "Shimmer", 0, 0, 100, 1, "%", "Reverb" },
    { "delaySync", "Sync", 0, 0, 1, 1, "", "Stereo Delay" },
    { "delayLeftNote", "Left Note", 9, 0, delayNotes.size() - 1, 1, "", "Stereo Delay" },
    { "delayRightNote", "Right Note", 10, 0, delayNotes.size() - 1, 1, "", "Stereo Delay" }
}};

using FXParameters = std::array<float, fxParameterCount>;

inline double noteMilliseconds (float note, double bpm)
{
    constexpr std::array factors { 1., 1.5, 2. / 3. };
    const auto bounded = std::clamp (note, 0.f, static_cast<float> (delayNotes.size() - 1));
    const int index = std::isfinite (bounded) ? static_cast<int> (bounded + .5f) : 9;
    return std::min (1000 * maxDelaySeconds, 240000. * factors[index % 3] / (1 << (index / 3)) / validTempo (bpm));
}

inline std::array<double, 2> delayTimes (const FXParameters& fx, double bpm)
{
    if (fx[delaySync] < .5f) return { fx[delayLeft], fx[delayRight] };
    return { noteMilliseconds (fx[delayLeftNote], bpm), noteMilliseconds (fx[delayRightNote], bpm) };
}

constexpr FXParameters defaultFXParameters()
{
    FXParameters values {};
    for (int index = 0; index < fxParameterCount; ++index)
        values[index] = fxSpecs[index].defaultValue;
    return values;
}

inline float constrainFXParameter (int index, float value)
{
    const auto& spec = fxSpecs[index];
    return std::isfinite (value) ? std::clamp (value, spec.minimum, spec.maximum) : spec.defaultValue;
}

inline FXParameters constrainFXParameters (FXParameters values)
{
    for (int index = 0; index < fxParameterCount; ++index)
        values[index] = constrainFXParameter (index, values[index]);
    return values;
}

inline float decibels (float value) { return std::pow (10.0f, value / 20.0f); }
}
