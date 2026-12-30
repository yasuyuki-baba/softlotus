#include "../EffectChain.h"

namespace softlotus
{
void EffectChain::StereoDelay::clearHistory()
{
    validFrames = 0;
    reverbFrames = {};
    wetFilterFrames = {};
    previousReturn = returnBass = {};
}

void EffectChain::StereoDelay::reset (double rate, float feedback, float pan)
{
    configured = false;
    clearHistory();
    constexpr double bassRate = 2.0 * std::numbers::pi * 125.0;
    returnBassCoefficient = static_cast<float> (-std::expm1 (-bassRate / rate));
    // Include both FIR taps, then 196 time constants of the shelf. Even
    // max_float * exp(-196) falls below the smallest subnormal float.
    filterMemory = 2 + static_cast<int> (std::ceil (196.0 * rate / bassRate));
    // validFrames gates every read. A host reset at the current rate needs
    // neither allocation nor clearing 12 seconds of audio per channel.
    const auto size = std::max (1L, std::lround (rate * effects::maxDelaySeconds)) + 1;
    for (auto& line : echoes)
    {
        line.buffer.resize (size);
        line.position = 0;
    }
    writeGain.reset (1, static_cast<int> (0.005 * rate));
    balance.reset (0.02f * pan, static_cast<int> (0.03 * rate));
    feedbackRamp.reset (0.01f * feedback, static_cast<int> (0.03 * rate));
}

void EffectChain::StereoDelay::restartRecording()
{
    // A tap is readable again only after its entire delay has been recorded.
    clearHistory();
    writeGain.reset (0, writeGain.length);
    writeGain.setTarget (1);
}

void EffectChain::StereoDelay::configure (double rate, const effects::FXParameters& fx)
{
    balance.setTarget (0.02f * fx[effects::delayPan]);
    const int length = static_cast<int> (0.03 * rate);
    const bool enabled = fx[effects::delayOn] >= .5f;
    // A long tap can first become audible after the bypass fade has finished.
    // Soften the start of the new recording, leaving initial attacks intact.
    if (configured && enabled && active.current == 0 && active.target == 0)
        restartRecording();
    active.configure (enabled, length, !configured);
    mixAmount.configure (0.01f * fx[effects::delayMix], length, !configured);
    outputLevel.configure (effects::decibels (fx[effects::delayLevel]), length, !configured);
    retime (rate, fx);
    configured = true;
}

void EffectChain::StereoDelay::retime (double rate, const effects::FXParameters& fx)
{
    std::array<size_t, 2> tapSamples {};
    const auto times = effects::delayTimes (fx, tempo);
    const auto maxTap = std::max (size_t (2), echoes[0].buffer.size()) - 1;
    for (size_t channel = 0; channel < echoes.size(); ++channel)
    {
        const auto time = times[channel];
        tapSamples[channel] = std::clamp (static_cast<size_t> (std::lround (0.001 * rate * time)),
                                          size_t (1), maxTap);
    }
    // The first transport block can supply tempo after reset. With no history
    // there is nothing to fade from, even for subdivisions shorter than 30 ms.
    if (!configured || !validFrames) taps.reset (tapSamples, static_cast<int> (0.03 * rate));
    else taps.request (tapSamples);
}

void EffectChain::StereoDelay::setFeedback (float feedback)
{
    feedbackRamp.setTarget (0.01f * feedback);
}

EffectChain::Stereo EffectChain::StereoDelay::process (const Stereo& input, bool wetOnly, bool reverbInput)
{
    const auto drive = std::clamp (feedbackRamp.next(), 0.0f, maxDelayFeedback);
    const float pan = balance.next();
    const float amount = active.next(), mix = mixAmount.next(), outputGain = outputLevel.next();
    const float blend = taps.next();
    if (amount == 0)
    {
        // Invalidate both histories in constant time. Never read a tap until
        // it has been overwritten since the last complete bypass.
        clearHistory();
        return wetOnly ? std::array<float, 2> {} : input;
    }

    // Cross-feed the two echo taps, then diffuse the repeats into the reverb.
    std::array<float, 2> repeats {};
    for (int channel = 0; channel < 2; ++channel)
    {
        const auto& line = echoes[channel];
        // The tap is within the ring, so the read position wraps at most once.
        const auto read = [&] (size_t delay) {
            if (delay > validFrames) return 0.f;
            auto position = line.position + line.buffer.size() - delay;
            if (position >= line.buffer.size()) position -= line.buffer.size();
            const auto sample = line.buffer[position];
            // The newest writes since the last wet sample are independent.
            // Check each crossfade head, even at zero feedback: its return
            // filter can still be audible when the feedback ramp resumes.
            if (delay > line.buffer.size() - reverbFrames[channel] && sample != 0)
                wetFilterFrames[1 - channel] = filterMemory;
            return sample;
        };
        repeats[channel] = read (taps.current[channel]);
        if (blend != 1)
            repeats[channel] = std::lerp (read (taps.previous[channel]), repeats[channel], blend);
    }
    const float send = writeGain.next();
    std::array<float, 2> excitation {};
    const auto size = echoes[0].buffer.size();
    for (int channel = 0; channel < 2; ++channel)
    {
        const auto delayed = input[channel];
        // Darken successive returns while leaving the first echo intact.
        const float current = repeats[1 - channel];
        const float filtered = (3890.0f * current + 205.0f * previousReturn[channel]) / 4095.0f;
        previousReturn[channel] = current;
        // A shallow low shelf keeps bass from building up over repeated passes.
        auto& low = returnBass[channel];
        low = flushTiny (low + returnBassCoefficient * (filtered - low));
        const auto feedback = filtered - 0.09f * low;
        const float returned = drive * std::tanh (feedback);
        echoes[channel].push (send * delayed + returned);
        // Keep older wet writes protected for a possible tempo change, but
        // only a wet cross-feed can extend that protection to a new repeat.
        auto& memory = wetFilterFrames[channel];
        auto& wet = reverbFrames[channel];
        if (reverbInput || (memory && returned != 0))
            wet = size;
        else if (wet)
            --wet;
        if (memory)
            memory = current == 0 && low == 0 ? 0 : memory - 1;
        // Pan only the audible return. Leave the feedback loop unchanged.
        const float level = 1.f - std::max (0.f, channel == 0 ? pan : -pan);
        const float echo = mix * (repeats[channel] * level);
        excitation[channel] = wetOnly ? echo : (1.0f - mix) * delayed + echo;
        excitation[channel] *= outputGain;
        if (amount != 1)
            excitation[channel] = std::lerp (wetOnly ? 0.f : delayed, excitation[channel], amount);
    }
    if (validFrames < size) ++validFrames;
    // A maximum-length tap may have just reached the last wet sample.
    // Do not leave it in a dormant filter after its source ring is clean.
    for (int channel = 0; channel < 2; ++channel)
        if (!reverbFrames[1 - channel] && wetFilterFrames[channel])
        {
            wetFilterFrames[channel] = 0;
            previousReturn[channel] = returnBass[channel] = 0;
        }
    return excitation;
}
}
