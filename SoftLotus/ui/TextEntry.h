#pragma once

#include "../PresetText.h"
#include "wdlutf8.h"
#include <string>
#include <string_view>

namespace softlotus::ui::text
{
// stb_textedit moves and deletes one element at a time. Use one element per
// Unicode scalar so selection, clipboard operations and undo share its indices.
inline std::u32string decode (const char* utf8)
{
    if (!utf8 || !validXMLText (utf8) || std::string_view (utf8).find_first_of ("\t\r\n") != std::string_view::npos)
        return {};
    std::u32string result;
    while (*utf8)
    {
        int codepoint;
        utf8 += wdl_utf8_parsechar (utf8, &codepoint);
        result.push_back (static_cast<char32_t> (codepoint));
    }
    return result;
}

inline std::string encode (std::u32string_view text)
{
    std::string result;
    for (const auto c : text)
    {
        char bytes[5];
        const int count = WDL_MakeUTFChar (bytes, static_cast<int> (c), sizeof (bytes));
        result.append (bytes, count);
    }
    return result;
}

inline std::string encode (char32_t c) { return encode ({ &c, 1 }); }
}
