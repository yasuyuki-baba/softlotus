#pragma once

#include "../dsp/Routing.h"

namespace softlotus::visualization
{
struct FlowStage
{
    effects::FXParameter toggle;
    int column;
    int lane = 0;
    bool operator== (const FlowStage&) const = default;
};

constexpr auto signalFlow (Routing route)
{
    using namespace effects;
    // Pre modulation inserts a column before Reverb. Parallel returns share a column.
    const bool parallel = route.parallel();
    const bool delayFirst = route.order == SpaceOrder::delayFirst;
    const int reverb = (delayFirst ? 3 : 2) + (route.preReverb ? 1 : 0);
    const int delay = delayFirst ? 2 : (parallel ? reverb : reverb + 1);
    const int mod = route.preReverb ? reverb - 1 : (parallel ? 3 : 4);
    return std::array {
        FlowStage { compOn, 0 }, FlowStage { eqOn, 1 },
        FlowStage { delayOn, delay, parallel ? -1 : 0 },
        FlowStage { reverbOn, reverb, parallel ? 1 : 0 },
        FlowStage { symOn, mod }
    };
}
}
