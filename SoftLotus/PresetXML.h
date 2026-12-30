#pragma once

#include "UserPresets.h"
#include "xmlparse.h"
#include <algorithm>
#include <iomanip>
#include <locale>
#include <span>
#include <sstream>

namespace softlotus::presets
{
// Each version stores a complete prefix of the append-only parameter list.
// Add a new entry when extending the bank. Never relax the older key sets.
struct Layout { std::string_view version; int count; };
inline constexpr std::array layouts { Layout { "1", 39 }, Layout { "2", 40 }, Layout { "3", 43 } };
static_assert (layouts.back().count == SoundValues {}.size());

inline void decodeValues (auto& root, std::span<double> values)
{
    const std::runtime_error invalid ("Invalid or unsupported Soft Lotus preset.");
    const std::string_view version = root.get_attribute ("version", "");
    const auto layout = std::find_if (layouts.begin(), layouts.end(),
                                     [version] (Layout l) { return l.version == version; });
    if (layout == layouts.end() || values.size() < static_cast<size_t> (layout->count)) throw invalid;
    // Ignore unknown fields. Each parameter in this layout must occur exactly once.
    for (int i = 0; i < layout->count; ++i)
    {
        const auto* key = parameterKey (i).data();
        auto* element = root.get_element_by_name (key);
        if (!element || element->elements.GetSize() || root.get_element_by_name (key, 1)) throw invalid;
        std::istringstream input (element->value.Get());
        input.imbue (std::locale::classic());
        if (!(input >> values[i]) || !(input >> std::ws).eof()) throw invalid;
    }
}

inline UserPreset parseXML (std::string_view xml)
{
    const std::runtime_error invalid ("Invalid or unsupported Soft Lotus preset.");
    // Some text editors save a UTF-8 byte order mark before the XML declaration.
    if (xml.starts_with ("\xEF\xBB\xBF")) xml.remove_prefix (3);
    // Bound parser work even for nested markup, allowing extra fields per layout.
    constexpr auto markupLimit = 2 * SoundValues {}.size() + 64;
    if (std::count (xml.begin(), xml.end(), '<') > static_cast<int> (markupLimit)) throw invalid;
    wdl_xml_parser parser (xml.data(), static_cast<int> (xml.size()));
    if (parser.parse() || !parser.element_root) throw invalid;
    auto& root = *parser.element_root;
    UserPreset preset;
    if (std::string_view (root.name) != "SoftLotus") throw invalid;
    preset.setName (root.get_attribute ("name", ""));
    for (int i = 0; i < static_cast<int> (preset.values.size()); ++i)
        preset.values[i] = i < parameterCount ? parameterSpecs[i].defaultValue
                                             : effects::fxSpecs[i - parameterCount].defaultValue;
    decodeValues (root, preset.values);
    if (!preset.valid()) throw invalid;
    return preset;
}

inline std::string serializeXML (const UserPreset& preset)
{
    if (!preset.valid()) throw std::runtime_error ("Invalid preset settings.");
    std::ostringstream out;
    out.imbue (std::locale::classic());
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<SoftLotus version=\"" << layouts.back().version << "\" name=\"";
    for (char c : std::string_view (preset.name.data()))
        if (c == '&') out << "&amp;";
        else out << c;
    out << "\">\n";
    for (int i = 0; i < static_cast<int> (preset.values.size()); ++i)
    {
        const double value = preset.values[i];
        const bool onGrid = std::round (value * 100.) / 100. == value;
        out << "  <" << parameterKey (i) << ">" << std::setprecision (onGrid ? 10 : 17)
            << value << "</" << parameterKey (i) << ">\n";
    }
    out << "</SoftLotus>\n";
    return out.str();
}
}
