#include "../EffectChain.h"

namespace softlotus
{
float EffectChain::compressInput (float detector)
{
    const float compThresholdGain = thresholdGain.next();
    const float active = compFade.next();
    const float attack = compAttack.next(), exponent = compExponent.next();
    float gain = compMakeupGain.next();
    if (active == 0)
    {
        compEnvelope = 0;
        return 1;
    }
    const float ballistics = detector > compEnvelope ? attack : compRelease;
    compEnvelope = flushTiny (ballistics * compEnvelope + (1.0f - ballistics) * detector);
    if (exponent != 0 && compEnvelope > compThresholdGain)
    {
        const auto ratio = compThresholdGain / compEnvelope;
        gain *= exponent == 1 ? ratio : std::pow (ratio, exponent);
    }
    return active == 1 ? gain : std::lerp (1.f, gain, active);
}
}
