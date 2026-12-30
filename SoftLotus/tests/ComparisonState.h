#pragma once

#include "../UserPresets.h"
#include <cstdint>
#include <span>
#include <vector>

// Preserve the host-edited active sound. Attach two different embedded user
// references and an edited alternate sound without touching the user's library.
inline std::vector<unsigned char> comparisonState (std::span<const unsigned char> saved)
{
    using namespace softlotus;
    if (saved.size() < sizeof (SoundValues)) throw std::runtime_error ("Missing active sound");
    std::vector<unsigned char> bytes (saved.begin(), saved.begin() + sizeof (SoundValues));
    const auto append = [&] (const auto& value) {
        const auto* data = reinterpret_cast<const unsigned char*> (&value);
        bytes.insert (bytes.end(), data, data + sizeof (value));
    };
    append (std::array<int32_t, 2> { 0x534c5035, 2 }); // SLP5, active slot
    append (std::array<int32_t, 2> { 0x53555031, 3 }); // SUP1, both references
    UserPreset ref;
    for (int slot : { 2, 5 })
    {
        ref.setName (slot == 2 ? "Bridge" : "Verse");
        for (int i = 0; i < static_cast<int> (ref.values.size()); ++i)
            ref.values[i] = factoryPresets[slot].value (i);
        append (ref.name);
        append (ref.values);
    }
    append (std::array<int32_t, 3> { 0x53414231, 1, 5 }); // SAB1, playing B, A slot
    ref.values[decay] = 8.25;
    append (ref.values);
    return bytes;
}
