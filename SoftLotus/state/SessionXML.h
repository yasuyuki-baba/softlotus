#pragma once

#include "../PresetXML.h"
#include "Session.h"
#include <charconv>
#include <optional>
#include <span>

namespace softlotus::state
{
struct DecodedSession
{
    SoundValues active;
    Session session;
};

// A project can contain four full parameter sets (both sides and two references).
inline constexpr int maxSessionBytes = 16 * 1024;
inline constexpr std::string_view sessionVersion = "1";

inline void writeSide (std::ostream& out, char side, int slot, const SoundValues& values, const UserPreset& user)
{
    if (slot < 0 || slot >= static_cast<int> (factoryPresets.size()) || !UserPreset::validValues (values))
        throw std::runtime_error ("Invalid session sound.");
    const auto layout = presets::presetVersion;
    out << "  <" << side << " slot=\"" << slot << "\">\n"
        << "    <Current version=\"" << layout << "\">\n";
    presets::writeValues (out, values, "      ");
    out << "    </Current>\n";
    if (user)
    {
        out << "    <Reference version=\"" << layout << '"';
        presets::writeName (out, user);
        out << ">\n";
        presets::writeValues (out, user.values, "      ");
        out << "    </Reference>\n";
    }
    out << "  </" << side << ">\n";
}

inline std::string serializeSessionXML (const Session& session, const SoundValues& active)
{
    std::ostringstream out;
    out.exceptions (std::ios::failbit | std::ios::badbit);
    out.imbue (std::locale::classic());
    out << presets::xmlDeclaration << "<SoftLotusSession version=\"" << sessionVersion
        << "\" pluginVersion=\"" PLUG_VERSION_STR "\" active=\"" << (session.playingB ? 'B' : 'A') << "\">\n";
    const auto& other = session.other;
    if (session.playingB)
        writeSide (out, 'A', other.slot, other.values, other.reference);
    writeSide (out, session.playingB ? 'B' : 'A', session.slot, active, session.user);
    if (!session.playingB && other.slot >= 0)
        writeSide (out, 'B', other.slot, other.values, other.reference);
    out << "</SoftLotusSession>";
    auto xml = std::move (out).str();
    if (xml.size() > maxSessionBytes) throw std::runtime_error ("Session XML too large.");
    return xml;
}

inline Sound readSide (wdl_xml_element& side)
{
    const std::runtime_error invalid ("Invalid session sound.");
    const std::string_view slot = side.get_attribute ("slot", "");
    Sound sound;
    const auto end = slot.data() + slot.size();
    const auto parsed = std::from_chars (slot.data(), end, sound.slot);
    if (parsed.ec != std::errc {} || parsed.ptr != end || sound.slot < 0
        || sound.slot >= static_cast<int> (factoryPresets.size())) throw invalid;

    auto* current = side.get_element_by_name ("Current");
    auto* ref = side.get_element_by_name ("Reference");
    if (!current || side.elements.GetSize() != (ref ? 2 : 1)) throw invalid;
    sound.values = presets::readValues (*current);
    if (ref) sound.reference = presets::readNamedPreset (*ref);
    return sound;
}

inline std::optional<DecodedSession> decodeSession (std::span<const uint8_t> bytes) noexcept
{
    if (bytes.empty() || bytes.size() > maxSessionBytes) return {};
    std::string_view xml (reinterpret_cast<const char*> (bytes.data()), bytes.size());
    if (xml.starts_with ("\xef\xbb\xbf")) xml.remove_prefix (3);
    if (!validXMLText (xml) || std::count (xml.begin(), xml.end(), '<') > 512) return {};
    try
    {
        wdl_xml_parser parser (xml.data(), static_cast<int> (xml.size()));
        if (parser.parse() || !parser.element_root) return {};
        auto& root = *parser.element_root;
        if (std::string_view (root.name) != "SoftLotusSession"
            || std::string_view (root.get_attribute ("version", "")) != sessionVersion) return {};
        const std::string_view active = root.get_attribute ("active", "");
        auto* a = root.get_element_by_name ("A");
        auto* b = root.get_element_by_name ("B");
        if (!a || root.elements.GetSize() != (b ? 2 : 1)
            || (active != "A" && active != "B") || (active == "B" && !b)) return {};
        const bool playingB = active == "B";
        const auto current = readSide (playingB ? *b : *a);
        const auto other = b ? readSide (playingB ? *a : *b) : Sound {};
        return DecodedSession { current.values, { current.slot, current.reference, other, playingB } };
    }
    catch (const std::exception&)
    {
        // A bad name or value invalidates the entire project state, including B.
        return {};
    }
}
}
