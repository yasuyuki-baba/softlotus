#pragma once

#include "Parameters.h"
#include "PresetText.h"
#include <string>
#include <stdexcept>

namespace softlotus
{
using SoundValues = std::array<double, static_cast<int> (parameterCount) + effects::fxParameterCount>;

// Library diagnostics belong to the editor, never the saved sound.
struct PresetIssue
{
    std::string file, reason;
};

// A fixed-size reference can travel with a session without consulting the library.
struct UserPreset
{
    std::array<char, 49> name {};
    SoundValues values {};
    bool operator== (const UserPreset&) const = default;
    explicit operator bool() const { return name[0] != 0; }

    static bool validName (std::string_view text)
    {
        return !text.empty() && text.size() <= 48 && text.front() != ' ' && text.back() != ' '
            && text.back() != '.' && text.find_first_of ("/\\:*?\"<>|") == text.npos
            && validXMLText (text)
            && std::none_of (text.begin(), text.end(), [] (unsigned char c) { return c < 32 || c == 127; });
    }

    void setName (std::string_view text)
    {
        if (!validName (text)) throw std::runtime_error ("Use a UTF-8 name of 1-48 bytes without filename symbols or surrounding spaces.");
        name.fill (0);
        std::copy (text.begin(), text.end(), name.begin());
    }

    void store (const SoundValues& current)
    {
        values = current;
        // Remove float noise in decimal factory values, preserving off-grid automation.
        for (auto& value : values)
        {
            const double rounded = std::round (value * 100.) / 100.;
            if (value == static_cast<float> (rounded)) value = rounded;
        }
    }

    bool valid() const
    {
        return !name.back() && validName (name.data()) && validValues (values);
    }

    static bool validValues (const SoundValues& values)
    {
        for (int i = 0; i < static_cast<int> (values.size()); ++i)
        {
            const auto inRange = [value = values[i]] (const auto& spec) {
                return value >= spec.minimum - 1e-6 && value <= spec.maximum + 1e-6;
            };
            if (i < parameterCount ? !inRange (parameterSpecs[i]) : !inRange (effects::fxSpecs[i - parameterCount]))
                return false;
            if ((i == int (parameterCount) + effects::delayLeftNote || i == int (parameterCount) + effects::delayRightNote)
                && values[i] != std::round (values[i])) return false;
            if (i >= parameterCount && effects::fxSpecs[i - parameterCount].isToggle()
                && values[i] != 0 && values[i] != 1) return false;
        }
        return true;
    }
};
}
