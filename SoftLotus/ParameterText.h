#pragma once

#include <algorithm>
#include <cmath>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

namespace softlotus
{
// User-entered parameter text only. Preset XML always uses a decimal point.
inline std::optional<double> parseParameterText (std::string_view text, std::string_view unit)
{
    // Strip the displayed unit before numeric extraction, including on Apple libc++.
    text = text.substr (0, text.find_last_not_of (" \t\r\n\f\v") + 1);
    if (text.ends_with (unit)) text.remove_suffix (unit.size());
    std::string number (text);
    std::replace (number.begin(), number.end(), ',', '.');

    // Changing the process locale here would also affect the DAW and other plug-ins.
    std::istringstream input (number);
    input.imbue (std::locale::classic());
    double value;
    if (!(input >> value) || !std::isfinite (value) || !(input >> std::ws).eof())
        return std::nullopt;
    return value;
}

// VST3 supplies UTF-16. Numbers and the registered units are all ASCII.
// Reject other code points before narrowing so they cannot become digits.
inline std::optional<double> parseParameterText (std::u16string_view text, std::string_view unit)
{
    std::string ascii;
    ascii.reserve (text.size());
    for (char16_t c : text)
    {
        if (c > 0x7f) return std::nullopt;
        ascii.push_back (static_cast<char> (c));
    }
    return parseParameterText (ascii, unit);
}
}
