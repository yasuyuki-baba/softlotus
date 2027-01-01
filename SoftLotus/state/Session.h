#pragma once

#include "../UserPresets.h"
#include <cstdint>
#if defined AU_API || defined AUv3_API
#include <CoreFoundation/CoreFoundation.h>
#include <memory>
#include <type_traits>
#endif

namespace softlotus::state
{
struct Sound
{
    int32_t slot = -1;
    SoundValues values {};
    UserPreset reference {};
};

struct Selection
{
    int slot = 0;
    UserPreset user;
    bool playingB = false;
    bool operator== (const Selection&) const = default;
};

// The active side lives in the host parameters, including automation.
struct Session
{
    int slot = 0;
    UserPreset user;
    Sound other;
    bool playingB = false;
#if defined AU_API || defined AUv3_API
    // A host-assigned name belongs to AU ClassInfo, outside the XML and preset library.
    std::shared_ptr<std::remove_pointer_t<CFStringRef>> auName {};
#endif

    Selection selection() const { return { slot, user, playingB }; }
    bool samePreset (const Session& otherSession) const
    {
#if defined AU_API || defined AUv3_API
        if (auName || otherSession.auName)
            return auName && otherSession.auName && CFEqual (auName.get(), otherSession.auName.get());
#endif
        return slot == otherSession.slot && user.name == otherSession.user.name;
    }
};
}
