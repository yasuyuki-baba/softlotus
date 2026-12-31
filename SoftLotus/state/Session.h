#pragma once

#include "../UserPresets.h"
#include <cstdint>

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

    Selection selection() const { return { slot, user, playingB }; }
    bool samePreset (const Session& otherSession) const
    {
        return slot == otherSession.slot && user.name == otherSession.user.name;
    }
};
}
