#pragma once

#include "effects/FXParameters.h"

namespace softlotus
{
enum class SpaceOrder { delayFirst, reverbFirst, parallel };

// Three host switches describe six paths. Parallel masks the stored
// serial order without changing the Reverb First switch.
struct Routing
{
    SpaceOrder order = SpaceOrder::delayFirst;
    bool preReverb = false;
    constexpr bool operator== (const Routing&) const = default;

    static constexpr Routing fromSwitches (bool parallel, bool reverse, bool pre)
    {
        if (parallel) return { SpaceOrder::parallel, pre };
        return { reverse ? SpaceOrder::reverbFirst : SpaceOrder::delayFirst, pre };
    }

    static constexpr Routing from (const auto& fx)
    {
        return fromSwitches (fx[effects::parallelOn] >= .5f, fx[effects::reverbFirst] >= .5f,
                             fx[effects::modPre] >= .5f);
    }

    constexpr bool parallel() const { return order == SpaceOrder::parallel; }

    // In Delay First the pre position is between Delay and Reverb.
    constexpr bool symphonicAfterDelay() const { return order == SpaceOrder::delayFirst || !preReverb; }
    constexpr bool symphonicDirectlyAfterReverb (bool delayEnabled) const
    {
        return !preReverb && !parallel() && (order == SpaceOrder::delayFirst || !delayEnabled);
    }

    constexpr void apply (auto set) const
    {
        if (!parallel()) set (effects::reverbFirst, order == SpaceOrder::reverbFirst);
        set (effects::parallelOn, parallel());
        set (effects::modPre, preReverb);
    }
};

inline constexpr std::array routingChoices {
    Routing { SpaceOrder::delayFirst, false }, Routing { SpaceOrder::delayFirst, true },
    Routing { SpaceOrder::reverbFirst, false }, Routing { SpaceOrder::reverbFirst, true },
    Routing { SpaceOrder::parallel, false }, Routing { SpaceOrder::parallel, true }
};
}
