#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace softlotus
{
namespace presets
{
inline constexpr size_t xmlByteLimit = 8192;

inline void checkXMLSize (std::uintmax_t bytes)
{
    if (bytes > xmlByteLimit)
        throw std::runtime_error ("Preset XML exceeds the " + std::to_string (xmlByteLimit) + "-byte limit.");
}
}

// XML 1.0 Char excludes isolated UTF-16 surrogates and most C0 controls.
constexpr bool validXMLCharacter (unsigned code)
{
    return code == 9 || code == 10 || code == 13 || (code >= 0x20 && code <= 0xd7ff)
        || (code >= 0xe000 && code <= 0xfffd) || (code >= 0x10000 && code <= 0x10ffff);
}

constexpr bool validXMLText (std::string_view text)
{
    for (size_t i = 0; i < text.size();)
    {
        const auto first = static_cast<unsigned char> (text[i++]);
        if (first < 0x80)
        {
            if (!validXMLCharacter (first)) return false;
            continue;
        }
        if (first < 0xc2 || first > 0xf4) return false;
        const unsigned extra = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        if (text.size() - i < extra) return false;
        unsigned code = first & (0x3f >> extra);
        for (unsigned n = 0; n < extra; ++n)
        {
            const auto next = static_cast<unsigned char> (text[i++]);
            if ((next & 0xc0) != 0x80) return false;
            code = (code << 6) | (next & 0x3f);
        }
        // Require the shortest UTF-8 spelling of each character.
        if ((extra == 2 && code < 0x800) || (extra == 3 && code < 0x10000)
            || !validXMLCharacter (code)) return false;
    }
    return true;
}
}
