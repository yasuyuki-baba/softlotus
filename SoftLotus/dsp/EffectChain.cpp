#include "EffectChain.h"

#include <bit>
#include <functional>

namespace softlotus
{
namespace
{
constexpr float outputLimit = 0.944060876f;

float sanitize (float sample)
{
    return std::isfinite (sample) ? sample : 0.0f;
}
}

// Map the analog shelf (1 + s * zeroTime) / (1 + s * poleTime)
// to a matched pole and zero, preserving unity gain at DC.
void EffectChain::Emphasis::reset (double rate, double zeroTime, double poleTime)
{
    history = {};
    pole = static_cast<float> (std::exp (-1 / (rate * poleTime)));
    gain = static_cast<float> (std::expm1 (-1 / (rate * poleTime))
                             / std::expm1 (-1 / (rate * zeroTime)));
}

std::array<float, 2> EffectChain::Emphasis::process (Stereo input)
{
    for (int ch = 0; ch < 2; ++ch)
    {
        const float delta = input[ch] - history[ch];
        history[ch] = flushTiny (sanitize (input[ch] - pole * delta));
        input[ch] = sanitize (input[ch] + (gain - 1) * delta);
    }
    return input;
}

void EffectChain::StereoSpread::reset (double rate)
{
    const auto samples = [rate] (int n) { return std::max (1L, std::lround (rate * n / 48000.0)); };
    onset.reset (samples (1631));
    constexpr std::array lengths { 349, 529, 743, 971, 1213 };
    for (size_t i = 0; i < diffusers.size(); ++i)
        diffusers[i].reset (samples (lengths[i]));
    midRate = static_cast<float> (-std::expm1 (-2 * std::numbers::pi * 300 / rate));
    sideRate = static_cast<float> (-std::expm1 (-2 * std::numbers::pi * 240 / rate));
    valid = 0;
    lowMid = lowMid2 = lowSide = 0;
}

void EffectChain::StereoSpread::process (Stereo& wet)
{
    const float mix = amount.next();
    if (mix == 0)
    {
        // Invalidate all six lines without clearing their buffers on the audio thread.
        valid = 0;
        lowMid = lowMid2 = lowSide = 0;
        return;
    }

    const auto highPass = [] (float x, float& low, float rate) {
        low = flushTiny (low + rate * (x - low));
        return x - low;
    };
    const float mid = highPass (0.5f * (wet[0] + wet[1]), lowMid, midRate);
    const float side = highPass (0.5f * (wet[0] - wet[1]), lowSide, sideRate);
    // Let the attack arrive first. Scatter only the upper part of the center
    // signal into the sides, outside the reverb feedback network.
    float reflection = onset.front (valid);
    // Fade the send too, or its first sample can click after the onset delay.
    onset.push (mix * highPass (mid, lowMid2, midRate));
    constexpr std::array gains { .65f, -.64f, .62f, -.60f, .64f };
    for (size_t i = 0; i < diffusers.size(); ++i)
        reflection = diffusers[i].diffuse (reflection, gains[i], diffusers[i].front (valid));
    if (valid < onset.buffer.size()) ++valid;

    const float extra = mix * (.69f * reflection + .13f * side);
    // Match the listening comparison level as the new reflections fade in.
    const float trim = 1.f - .09f * mix;
    wet[0] = trim * (wet[0] + extra);
    wet[1] = trim * (wet[1] - extra);
}

void EffectChain::finishFrame (Stereo& wet)
{
    wet = deEmphasis.process (wet);
    spread.process (wet);
    limiter.process (wet);
}

void EffectChain::PeakLimiter::reset (double rate)
{
    gain = 1;
    remaining = 0;
    holdFrames = static_cast<int> (std::lround (0.005 * rate));
    release = -std::expm1 (-1.0 / (0.050 * rate));
}

void EffectChain::PeakLimiter::process (std::array<float, 2>& wet)
{
    wet[0] = sanitize (wet[0]);
    wet[1] = sanitize (wet[1]);
    const double peak = std::max (std::abs (wet[0]), std::abs (wet[1]));
    constexpr double knee = 0.707945784; // -3 dBFS
    constexpr double span = outputLimit - knee;
    double target = 1;
    if (peak > knee)
    {
        // Unity slope at the knee, approaching the ceiling without a flat top.
        const double excess = peak - knee;
        target = (knee + span * excess / (span + excess)) / peak;
    }

    // Catch the current sample without lookahead. Hold through zero crossings
    // and release both channels together to preserve the stereo image.
    if (target < gain)
    {
        gain = target;
        remaining = holdFrames;
    }
    else if (remaining > 0)
        --remaining;
    else if (gain < 1)
    {
        gain += release * (target - gain);
        if (target == 1 && 1 - gain < 1e-8)
            gain = 1;
    }
    if (gain < 1)
        for (auto& sample : wet)
            sample = static_cast<float> (sample * gain);
}

void EffectChain::Filter::configure (double rate, float cutoff)
{
    const auto frequency = std::min (static_cast<double> (cutoff), rate * 0.49);
    setPrewarpedCutoff (static_cast<float> (std::tan (std::numbers::pi * frequency / rate)));
}

float EffectChain::Filter::process (float input, bool highPass)
{
    const auto high = h * (input - state1 * (std::numbers::sqrt2_v<float> + g) - state2);
    const auto band = g * high + state1;
    const auto low = g * band + state2;
    state1 = flushTiny (g * high + band);
    state2 = flushTiny (g * band + low);
    return highPass ? high : low;
}

void EffectChain::DelayLine::reset (int size)
{
    buffer.assign (static_cast<size_t> (size), 0.0f);
    position = 0;
}

void EffectChain::reset (double rate, const Parameters& parameters, bool enableSymphonic,
                        const effects::FXParameters& settings, double bpm)
{
    fx = effects::constrainFXParameters (settings);
    sampleRate = std::isfinite (rate) && rate > 0.0 ? rate : 44100.0;
    // IC102: R108 + (R109 || R110), C107. IC108: R156 + (R154 || R158), C142.
    // Omit the fixed line gains and the subsonic coupling networks.
    preEmphasis.reset (sampleRate, (2200 + 5000) * 6.8e-9, 2200 * 6.8e-9);
    deEmphasis.reset (sampleRate, (100 + 4700. * 11000 / 15700) * 4.7e-9, 11100 * 4.7e-9);
    delay.reset (sampleRate, constrainParameter (feedback, parameters[feedback]), fx[effects::delayPan]);
    symphonic.reset (sampleRate, enableSymphonic);
    routing = Routing::from (fx);
    spaceFade.reset (1, static_cast<int> (sampleRate * 0.02));
    routeWarmup = 0;
    modulationSend.reset (1, static_cast<int> (0.005 * sampleRate));
    routeFade.reset (1, static_cast<int> (sampleRate * 0.02));
    spread.reset (sampleRate);
    limiter.reset (sampleRate);
    compEnvelope = 0;
    bass = eqState1 = eqState2 = treble = {};
    preDelayIndex = 0;
    // Cover the full range at the host rate, including all four interpolation taps.
    const auto maxTap = static_cast<unsigned> (std::ceil (.001 * sampleRate * parameterSpecs[preDelay].maximum));
    preDelaySize = static_cast<int> (std::bit_ceil (maxTap + 4u));
    preDelayBuffer.resize (preDelaySize);
    // The write head restarts at zero. Only the end of the ring can be
    // reached before it is overwritten, even if the tap changes immediately.
    const int history = static_cast<int> (maxTap) + 3;
    std::fill (preDelayBuffer.end() - history, preDelayBuffer.end(), Stereo {});
    reverb.reset (sampleRate);
    outputMixRamp.reset (0.01f * fx[effects::outputMix],
                         static_cast<int> (std::lround (sampleRate * 0.03)));
    parametersValid = false;
    fxConfigured = false;
    setFXParameters (fx, bpm);
    update (parameters);
    chainTap.reset (chainTap.requested, static_cast<int> (0.03 * sampleRate));
}

bool EffectChain::tailTransitioning() const
{
    // The host already sees the target tail. The old taps and returns can
    // still sound during a fade, even after several silent blocks.
    if (outputMixRamp.remaining) return true;
    if (outputMixRamp.current == 0) return false;
    if (spaceFade.remaining || routeFade.remaining || chainTap.moving()) return true;
    if (!routing.parallel())
        return delay.transitioning() || reverb.transitioning();
    if (parallelFade.remaining) return true;
    if (parallelFade.current == 0) return false;
    if (spaceMix.remaining) return true;
    if (spaceMix.current == 0) return false;
    return hallShare.remaining || spaceGain.remaining
        || (hallShare.current < 1 && delay.transitioning())
        || (hallShare.current > 0 && reverb.transitioning());
}

void EffectChain::setFXParameters (const effects::FXParameters& settings, double bpm)
{
    using namespace effects;
    const auto values = constrainFXParameters (settings);
    outputMixRamp.setTarget (0.01f * values[outputMix]);
    fx[outputMix] = values[outputMix];
    const double tempo = validTempo (bpm);
    const bool retime = delay.tempo != tempo && values[delaySync] >= .5f;
    delay.tempo = tempo;
    if (fxConfigured && fx == values)
    {
        if (retime) delay.retime (sampleRate, fx);
        return;
    }
    // Automation can arrive every sample. Rebuild only the coefficients
    // affected by this edit and leave unrelated ramps running.
    const bool initial = !fxConfigured;
    const auto previous = fx;
    fx = values;
    fxConfigured = true;
    const auto changed = [&] (auto... ids) {
        return initial || ((previous[ids] != fx[ids]) || ...);
    };
    const auto configureRamp = [&] (Ramp& ramp, float target) {
        ramp.configure (target, static_cast<int> (sampleRate * 0.03), initial);
    };
    if (changed (compThreshold, thresholdTrim))
        configureRamp (thresholdGain, decibels (fx[compThreshold] + fx[thresholdTrim]));
    if (changed (compLevel)) configureRamp (compMakeupGain, decibels (fx[compLevel]));
    if (changed (effects::compAttack))
        configureRamp (compAttack, static_cast<float> (std::exp (-1.0 / (0.001 * fx[effects::compAttack] * sampleRate))));
    if (initial) compRelease = static_cast<float> (std::exp (-1.0 / (0.120 * sampleRate)));
    configureRamp (compExponent, fx[compInfiniteRatio] >= 0.5f ? 1.0f : 1.0f - 1.0f / fx[compRatio]);
    configureRamp (hallShare, 0.01f * fx[reverbShare]);
    configureRamp (spaceMix, 0.01f * fx[parallelMix]);
    if (changed (parallelLevel)) configureRamp (spaceGain, decibels (fx[parallelLevel]));
    const auto requested = Routing::from (fx);
    spaceFade.setTarget (routing.order == requested.order ? 1.f : 0.f);
    configureRamp (compFade, fx[compOn] >= .5f);
    configureRamp (eqFade, fx[eqOn] >= .5f);
    configureRamp (modulationFade, fx[symOn] >= .5f && symphonic.isAvailable());
    // Add width only to the combined reverb and modulation sound.
    float spreadAmount = fx[reverbOn] >= .5f && modulationFade.target > 0
        ? .01f * fx[reverbMix] * std::min (1.f, .025f * fx[symMix]) : 0.f;
    if (requested.parallel())
        spreadAmount *= .01f * fx[parallelMix] * std::min (1.f, .02f * fx[reverbShare]);
    configureRamp (spread.amount, spreadAmount);
    configureRamp (parallelFade, std::max (fx[delayOn], fx[reverbOn]) >= .5f);
    routeFade.setTarget (routing.preReverb == requested.preReverb ? 1.f : 0.f);

    if (retime || changed (delayOn, delayLeft, delayRight, delayMix, delayLevel, delayPan,
                           delaySync, delayLeftNote, delayRightNote))
        delay.configure (sampleRate, fx);
    if (changed (reverbOn, reverbHigh, reverbMix, reverbLevel, reverbDelay, shimmer, parallelOn))
        reverb.configure (fx);
    if (changed (symSpeed, symDepth, symMix, symLevel, modPre, parallelOn, reverbFirst,
                 delayOn, reverbOn, reverbMix))
        symphonic.configure (sampleRate, fx);

    if (changed (eqLow, eqHigh, eqMid, eqFrequency, eqLevel))
        configureEQ ({ initial, changed (eqLow), changed (eqHigh), changed (eqMid), changed (eqLevel) });
}

void EffectChain::automateInput (const Automation& targets)
{
    auto& frequency = fx[effects::eqFrequency];
    if (frequency == targets.frequency) return;
    frequency = effects::constrainFXParameter (effects::eqFrequency, targets.frequency);
    configureEQ ({});
}

void EffectChain::automateTempo (const Automation& targets)
{
    if (delay.tempo == targets.tempo) return;
    delay.tempo = effects::validTempo (targets.tempo);
    if (fx[effects::delaySync] >= .5f) delay.retime (sampleRate, fx);
}

void EffectChain::automateDecay (const Automation& targets)
{
    if (cachedParameters[decay] == targets.seconds) return;
    cachedParameters[decay] = targets.seconds;
    reverb.setDecay (constrainParameter (decay, targets.seconds));
}

void EffectChain::automateMix (const Automation& targets)
{
    auto& mix = fx[effects::outputMix];
    if (mix == targets.mix) return;
    mix = effects::constrainFXParameter (effects::outputMix, targets.mix);
    outputMixRamp.setTarget (.01f * mix);
}

void EffectChain::update (const Parameters& parameters)
{
    if (parametersValid && parameters == cachedParameters)
        return;

    parametersValid = true;
    cachedParameters = parameters;
    const auto value = [&] (Parameter index) { return constrainParameter (index, parameters[index]); };
    delay.setFeedback (value (feedback));

    reverb.setDecay (value (decay));

    const auto delay = static_cast<float> (std::min (sampleRate * 0.001 * value (preDelay),
                                                     static_cast<double> (preDelaySize - 4)));
    const int delayOffset = std::max (0, static_cast<int> (delay) - 1);
    const auto fraction = delay - static_cast<float> (delayOffset);
    chainTap.request ({ delayOffset, {
        -(fraction - 1) * (fraction - 2) * (fraction - 3) / 6,
        fraction * (fraction - 2) * (fraction - 3) / 2,
        -fraction * (fraction - 1) * (fraction - 3) / 2,
        fraction * (fraction - 1) * (fraction - 2) / 6
    } });
}

std::array<float, 2> EffectChain::prepareFrame (float left, float right)
{
    const auto dry = preEmphasis.process ({ sanitize (left), sanitize (right) });
    const auto detector = std::max (std::abs (dry[0]), std::abs (dry[1]));
    const float compGain = compressInput (detector);
    const Stereo source { dry[0] * compGain, dry[1] * compGain };
    if (eqBlend.remaining) advanceEQ();
    const float amount = eqFade.next();
    if (amount == 0)
    {
        bass = treble = eqState1 = eqState2 = {};
        return source;
    }
    Stereo result { equalizeInput (0, source[0]), equalizeInput (1, source[1]) };
    if (amount != 1)
        for (int ch = 0; ch < 2; ++ch)
            result[ch] = std::lerp (source[ch], result[ch], amount);
    return result;
}

EffectChain::Stereo EffectChain::modulate (Stereo input)
{
    // The recursive side path can replay an abrupt change of source long
    // after the modulation output has faded back in. Taper its input too.
    auto send = input;
    if (routeFade.remaining || routeWarmup || modulationSend.remaining)
    {
        const bool closing = routeFade.target == 0 && routeFade.remaining <= modulationSend.length;
        modulationSend.setTarget (closing ? 0.f : 1.f);
        const float gain = modulationSend.next();
        for (auto& sample : send) sample *= gain;
    }
    const auto result = symphonic.process (send);
    const float active = modulationFade.next();
    if (routeWarmup > 0)
    {
        --routeWarmup;
        return input;
    }
    const float amount = routeFade.next() * active;
    if (amount == 0) return input;
    if (amount == 1) return result;
    return { std::lerp (input[0], result[0], amount), std::lerp (input[1], result[1], amount) };
}

EffectChain::Stereo EffectChain::parallelSpace (Stereo input)
{
    // Parallel reverb and delay share one direct path. Neither return contains the dry input.
    const auto echoes = delay.process (input, true);
    const auto tail = reverb.process (input, true);
    const float share = hallShare.next(), mix = spaceMix.next(), gain = spaceGain.next();
    const float active = parallelFade.next();
    if (active == 0)
        return input;
    for (int ch = 0; ch < 2; ++ch)
    {
        const float wet = std::lerp (echoes[ch], tail[ch], share);
        const float combined = gain * std::lerp (input[ch], wet, mix);
        input[ch] = active == 1 ? combined : std::lerp (input[ch], combined, active);
    }
    return input;
}

std::array<float, 2> EffectChain::processFrame (float left, float right)
{
    const auto delayed = preDelayFrame (prepareFrame (left, right));
    preDelayIndex = (preDelayIndex + 1) & (preDelaySize - 1);

    // Bring each downstream input to the same signal at the handoff.
    // A fade on the final output alone lets a step escape later from a tap.
    const float amount = spaceFade.next();
    const auto blend = [&] (Stereo signal) {
        if (amount != 1)
            for (int ch = 0; ch < 2; ++ch)
                signal[ch] = std::lerp (delayed[ch], signal[ch], amount);
        return signal;
    };
    Stereo wet;
    if (routing.order == SpaceOrder::delayFirst)
    {
        const auto excitation = blend (delay.process (delayed));
        wet = reverb.process (routing.preReverb ? blend (modulate (excitation)) : excitation);
    }
    else
    {
        const auto excitation = routing.preReverb ? blend (modulate (delayed)) : delayed;
        if (routing.parallel())
            wet = parallelSpace (excitation);
        else
        {
            bool returned = false;
            const auto signal = reverb.process (excitation, false, &returned);
            wet = delay.process (blend (signal), false, amount > 0 && returned);
        }
    }
    if (amount != 1)
    {
        // When both routes change, the two fades briefly expose the full
        // pre-delay signal. Trim only that bridge for wet sounds so it
        // does not drive the limiter harder than either preset.
        const float bridge = 1.f - .5f * reverb.wetAmount() * (1.f - routeFade.current);
        for (int ch = 0; ch < 2; ++ch)
            wet[ch] = std::lerp (bridge * delayed[ch], wet[ch], amount);
    }
    if (!routing.preReverb) wet = modulate (wet);
    if (!spaceFade.remaining && amount == 0)
    {
        // A delay recorded downstream of Reverb must never feed that tank
        // again, even via an intermediate parallel route. Preserve the tank.
        if (routing.order == SpaceOrder::reverbFirst && delay.hasReverbHistory())
            delay.restartRecording();
        // In Delay First, pre-reverb modulation also carries the old echoes.
        if (routing.order == SpaceOrder::delayFirst && routing.preReverb)
        {
            symphonic.clearHistory();
            // The new source can be heard a voice delay after this handoff,
            // even if the modulation position itself did not change.
            modulationSend.reset (0, modulationSend.length);
            modulationSend.setTarget (1);
        }
        routing.order = Routing::from (fx).order;
        // The parallel ramps do not run in serial. At the dry handoff we can
        // apply their latest targets before the new route starts fading in.
        if (routing.parallel())
            for (auto* ramp : { &hallShare, &spaceMix, &spaceGain, &parallelFade })
                ramp->reset (ramp->target, ramp->length);
        spaceFade.setTarget (1);
    }
    // Change topology only at unity bypass, once both stages have run.
    if (!routeFade.remaining && routeFade.current == 0)
    {
        routing.preReverb = Routing::from (fx).preReverb;
        if (routing.preReverb) symphonic.clearHistory();
        // Prime both delay stages from the new source before fading back in.
        routeWarmup = static_cast<int> (0.025 * sampleRate);
        routeFade.setTarget (1);
    }
    finishFrame (wet);
    return wet;
}

#if SOFTLOTUS_HAS_SIMD4
template<typename Sample>
int EffectChain::processStereoTiles (const Sample* const* inputs, Sample* const* outputs, int frames,
                                     const Automation* targets)
{
    // Reading a tile ahead is safe for separate buffers and exact in-place
    // buffers. Shifted overlap must keep the original frame-by-frame order.
    const auto shiftedOverlap = [frames] (const Sample* a, const Sample* b) {
        const std::less<const Sample*> before;
        return a != b && before (a, b + frames) && before (b, a + frames);
    };
    if (inputs && (shiftedOverlap (inputs[0], outputs[0]) || shiftedOverlap (inputs[0], outputs[1])
                   || shiftedOverlap (inputs[1], outputs[0]) || shiftedOverlap (inputs[1], outputs[1])
                   || shiftedOverlap (outputs[0], outputs[1])))
        return 0;

    const int processed = frames - frames % tileSize;
    for (int start = 0; start < processed; start += tileSize)
    {
        Tile<Sample> dry;
        StereoTile wet;
        for (int frame = 0; frame < tileSize; ++frame)
        {
            if (inputs) dry[frame] = { inputs[0][start + frame], inputs[1][start + frame] };
            else dry[frame] = {};
            if (targets) automateInput (targets[frame]);
            wet[frame] = prepareFrame (static_cast<float> (dry[frame][0]),
                                       static_cast<float> (dry[frame][1]));
        }

        processPreDelayTile (wet);
        // Each stage consumes its own target immediately before the matching
        // sample. Modulation can still process a full tile between the stages.
        const auto space = [&] (auto process) {
            for (int i = 0; i < tileSize; ++i)
            {
                if (targets)
                {
                    automateTempo (targets[i]);
                    automateDecay (targets[i]);
                }
                wet[i] = process (wet[i]);
            }
        };
        if (routing.parallel())
        {
            if (routing.preReverb) symphonic.processTile (wet);
            space ([&] (Stereo sample) { return parallelSpace (sample); });
            if (!routing.preReverb) symphonic.processTile (wet);
        }
        else if (routing.order == SpaceOrder::reverbFirst)
        {
            if (routing.preReverb) symphonic.processTile (wet);
            space ([&] (Stereo sample) {
                bool returned = false;
                const auto signal = reverb.process (sample, false, &returned);
                return delay.process (signal, false, returned);
            });
            if (!routing.preReverb) symphonic.processTile (wet);
        }
        else if (routing.preReverb)
        {
            for (int i = 0; i < tileSize; ++i)
            {
                if (targets) automateTempo (targets[i]);
                wet[i] = delay.process (wet[i]);
            }
            symphonic.processTile (wet);
            for (int i = 0; i < tileSize; ++i)
            {
                if (targets) automateDecay (targets[i]);
                wet[i] = reverb.process (wet[i]);
            }
        }
        else
        {
            space ([&] (Stereo sample) { return reverb.process (delay.process (sample)); });
            symphonic.processTile (wet);
        }
        for (auto& sample : wet)
            finishFrame (sample);
        if (outputs)
            mixStereoTile (dry, wet, outputs[0] + start, outputs[1] + start, targets);
        else
            // A silent host gap still ages the complete tail and the dry/wet ramp.
            for (int i = 0; i < tileSize && outputMixRamp.remaining; ++i) outputMixRamp.next();
        if (targets) targets += tileSize;
    }
    return processed;
}

template int EffectChain::processStereoTiles<float> (const float* const*, float* const*, int, const Automation*);
template int EffectChain::processStereoTiles<double> (const double* const*, double* const*, int, const Automation*);

void EffectChain::mixStereoTile (const StereoTile& dry, const StereoTile& wet, float* left, float* right,
                                 const Automation* targets)
{
    if (!targets && outputMixRamp.remaining == 0 && outputMixRamp.current == 1.0f)
    {
        for (int frame = 0; frame < tileSize; ++frame)
        {
            left[frame] = wet[frame][0];
            right[frame] = wet[frame][1];
        }
        return;
    }

    using simd::Floats;
    for (int frame = 0; frame < tileSize; frame += 2)
    {
        if (targets) automateMix (targets[frame]);
        const auto firstMix = outputMixRamp.next();
        if (targets) automateMix (targets[frame + 1]);
        const auto secondMix = outputMixRamp.next();
        const Floats a { sanitize (dry[frame][0]), sanitize (dry[frame][1]),
                         sanitize (dry[frame + 1][0]), sanitize (dry[frame + 1][1]) };
        const Floats b { wet[frame][0], wet[frame][1], wet[frame + 1][0], wet[frame + 1][1] };
        const Floats t { firstMix, firstMix, secondMix, secondMix };
        const auto result = simd::select (t == 1.0f, b, simd::interpolate (a, b, t));
        left[frame] = result[0];
        right[frame] = result[1];
        left[frame + 1] = result[2];
        right[frame + 1] = result[3];
    }
}

void EffectChain::mixStereoTile (const Tile<double>& dry, const StereoTile& wet, double* left, double* right,
                                 const Automation* targets)
{
    for (int frame = 0; frame < tileSize; ++frame)
    {
        if (targets) automateMix (targets[frame]);
        const double mix = outputMixRamp.next();
        left[frame] = mix == 1.0 ? wet[frame][0] : blendOutput (dry[frame][0], double (wet[frame][0]), mix);
        right[frame] = mix == 1.0 ? wet[frame][1] : blendOutput (dry[frame][1], double (wet[frame][1]), mix);
    }
}
#endif
}
