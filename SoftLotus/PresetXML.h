#pragma once

#include "UserPresets.h"
#include "SoftLotusVersion.h"
#include "SoftLotusXMLParser.h"
#include <algorithm>
#include <iomanip>
#include <locale>
#include <sstream>

namespace softlotus::presets
{
inline constexpr std::string_view presetVersion = "1";
static_assert (SoundValues {}.size() == 43);

// Standalone presets, session sides and references use the same complete layout.
inline SoundValues readValues (wdl_xml_element& root)
{
    const std::runtime_error invalid ("Invalid or unsupported Soft Lotus preset.");
    if (std::string_view (root.get_attribute ("version", "")) != presetVersion) throw invalid;
    SoundValues values {};
    // Ignore extra fields. Every known parameter must occur exactly once.
    for (int i = 0; i < static_cast<int> (values.size()); ++i)
    {
        const auto* key = parameterKey (i).data();
        auto* element = root.get_element_by_name (key);
        if (!element || element->elements.GetSize() || root.get_element_by_name (key, 1)) throw invalid;
        std::istringstream input (element->value.Get());
        input.imbue (std::locale::classic());
        if (!(input >> values[i]) || !(input >> std::ws).eof()) throw invalid;
    }
    if (!UserPreset::validValues (values)) throw std::runtime_error ("Invalid preset settings.");
    return values;
}

inline UserPreset readNamedPreset (wdl_xml_element& root)
{
    UserPreset preset;
    preset.setName (root.get_attribute ("name", ""));
    preset.values = readValues (root);
    return preset;
}

inline UserPreset parseXML (std::string_view xml)
{
    const std::runtime_error invalid ("Invalid or unsupported Soft Lotus preset.");
    checkXMLSize (xml.size());
    if (!validXMLText (xml)) throw std::runtime_error ("Preset XML must contain valid UTF-8 text.");
    // Some text editors save a UTF-8 byte order mark before the XML declaration.
    if (xml.starts_with ("\xEF\xBB\xBF")) xml.remove_prefix (3);
    // Bound parser work even for nested markup, allowing extra fields.
    constexpr auto markupLimit = 2 * SoundValues {}.size() + 64;
    if (std::count (xml.begin(), xml.end(), '<') > static_cast<int> (markupLimit))
        throw std::runtime_error ("Preset XML exceeds the limit of " + std::to_string (markupLimit) + " '<' characters.");
    wdl_xml_parser parser (xml.data(), static_cast<int> (xml.size()));
    if (parser.parse() || !parser.element_root) throw invalid;
    auto& root = *parser.element_root;
    if (std::string_view (root.name) != "SoftLotus") throw invalid;
    return readNamedPreset (root);
}

inline constexpr std::string_view xmlDeclaration = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";

inline void writeName (std::ostream& out, const UserPreset& preset)
{
    if (!preset.valid()) throw std::runtime_error ("Invalid preset settings.");
    out << " name=\"";
    for (char c : std::string_view (preset.name.data()))
        if (c == '&') out << "&amp;";
        else out << c;
    out << '"';
}

inline void writeValues (std::ostream& out, const SoundValues& values, std::string_view indent)
{
    for (int i = 0; i < static_cast<int> (values.size()); ++i)
    {
        const double value = values[i];
        const bool onGrid = std::round (value * 100.) / 100. == value;
        out << indent << "<" << parameterKey (i) << ">" << std::setprecision (onGrid ? 10 : 17)
            << value << "</" << parameterKey (i) << ">\n";
    }
}

inline std::string serializeXML (const UserPreset& preset)
{
    std::ostringstream out;
    out.imbue (std::locale::classic());
    out << xmlDeclaration << "<SoftLotus version=\"" << presetVersion
        << "\" pluginVersion=\"" PLUG_VERSION_STR "\"";
    writeName (out, preset);
    out << ">\n";
    writeValues (out, preset.values, "  ");
    out << "</SoftLotus>\n";
    return out.str();
}
}
