#include "../EffectChain.h"

#include "CatmullRom.h"
#include <bit>

namespace softlotus
{

void EffectChain::Symphonic::Stage::reset (double rate)
{
    index = 0;
    samplesUntilSync = 0;
    phase = 0;
    baseDelay = static_cast<float> (4.064 * rate * 0.001);
    // Allow for up to 0.72 ms of excursion and the cubic interpolation taps.
    size_t padding = 4;
#if SOFTLOTUS_HAS_SIMD4
    // A complete tile is written before any of its delayed samples are read.
    padding += tileSize;
#endif
    const auto length = std::bit_ceil (static_cast<size_t> (0.0048 * rate) + padding);
    buffer.assign (3 * length, 0.f);
}

void EffectChain::Symphonic::Stage::setStep (double cyclesPerSample)
{
    if (step == cyclesPerSample)
        return;
    step = cyclesPerSample;
    stepSine = std::sin (2.0 * std::numbers::pi * step);
    stepCosine = std::cos (2.0 * std::numbers::pi * step);
    samplesUntilSync = 0;
}

void EffectChain::Symphonic::reset (double rate, bool allowModulation)
{
    configured = false;
    sideHighPass = {};
    sideHighPass.configure (rate, 1050.f);
    sideDiffusers[0].reset (std::max (1, static_cast<int> (std::lround (rate * 0.0047))));
    sideDiffusers[1].reset (std::max (1, static_cast<int> (std::lround (rate * 0.0079))));
    available = allowModulation;
    referencePower = mixedPower = 0;
    tapGain = tapTarget = 1;
    tapHoldRemaining = 0;
    tapAttack = -std::expm1 (-1.0 / (0.0006 * rate));
    tapRelease = -std::expm1 (-1.0 / (0.080 * rate));
    tracking = static_cast<float> (1.0 - std::exp (-1.0 / (0.012 * rate)));
    firstStage.reset (rate);
    secondStage.reset (rate);
}

void EffectChain::Symphonic::clearHistory()
{
    // Keep the LFO phases and ramps. Only the short voice and side rings
    // can carry audio from the old source into an upstream stage.
    for (auto* stage : { &firstStage, &secondStage })
        std::fill (stage->buffer.begin(), stage->buffer.end(), 0.f);
    for (auto& line : sideDiffusers)
        std::fill (line.buffer.begin(), line.buffer.end(), 0.f);
    sideHighPass.state1 = sideHighPass.state2 = 0;
    referencePower = mixedPower = 0;
    tapGain = tapTarget = 1;
    tapHoldRemaining = 0;
}

void EffectChain::Symphonic::configure (double rate, const effects::FXParameters& fx)
{
    const auto setRamp = [&] (Ramp& ramp, float value) {
        ramp.configure (value, static_cast<int> (0.03 * rate), !configured);
    };
    setRamp (outputLevel, effects::decibels (fx[effects::symLevel]));
    const float mix = 0.01f * fx[effects::symMix];
    setRamp (mixAmount, mix);
    // Reduce cancellation with the direct path while preserving the sum
    // of squared wet weights. Full wet keeps equal voice weights.
    const float centerRatio = 1.f - 0.8f * mix * (1.f - mix);
    setRamp (centerLevel, centerRatio);
    setRamp (outerLevel, std::sqrt (0.795f / (1.f + centerRatio * centerRatio)));
    // Restore unit wet power at full mix as the direct signal drops out.
    // Keep the audition mix calibration (0.795 total wet power per channel).
    const float blend = std::max (0.0f, (mix - 0.55f) / 0.45f);
    setRamp (voiceLevel, mix * std::lerp (1 / std::sqrt (1.25f), 1 / std::sqrt (0.795f), blend));
    // With synchronous sweeps the direct signal can cancel both voices
    // at once. Allow more correction near equal blends while preserving
    // the fully wet calibration. The maximum amplitude gain is 2.2.
    setRamp (ratioLimit, std::lerp (1.58f, 6.25f, 4.f * mix * (1.f - mix)));
    // At high Mix both voices can reinforce each other. Keep the predicted
    // peak under control until the slower pair of taps has passed the attack.
    tapHeadroom = std::lerp (0.67, 0.33, static_cast<double> (blend));
    tapHoldFrames = static_cast<int> (std::lround (0.020 * rate * blend));
    tapHoldRemaining = std::min (tapHoldRemaining, tapHoldFrames);
    // Calibrate both sweeps at 75% Depth. Above 2.4 Hz, shorten the
    // excursions in inverse proportion to Speed to bound the pitch swing.
    const double speed = fx[effects::symSpeed];
    const double amount = std::clamp (fx[effects::symDepth], 0.f, 100.f) / 75.0;
    const double scaledSamplesPerMs = 0.001 * rate * (2.4 / std::max (2.4, speed));
    const double fastMs = 0.41667 * amount;
    const double slowMs = std::min (0.715, 0.6982 * amount);
    setRamp (correction, amount > 0 ? 0.8f : 0.f);
    setRamp (depth, static_cast<float> (fastMs * scaledSamplesPerMs));
    setRamp (secondDepth, static_cast<float> (slowMs * scaledSamplesPerMs));
    // Compensate for summing the reverb return to mono in the serial path.
    // Both ends of the modulation mix retain their original routing.
    const bool afterReverb = fx[effects::reverbOn] >= .5f
                          && Routing::from (fx).symphonicDirectlyAfterReverb (fx[effects::delayOn] >= .5f);
    const float returnMix = 0.01f * fx[effects::reverbMix];
    setRamp (sideGain, afterReverb ? 5.33f * mix * (1.f - mix) * returnMix : 0.f);
    configured = true;
    firstStage.setStep (speed / rate);
    // Keep the audition's 51:5 rate ratio at every Speed without quantizing automation.
    secondStage.setStep ((5.0 / 51.0) * (speed / rate));
}

EffectChain::Symphonic::Voices EffectChain::Symphonic::Stage::nextSweeps()
{
    if (samplesUntilSync == 0)
    {
        const double angle = 2.0 * std::numbers::pi * phase;
        sine = std::sin (angle);
        cosine = std::cos (angle);
    }
    // Derive all three phases from one oscillator to keep them 120 degrees apart.
    const float s = static_cast<float> (sine);
    const float q = static_cast<float> (0.8660254037844386 * cosine);
    const std::array sweeps { -0.5f * s + q, s, -0.5f * s - q };
    const double next = sine * stepCosine + cosine * stepSine;
    cosine = cosine * stepCosine - sine * stepSine;
    sine = next;
    phase += step;
    if (phase >= 1.0)
        phase -= 1.0;
    samplesUntilSync = (samplesUntilSync + 1) % 128;
    return sweeps;
}

static float readVoice (const float* voice, size_t mask, size_t index, float delay)
{
    const auto whole = static_cast<size_t> (delay);
    const auto pos = index - whole;
    return catmullRom (voice[(pos + 1) & mask], voice[pos & mask], voice[(pos - 1) & mask],
                       voice[(pos - 2) & mask], delay - static_cast<float> (whole));
}

EffectChain::Symphonic::Voices EffectChain::Symphonic::Stage::process (Voices input, float depth)
{
    const auto sweeps = nextSweeps();
    const auto length = buffer.size() / input.size();
    const auto mask = length - 1;
    Voices output;
    for (size_t i = 0; i < output.size(); ++i)
    {
        auto* voice = buffer.data() + i * length;
        voice[index] = input[i];
        output[i] = readVoice (voice, mask, index, baseDelay + depth * sweeps[i]);
    }
    index = (index + 1) & mask;
    return output;
}

std::array<float, 2> EffectChain::Symphonic::combine (Stereo input, float left, float center, float right)
{
    const float mix = mixAmount.next(), outputGain = outputLevel.next();
    const float centerRatio = centerLevel.next(), outerWeight = outerLevel.next();
    const float voiceGain = voiceLevel.next(), powerRatioLimit = ratioLimit.next();
    const float compensate = correction.next();
    // The undelayed mono input gives advance warning of hot attacks in
    // the delayed voices. Leave the immediate stereo path untouched.
    const float predicted = std::abs (0.5f * (input[0] + input[1])) * outerWeight * voiceGain * outputGain;
    if (predicted * tapTarget > tapHeadroom)
    {
        tapTarget = tapHeadroom / predicted;
        tapHoldRemaining = tapHoldFrames;
    }
    else if (tapHoldRemaining > 0)
        --tapHoldRemaining;
    else
        tapTarget += tapRelease * (1 - tapTarget);
    tapGain += tapAttack * (tapTarget - tapGain);
    const float level = voiceGain * static_cast<float> (tapGain);
    const float l = left * level, r = right * level;
    const float c = center * (outerWeight * level) * centerRatio;
    // Scatter upper harmonics into the side channel. Keep this history
    // running in bypass alongside the two modulated delay stages.
    float side = sideHighPass.process (0.5f * (input[0] + input[1]), true);
    for (auto& diffuser : sideDiffusers)
        side = diffuser.diffuse (side);
    side *= sideGain.next();
    const float a = (input[0] + side) * (1 - mix), b = (input[1] - side) * (1 - mix);
    const float x = a + (outerWeight * l + c);
    const float y = b + (outerWeight * r + c);

    // Compare the sum of individual powers to the power of the sum. Only
    // interference contributes to their difference, even during a decay.
    const float reference = a * a + b * b + outerWeight * outerWeight * (l * l + r * r) + 2 * c * c;
    referencePower = flushTiny (referencePower + tracking * (reference - referencePower));
    mixedPower = flushTiny (mixedPower + tracking * (x * x + y * y - mixedPower));
    // Keep the detector warm through bypass so re-enabling is deterministic.
    if (mix == 0 || compensate == 0)
        return { outputGain * x, outputGain * y };
    const float ratio = (referencePower + 1e-14f) / (mixedPower + 1e-14f);
    const float gain = outputGain * (1 + compensate * (std::sqrt (std::clamp (ratio, 0.63f, powerRatioLimit)) - 1));
    return { gain * x, gain * y };
}

std::array<float, 2> EffectChain::Symphonic::process (Stereo input)
{
    if (!available)
        return input;
    const float mono = 0.5f * (input[0] + input[1]);
    const auto first = firstStage.process ({ mono, mono, mono }, depth.next());
    const auto taps = secondStage.process (first, secondDepth.next());
    return combine (input, taps[0], taps[1], taps[2]);
}

#if SOFTLOTUS_HAS_SIMD4
void EffectChain::Symphonic::processTile (StereoTile& wet)
{
    // Excursion is below 20% of base delay. Keep the nearest cubic tap
    // outside the tile even at low sample rates.
    if (firstStage.baseDelay * 0.8f < tileSize + 2)
    {
        for (auto& frame : wet) frame = process (frame);
        return;
    }
    using Lane = std::array<float, tileSize>;
    std::array<Lane, 3> values;
    const auto renderStage = [&] (Stage& stage, auto source, Ramp& sweep) {
        const auto start = stage.index;
        const auto length = stage.buffer.size() / values.size();
        const auto mask = length - 1;
        std::array<Lane, 3> delays;
        for (int frame = 0; frame < tileSize; ++frame)
        {
            const auto input = source (frame);
            const auto sweeps = stage.nextSweeps();
            const float amount = sweep.next();
            for (size_t i = 0; i < values.size(); ++i)
            {
                stage.buffer[i * length + stage.index] = input[i];
                delays[i][frame] = stage.baseDelay + amount * sweeps[i];
            }
            stage.index = (stage.index + 1) & mask;
        }

        for (size_t i = 0; i < values.size(); ++i)
        {
            const auto* voice = stage.buffer.data() + i * length;
            for (int frame = 0; frame < tileSize; frame += 4)
            {
                const auto* delay = delays[i].data() + frame;
                auto* out = values[i].data() + frame;
                // A constant integer delay gives four overlapping contiguous reads.
                const int whole = static_cast<int> (delay[0]);
                const auto pos = (start + frame - whole) & mask;
                if (pos >= 2 && pos + 4 < length && whole == static_cast<int> (delay[1])
                    && whole == static_cast<int> (delay[2]) && whole == static_cast<int> (delay[3]))
                {
                    const auto* p = voice + pos;
                    simd::store (out, catmullRom (simd::load (p + 1), simd::load (p),
                                                  simd::load (p - 1), simd::load (p - 2),
                                                  simd::load (delay) - static_cast<float> (whole)));
                    continue;
                }
                for (int j = 0; j < 4; ++j)
                    out[j] = readVoice (voice, mask, start + frame + j, delay[j]);
            }
        }
    };

    renderStage (firstStage, [&] (int frame) {
        const float mono = 0.5f * (wet[frame][0] + wet[frame][1]);
        return Voices { mono, mono, mono };
    }, depth);
    // Gather the full tile before overwriting the first stage's interpolated values.
    renderStage (secondStage, [&] (int frame) {
        return Voices { values[0][frame], values[1][frame], values[2][frame] };
    }, secondDepth);
    for (int frame = 0; frame < tileSize; ++frame)
        wet[frame] = combine (wet[frame], values[0][frame], values[1][frame], values[2][frame]);
}
#endif
}
