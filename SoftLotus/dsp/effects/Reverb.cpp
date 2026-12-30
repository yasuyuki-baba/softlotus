#include "../EffectChain.h"
#include <bit>
#include <cstdint>

namespace softlotus
{
namespace
{
// Timing targets in seconds preserve the spacing of the first arrivals and
// the four loop periods. Round to samples only when the sample rate changes.
constexpr std::array offsets { 0.010976, 0.012480 };
constexpr std::array periods { 0.090075, 0.083055, 0.070693, 0.055396 };
constexpr std::array spacings { 0.001440, 0.001440, 0.002336, 0.000832 };
// For each all-pass the first impulse sample is -g, so its energy share is g^2.
const std::array diffuserGains { std::sqrt (0.480f), std::sqrt (0.5225f), std::sqrt (0.4855f), std::sqrt (0.4855f) };
constexpr std::array sweepRates { 0.39, 0.57 };
constexpr float reverbSend = 0.015f;

// The sample signs at a fractional tap are unpredictable. Use the branchless
// interpolation path even for a single tap, keeping lerp's rounding rules.
inline float interpolateTap (float a, float b, float t)
{
#if SOFTLOTUS_HAS_SIMD4
    using simd::Floats;
    return simd::interpolate (Floats { a, a, a, a }, Floats { b, b, b, b }, Floats { t, t, t, t })[0];
#else
    return std::lerp (a, b, t);
#endif
}

float highPole (int index, double rate)
{
    // Space the first five cutoffs by 1 kHz, then use half steps up to 10 kHz.
    const double cutoff = index <= 4 ? 4000 + 1000 * index
                        : index == 9 ? 11000 : 6000 + 500 * index;
    const double g = std::tan (std::numbers::pi * std::min (0.49, cutoff / rate));
    return static_cast<float> ((1 - g) / (1 + g));
}
}

void EffectChain::Reverb::FeedbackNetwork::ModulatedAllPass::reset (double rate, size_t stage)
{
    // Audition I, in samples at 48 kHz. Each lane follows one feedback loop.
    constexpr int delays[3][4] { { 23, 31, 8, 29 }, { 53, 67, 73, 59 }, { 107, 89, 113, 97 } };
    center = stage == 1 ? -0.53f : 0.47f;
    for (size_t i = 0; i < lengths.size(); ++i)
    {
        lengths[i] = std::max (1L, std::lround (rate * delays[stage][i] / 48000.));
        const double phase = 2.3 * i + 1.7 * stage;
        sine[i] = initialSine[i] = std::sin (phase);
        cosine[i] = initialCosine[i] = std::cos (phase);
        const double step = 2 * std::numbers::pi * (0.31 + 0.083 * i + 0.139 * stage) / rate;
        stepSine[i] = std::sin (step);
        stepCosine[i] = std::cos (step);
    }
    ring.assign (std::bit_ceil (*std::max_element (lengths.begin(), lengths.end())), Frame {});
    position = 0;
}

void EffectChain::Reverb::FeedbackNetwork::ModulatedAllPass::process (Frame& input, auto valid)
{
    // Read each lane at its own delay before writing the next contiguous frame.
    const size_t mask = ring.size() - 1;
    Frame delayed, write;
    for (size_t i = 0; i < lengths.size(); ++i)
        delayed[i] = valid >= lengths[i] ? ring[(position - lengths[i]) & mask][i] : 0.f;

    // Orthogonal scattering preserves energy as the coefficients change.
    constexpr float depth = 0.24f;
#if SOFTLOTUS_HAS_SIMD4
    const auto g = simd::rotateFour (sine.data(), cosine.data(), stepSine.data(), stepCosine.data(), center, depth);
    const auto k = simd::squareRoot (1.f - g * g);
    const auto x = simd::load (input.data()), y = simd::load (delayed.data());
    simd::store (write.data(), k * x + g * y);
    simd::store (input.data(), k * y - g * x);
#else
    for (size_t i = 0; i < lengths.size(); ++i)
    {
        const double next = sine[i] * stepCosine[i] + cosine[i] * stepSine[i];
        cosine[i] = cosine[i] * stepCosine[i] - sine[i] * stepSine[i];
        sine[i] = next;
        const float g = static_cast<float> (center + depth * next);
        const float k = std::sqrt (1.f - g * g);
        write[i] = k * input[i] + g * delayed[i];
        input[i] = k * delayed[i] - g * input[i];
    }
#endif
    for (auto& sample : write) sample = flushTiny (sample);
    // Ring lengths are powers of two. Correct accumulated rotation error once per wrap.
    if (position == mask)
    {
#if SOFTLOTUS_HAS_SIMD4
        simd::normalizeFour (sine.data(), cosine.data());
#else
        for (size_t i = 0; i < sine.size(); ++i)
        {
            const double scale = 1.0 / std::sqrt (sine[i] * sine[i] + cosine[i] * cosine[i]);
            sine[i] *= scale;
            cosine[i] *= scale;
        }
#endif
    }
    ring[position] = write;
    position = (position + 1) & mask;
}

void EffectChain::Reverb::FeedbackNetwork::reset (double rate)
{
    previous = filtered = bass = {};
    bassRate = static_cast<float> (-std::expm1 (-2 * std::numbers::pi * 300 / rate));
    for (size_t j = 0; j < scatter.size(); ++j)
        scatter[j].reset (rate, j);
    for (size_t i = 0; i < delay.size(); ++i)
    {
        const double period = periods[i];
        const auto spacing = spacings[i];
        const int inner = std::max (1, static_cast<int> (std::lround (rate * spacing)));
        delay[i].reset (std::max (1, static_cast<int> (std::lround (period * rate)) - inner));
        diffuser[i].reset (inner);
    }
}

void EffectChain::Reverb::FeedbackNetwork::setDecay (float seconds, int length, bool initial)
{
    // A loop of period P runs T/P times in T seconds. Each pass must
    // attenuate by 10^(-3P/T) for a 60 dB decay.
    // Match the measured tail at 3.4 s. Away from that setting, increase
    // attenuation by up to 2.2% to match the longer and shorter tails.
    const double delta = seconds - 3.4;
    const double correction = 1.0 + 0.022 * delta * delta / (0.25 + delta * delta);
    const double slope = -std::log (1000.0) * correction / seconds;
    bassCut.configure (0.045f * std::min (1.f, 3.4f / seconds), length, initial);
    for (size_t i = 0; i < attenuation.size(); ++i)
        attenuation[i].configure (std::exp (slope * periods[i]), length, initial);
    if (initial) normalizeGains();
}

void EffectChain::Reverb::FeedbackNetwork::normalizeGains()
{
    // The two-tap filter has DC gain 2 / (1 - pole). Its numerator must
    // track the live pole even when Decay is retargeted midway through a fade.
    const double scale = 0.5 * (1.0 - damping.current);
    for (size_t i = 0; i < gains.size(); ++i)
        gains[i] = static_cast<float> (scale * attenuation[i].current);
}

void EffectChain::Reverb::FeedbackNetwork::advance()
{
    if (!transitioning()) return;
    damping.next();
    bassCut.next();
    for (auto& lane : attenuation) lane.next();
    normalizeGains();
}

std::array<float, 2> EffectChain::Reverb::FeedbackNetwork::process (const Stereo& input, auto valid)
{
    const float pole = damping.current, cut = bassCut.current;
    std::array<float, 4> taps;
    for (size_t i = 0; i < delay.size(); ++i)
        taps[i] = diffuser[i].diffuse (delay[i].front (valid), diffuserGains[i], diffuser[i].front (valid));
    for (auto& stage : scatter)
        stage.process (taps, valid);
    // Independent loop filters share one SIMD vector. Keep explicit denormal
    // suppression on the scalar path when hardware flushing is disabled.
#if SOFTLOTUS_HAS_SIMD4 && !defined(SOFTLOTUS_FORCE_SOFTWARE_FLUSH)
    const auto x = simd::load (taps.data());
    const auto low = simd::load (bass.data());
    const auto nextLow = low + bassRate * (x - low);
    const auto send = x - cut * nextLow;
    const auto gain = simd::load (gains.data());
    const auto output = gain * (send + simd::load (previous.data())) + pole * simd::load (filtered.data());
    simd::store (bass.data(), nextLow);
    simd::store (previous.data(), send);
    simd::store (filtered.data(), output);
#else
    for (size_t i = 0; i < delay.size(); ++i)
    {
        // Shape only the recirculating signal.
        bass[i] = flushTiny (bass[i] + bassRate * (taps[i] - bass[i]));
        const float send = taps[i] - cut * bass[i];
        filtered[i] = flushTiny (gains[i] * (send + previous[i]) + pole * filtered[i]);
        previous[i] = send;
    }
#endif

    // A normalized Hadamard matrix mixes the returns without adding energy.
    const float u = filtered[0] + filtered[1], v = filtered[0] - filtered[1];
    const float w = filtered[2] + filtered[3], z = filtered[2] - filtered[3];
    delay[0].push (input[0] + 0.5f * (u + w));
    delay[1].push (input[1] + 0.5f * (v + z));
    delay[2].push (input[0] + 0.5f * (u - w));
    delay[3].push (-input[1] + 0.5f * (v - z));

    constexpr float scale = 13.68f;
    return { scale * (taps[0] + taps[1] - taps[2] + taps[3]),
             scale * (taps[0] - taps[1] + taps[2] + taps[3]) };
}

void EffectChain::Reverb::Diffusion::reset (double rate, int channel)
{
    // Short all-pass lengths tuned at 48 kHz. Keep the first reflections
    // aligned and decorrelate the late field with a small stereo offset.
    constexpr std::array earlyLengths { 29, 61, 109, 163 };
    constexpr std::array reflectionLengths { 43, 89, 167, 293, 431, 619, 809, 1103, 1307 };
    constexpr std::array lateLengths { 13, 23, 37, 59, 89 };
    const auto samples = [rate] (double seconds) {
        return std::max (1, static_cast<int> (std::lround (rate * seconds)));
    };
    for (size_t i = 0; i < early.size(); ++i)
        early[i].reset (samples (earlyLengths[i] / 48000.0));
    for (size_t i = 0; i < reflections.size(); ++i)
    {
        const int offset = channel * 4 * (static_cast<int> (i) + 1);
        reflections[i].reset (samples ((reflectionLengths[i] + offset) / 48000.0));
    }
    for (size_t i = 0; i < late.size(); ++i)
        late[i].reset (samples ((lateLengths[i] + 2 * channel) / 48000.0));

    tailDelay.reset (samples (0.016));
    upperBand.reset (samples (0.031) + 2); // Longest tap is 29 + 1.6 ms.
    high = low = 0;
    highRate = static_cast<float> (1.0 - std::pow (0.46, 48000.0 / rate));
    lowRate = static_cast<float> (1.0 - std::pow (0.84, 48000.0 / rate));
}

float EffectChain::Reverb::Diffusion::scatter (float input, auto valid)
{
    for (size_t i = 0; i < early.size(); ++i)
        input = early[i].diffuse (input, diffuserGains[i], early[i].front (valid));
    return input;
}

float EffectChain::Reverb::Diffusion::diffuseReflections (float input, auto valid)
{
    for (size_t i = 0; i < reflections.size(); ++i)
        input = reflections[i].diffuse (input, i % 2 ? -0.69f : 0.64f, reflections[i].front (valid));
    return 1.05f * input;
}

float EffectChain::Reverb::Diffusion::spreadTail (float input, const std::array<float, 2>& taps, auto valid)
{
    for (size_t i = 0; i < late.size(); ++i)
        input = late[i].diffuse (input, i % 2 ? 0.64f : -0.67f, late[i].front (valid));

    // Modulate only a band of the diffuse return, outside the feedback loop.
    high = flushTiny (high + highRate * (input - high));
    low = flushTiny (low + lowRate * (high - low));
    const auto write = upperBand.position;
    upperBand.push (high - low);
    const auto read = [&] (float delay) {
        const auto whole = static_cast<size_t> (delay);
        const auto& buffer = upperBand.buffer;
        const auto index = write >= whole ? write - whole : write + buffer.size() - whole;
        const auto previous = index == 0 ? buffer.size() - 1 : index - 1;
        if (whole > valid) return 0.f;
        return interpolateTap (buffer[index], whole < valid ? buffer[previous] : 0.f,
                               delay - static_cast<float> (whole));
    };
    const float delayed = tailDelay.front (valid);
    tailDelay.push (input + 0.65f * (read (taps[0]) + read (taps[1])));
    return delayed;
}

void EffectChain::Reverb::Bell::reset (double rate, double hz, double q, double db)
{
    const double w = 2 * std::numbers::pi * std::min (hz / rate, 0.45);
    const double a = std::pow (10., db / 40.);
    const double alpha = std::sin (w) / (2 * q);
    const double norm = 1. / (1 + alpha / a);
    b0 = static_cast<float> ((1 + alpha * a) * norm);
    b1 = static_cast<float> (-2 * std::cos (w) * norm);
    b2 = static_cast<float> ((1 - alpha * a) * norm);
    a2 = static_cast<float> ((1 - alpha / a) * norm);
    clear();
}

float EffectChain::Reverb::Bell::process (size_t channel, float input)
{
    const float output = b0 * input + s1[channel];
    s1[channel] = flushTiny (b1 * (input - output) + s2[channel]);
    s2[channel] = flushTiny (b2 * input - a2 * output);
    return output;
}

void EffectChain::Reverb::reset (double rate)
{
    const bool sameRate = configured && samplesPerMs == rate / 1000.;
    configured = false;
    time = 0;
    wetIndex = 0;
    highDecay = 0;
    decaySeconds = 0;
    if (sameRate)
    {
        // Invalidate rings rather than reallocating them or regenerating
        // the choir windows. Restart periodic oscillator normalization too.
        clearHistory();
        for (auto& stage : tailNetwork.scatter) stage.position = 0;
        return;
    }

    constexpr std::array diffusionSeconds { 0.0113, 0.0179, 0.0307, 0.0473 };
    for (size_t index = 0; index < entranceDiffusers.size(); ++index)
        entranceDiffusers[index].reset (std::max (1, static_cast<int> (std::lround (diffusionSeconds[index] * rate))));
    wetHistory.assign (static_cast<size_t> (std::ceil (rate * (0.335 + offsets.back()))) + 2, 0.f);
    validFrames = 0;
    quietFrames = 0;
    quietWindow = static_cast<int> (rate);
    secondsPerSample = 1.0 / rate;
    sweepRemaining = 0;
    for (size_t i = 0; i < sweepRates.size(); ++i)
    {
        const double step = 2 * std::numbers::pi * sweepRates[i] / rate;
        stepSin[i] = std::sin (step);
        stepCos[i] = std::cos (step);
    }
    samplesPerMs = rate / 1000.0;
    reflectionHighPass = {};
    reflectionLowPass = {};
    reverbLowPass = {};
    warmth.reset (rate, 760, 0.95, 1.3);
    presence.reset (rate, 2300, 1.1, -2.8);
    for (int channel = 0; channel < 2; ++channel)
    {
        diffusion[channel].reset (rate, channel);
        reflectionHighPass[channel].configure (rate, 1400.0f);
        reflectionLowPass[channel].configure (rate, 2200.0f);
        reverbLowPass[channel].configure (rate, 8000.0f);
    }
    tailNetwork.reset (rate);
    choir.reset (rate);
}

void EffectChain::Reverb::configure (const effects::FXParameters& fx)
{
    const int length = static_cast<int> (samplesPerMs * 30);
    const bool enabled = fx[effects::reverbOn] >= .5f;
    // A fully wet serial return has no direct path while the empty tank fills.
    // Keep the bypass signal longer on cold entry only. Exits still take 30 ms.
    const bool cold = configured && enabled && active.current == 0
                      && !Routing::from (fx).parallel() && fx[effects::reverbMix] == 100;
    const int fade = cold ? static_cast<int> (samplesPerMs * (180 + fx[effects::reverbDelay])) : length;
    active.configure (enabled, fade, !configured);
    outputLevel.configure (effects::decibels (fx[effects::reverbLevel]), length, !configured);
    mixAmount.configure (0.01f * fx[effects::reverbMix], length, !configured);
    shimmerAmount.configure (.01f * fx[effects::shimmer], length, !configured);
    const float delay = static_cast<float> (samplesPerMs * fx[effects::reverbDelay]);
    if (!configured)
    {
        wetTap.reset (delay, length);
        configured = true;
    }
    else wetTap.request (delay);
    if (highDecay != fx[effects::reverbHigh])
    {
        highDecay = fx[effects::reverbHigh];
        // A Decay sweep must not restart the damping ramp.
        const auto rate = samplesPerMs * 1000.0;
        const int index = std::min (8, static_cast<int> (highDecay) - 1);
        const float basePole = std::lerp (highPole (index, rate), highPole (index + 1, rate), highDecay - (index + 1));
        const float scale = 1.f + 0.75f * (highDecay - 1.f) / 9.f;
        const float g = scale * (1.f - basePole) / (1.f + basePole);
        tailNetwork.damping.configure ((1.f - g) / (1.f + g), length, decaySeconds == 0);
    }
}

void EffectChain::Reverb::setDecay (float seconds)
{
    if (seconds == decaySeconds) return;
    tailNetwork.setDecay (seconds, static_cast<int> (samplesPerMs * 30), decaySeconds == 0);
    decaySeconds = seconds;
}

// Every ring advances once per active frame. Invalidate all taps at once
// without writing the delay storage on the audio thread.
void EffectChain::Reverb::clearHistory()
{
    sweepRemaining = 0;
    warmth.clear();
    choir.clear();
    presence.clear();
    for (auto* filters : { &reflectionHighPass, &reflectionLowPass, &reverbLowPass })
        for (auto& filter : *filters)
            filter.state1 = filter.state2 = 0;
    tailNetwork.previous = tailNetwork.filtered = tailNetwork.bass = {};
    for (auto& stage : tailNetwork.scatter)
    {
        stage.sine = stage.initialSine;
        stage.cosine = stage.initialCosine;
    }
    for (auto& path : diffusion)
        path.high = path.low = 0;
    quietFrames = 0;
    validFrames = 0;
}

EffectChain::Stereo EffectChain::Reverb::process (const Stereo& excitation, bool wetOnly, bool* recordedWet)
{
    auto input = (excitation[0] + excitation[1]) * reverbSend;
    const float bypassBlend = active.next(), outputGain = outputLevel.next(), mix = mixAmount.next();
    const float blend = wetTap.next();
    shimmerAmount.next();
    tailNetwork.advance();
    const auto phaseTime = time;
    time += secondsPerSample;
    if (time >= 100.0) time -= 100.0;

    const auto combine = [&] (const Stereo& wetSignal) {
        // Identify actual returns, including those recorded during a bypass
        // fade. The switch or Mix at a later handoff cannot tell us this.
        if (recordedWet && mix > 0 && (wetSignal[0] != 0 || wetSignal[1] != 0))
            *recordedWet = true;
        Stereo result {};
        for (int ch = 0; ch < 2; ++ch)
        {
            result[ch] = wetOnly ? outputGain * mix * wetSignal[ch]
                                 : outputGain * std::lerp (excitation[ch], wetSignal[ch], mix);
            if (bypassBlend != 1)
                result[ch] = std::lerp (wetOnly ? 0.f : excitation[ch], result[ch], bypassBlend);
        }
        return result;
    };
    const bool silent = input == 0;
    if (bypassBlend == 0 || (isIdle() && silent))
    {
        if (!isIdle()) clearHistory();
        if (bypassBlend == 0) return wetOnly ? Stereo {} : excitation;
        // Opposite-polarity inputs can cancel at the send but retain dry audio.
        return combine ({});
    }
    // Once all rings have been overwritten, compile out the per-tap checks.
    using Full = std::integral_constant<size_t, SIZE_MAX>;
    return combine (validFrames == wetHistory.size()
        ? renderWet (input, blend, phaseTime, Full {})
        : renderWet (input, blend, phaseTime, validFrames));
}

std::array<float, 2> EffectChain::Reverb::renderWet (float input, float blend,
                                                      double phaseTime, auto valid)
{
    const bool silent = input == 0;
    // Record even at zero wet delay so automation can use the preceding audio.
    wetHistory[wetIndex] = input;
    const auto readTap = [&] (float samples) {
        const auto whole = static_cast<size_t> (samples);
        if (whole > valid) return 0.f;
        const auto pos = wetIndex >= whole ? wetIndex - whole : wetIndex + wetHistory.size() - whole;
        const auto prev = pos == 0 ? wetHistory.size() - 1 : pos - 1;
        const float fraction = samples - static_cast<float> (whole);
        if (fraction == 0) return wetHistory[pos];
        return interpolateTap (wetHistory[pos], whole < valid ? wetHistory[prev] : 0.f, fraction);
    };
    const auto delayed = [&] (float offset) {
        const float target = readTap (wetTap.current + offset);
        return blend == 1 ? target : std::lerp (readTap (wetTap.previous + offset), target, blend);
    };
    if (blend != 1 || wetTap.current > 0)
        input = delayed (0);
    const std::array reflections { entranceDiffusers[1].front (valid),
                                   entranceDiffusers[2].front (valid) };
    constexpr float amount = 0.35f;
    const float bodyGain = std::sqrt (1.f - amount * amount);
    std::array<float, 2> pair {};
    for (size_t i = 0; i < pair.size(); ++i)
    {
        pair[i] = delayed (static_cast<float> (samplesPerMs * 1000 * offsets[i]));
    }
    if (++wetIndex == wetHistory.size()) wetIndex = 0;
    for (auto& diffuser : entranceDiffusers)
        input = diffuser.diffuse (input, 0.56f, diffuser.front (valid));
    // Re-anchor to the free-running clock after silence and every 4096 frames.
    if (!sweepRemaining)
    {
        for (size_t i = 0; i < sweepRates.size(); ++i)
        {
            const double angle = 2 * std::numbers::pi * sweepRates[i] * phaseTime + (i ? 2.1 : 0.);
            sweepSin[i] = std::sin (angle);
            sweepCos[i] = std::cos (angle);
        }
        sweepRemaining = 4096;
    }
    --sweepRemaining;
    std::array<float, 2> taps {};
    for (size_t i = 0; i < taps.size(); ++i)
    {
        taps[i] = static_cast<float> (samplesPerMs * ((i ? 29. : 18.) + 1.6 * sweepSin[i]));
        const double next = sweepSin[i] * stepCos[i] + sweepCos[i] * stepSin[i];
        sweepCos[i] = sweepCos[i] * stepCos[i] - sweepSin[i] * stepSin[i];
        sweepSin[i] = next;
    }
    constexpr float directGain = 0.19f, scatterGain = 0.72f, diffuseGain = 0.82f;
    std::array<float, 2> early {}, diffuse {}, sends {}, wet {};
    for (int channel = 0; channel < 2; ++channel)
    {
        const float high = reflectionHighPass[channel].process (reflections[channel], true);
        const float body = reflectionLowPass[channel].process (high, false);
        // Send some of the early reflection into the reverb to carry the
        // guitar's upper mids from the attack into the diffuse tail.
        sends[channel] = input + 1.4f * body;
        const float reflection = (0.78f / reverbSend) * body;
        const float scatterInput = reflection * bodyGain + amount * pair[channel] / reverbSend * 0.30f;
        early[channel] = directGain * reflection + scatterGain * diffusion[channel].scatter (scatterInput, valid);
        // Fill the gap between early reflections and the tail outside the feedback loop.
        diffuse[channel] = diffusion[channel].diffuseReflections (
            (0.24f * input + diffuseGain * body + 0.12f * amount * pair[channel]) / reverbSend, valid);
    }
    const auto reverb = tailNetwork.process (sends, valid);
    for (size_t channel = 0; channel < wet.size(); ++channel)
        wet[channel] = diffusion[channel].spreadTail (reverb[channel], taps, valid);
    if (shimmerAmount.current > 0)
    {
        const auto octave = choir.process (wet, shimmerAmount.current);
        for (int ch = 0; ch < 2; ++ch) diffuse[ch] += .5f * shimmerAmount.current * octave[ch];
    }
    else if (choir.valid) choir.clear();
    const float earlyMid = 0.5f * (early[0] + early[1]);
    const float lateMid = 0.5f * (wet[0] + wet[1]);
    for (size_t channel = 0; channel < wet.size(); ++channel)
        wet[channel] = earlyMid + 0.15f * (early[channel] - earlyMid)
                     + 0.64f * (lateMid + 0.5f * (wet[channel] - lateMid))
                     + diffuse[channel];

    // Keep the stereo width matrix at unity gain for a centered signal.
    constexpr float width = 0.88f;
    std::array spread {
        0.5f * (wet[0] * (1.0f + width) + wet[1] * (1.0f - width)),
        0.5f * (wet[1] * (1.0f + width) + wet[0] * (1.0f - width))
    };
    // Compensate the small level increase from the reflection pair.
    constexpr float trim = 0.995f;
    for (size_t channel = 0; channel < spread.size(); ++channel)
    {
        const float wetSample = trim * reverbLowPass[channel].process (spread[channel], false);
        spread[channel] = presence.process (channel, warmth.process (channel, wetSample));
    }
    // Never pass a failed recursive state on to the other stages. Invalidating
    // the histories also lets the next excitation recover without a host reset.
    if (!std::isfinite (spread[0]) || !std::isfinite (spread[1]))
    {
        clearHistory();
        return {};
    }
    // The wet pre-delay ring is longer than every other history.
    if (validFrames < wetHistory.size()) ++validFrames;
    // One second of silence covers the longest wet pre-delay and gaps between taps.
    const auto quiet = [] (const Stereo& signal) {
        return std::abs (signal[0]) < 1.e-10f && std::abs (signal[1]) < 1.e-10f;
    };
    if (silent && quiet (reverb) && quiet (spread))
    {
        if (++quietFrames >= quietWindow) clearHistory();
    }
    else quietFrames = 0;
    return spread;
}
}
