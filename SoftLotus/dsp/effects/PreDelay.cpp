#include "../EffectChain.h"

namespace softlotus
{
std::array<float, 2> EffectChain::preDelayFrame (const std::array<float, 2>& input)
{
    preDelayBuffer[preDelayIndex] = input;

    const auto read = [&] (const ChainTap& head) {
        Stereo result {};
        for (int tap = 0; tap < 4; ++tap)
        {
            const auto offset = (preDelayIndex - head.offset - tap) & (preDelaySize - 1);
            result[0] += head.weights[tap] * preDelayBuffer[offset][0];
            result[1] += head.weights[tap] * preDelayBuffer[offset][1];
        }
        return result;
    };
    const float blend = chainTap.next();
    const auto result = read (chainTap.current);
    if (blend == 1) return result;
    const auto previous = read (chainTap.previous);
    return { std::lerp (previous[0], result[0], blend), std::lerp (previous[1], result[1], blend) };
}

#if SOFTLOTUS_HAS_SIMD4
void EffectChain::processPreDelayTile (StereoTile& wet)
{
    const auto& [delayOffset, delayWeights] = chainTap.current;
    const auto mask = preDelaySize - 1;
    const int start = preDelayIndex;
    // A tile must not overwrite any of the history needed by its first frame.
    if (delayOffset + 3 + tileSize <= preDelaySize)
    {
        for (int frame = 0; frame < tileSize; ++frame)
            preDelayBuffer[(start + frame) & mask] = wet[frame];

        using simd::Floats;
        for (int frame = 0; frame < tileSize; frame += 2)
        {
            Floats sum {};
            for (int tap = 0; tap < 4; ++tap)
            {
                const auto offset = (start + frame - delayOffset - tap) & mask;
                const auto& first = preDelayBuffer[offset];
                const auto& second = preDelayBuffer[(offset + 1) & mask];
                const Floats samples { first[0], first[1], second[0], second[1] };
                sum += delayWeights[tap] * samples;
            }
            wet[frame] = { sum[0], sum[1] };
            wet[frame + 1] = { sum[2], sum[3] };
        }
        preDelayIndex = (start + tileSize) & mask;
        return;
    }
    for (int frame = 0; frame < tileSize; ++frame)
    {
        wet[frame] = preDelayFrame (wet[frame]);
        preDelayIndex = (preDelayIndex + 1) & mask;
    }
}
#endif
}
