#pragma once

#include "../dsp/EffectChain.h"
#include <iostream>
#include <limits>

void expect (bool condition, const char* message);

namespace softlotus
{
// Exercise individual stage impulse responses and exact bypass levels without
// the two analog shelves. Full-chain tests use the normal EffectChain.
struct IsolatedEffects : EffectChain
{
    void reset (double rate, const Parameters& parameters, bool enableSymphonic,
                const effects::FXParameters& fx, double bpm = 120.)
    {
        EffectChain::reset (rate, parameters, enableSymphonic, fx, bpm);
        preEmphasis = deEmphasis = {};
    }

    auto tankReturn (float input) { return reverb.process ({ input, input }, true); }
    bool eqRecovers()
    {
        eqState1[0] = std::numeric_limits<float>::infinity();
        eqState1[1] = .125f;
        return equalizeInput (0, 0) == 0 && equalizeInput (0, .1f) == .1f
            && equalizeInput (1, 0) == .125f;
    }

    void disableSpread() { spread.amount.reset (0, 1); }
};
}
