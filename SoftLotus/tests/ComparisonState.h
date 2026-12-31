#pragma once

#include "../state/SessionXML.h"
#include "SoftLotusVersion.h"
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>
#include <vector>

// A successful read alone does not prove the plug-in wrote its current format.
inline softlotus::state::DecodedSession checkedSession (std::span<const unsigned char> saved)
{
    const auto decoded = softlotus::state::decodeSession (saved);
    if (!decoded) throw std::runtime_error ("Invalid host session");
    const std::string_view xml (reinterpret_cast<const char*> (saved.data()), saved.size());
    const auto root = xml.find ("<SoftLotusSession ");
    if (root == xml.npos) throw std::runtime_error ("Host did not receive session XML");
    const auto header = xml.substr (root, xml.find ('>', root) - root);
    if (header.find (" version=\"1\"") == xml.npos
        || header.find (" pluginVersion=\"" PLUG_VERSION_STR "\"") == xml.npos)
        throw std::runtime_error ("Missing session schema or plug-in version");
    return *decoded;
}

inline std::vector<unsigned char> sessionBytes (const softlotus::state::DecodedSession& sound)
{
    const auto xml = softlotus::state::serializeSessionXML (sound.session, sound.active);
    return { xml.begin(), xml.end() };
}

// Negative fixture. Even a complete minimal SLP5 record must be rejected.
inline std::vector<unsigned char> legacySingleSound (const softlotus::SoundValues& active, int32_t slot)
{
    const int32_t header[] { 0x534c5035, slot };
    std::vector<unsigned char> bytes (sizeof (active) + sizeof (header));
    std::memcpy (bytes.data(), active.data(), sizeof (active));
    std::memcpy (bytes.data() + sizeof (active), header, sizeof (header));
    return bytes;
}

// Preserve the host-edited active sound. Attach two different embedded user
// references and an edited alternate sound without touching the user's library.
inline std::vector<unsigned char> comparisonState (std::span<const unsigned char> saved)
{
    using namespace softlotus;
    auto sound = checkedSession (saved);
    const auto reference = [] (int slot, const char* name) {
        UserPreset ref;
        ref.setName (name);
        for (int i = 0; i < static_cast<int> (ref.values.size()); ++i)
            ref.values[i] = factoryPresets[slot].value (i);
        return ref;
    };
    const auto verse = reference (5, "Verse");
    sound.session = { 2, reference (2, "Bridge"), { 5, verse.values, verse }, true };
    sound.session.other.values[decay] = 8.25;
    return sessionBytes (sound);
}
