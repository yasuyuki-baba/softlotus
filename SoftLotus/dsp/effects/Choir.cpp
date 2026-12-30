#include "../EffectChain.h"

namespace softlotus
{
void EffectChain::Reverb::Choir::Formant::reset (double rate, Frame centers, double q, double db, float sweep)
{
    for (size_t i = 0; i < centers.size(); ++i)
    {
        Bell peak;
        peak.reset (rate, centers[i], q, db);
        gain[i] = peak.b0 - 1.f;
        center[i] = peak.b1;
        pole[i] = peak.a2;
        // Vary the pole angle while keeping the radius fixed and |a1| below 1 + a2.
        range[i] = sweep * (1.f + peak.a2 - std::abs (peak.b1));
    }
}

void EffectChain::Reverb::Choir::Formant::process (Frame& input, const Frame& motion)
{
    // A peaking filter minus its direct path has numerator [gain, 0, -gain].
    const auto filter = [] (auto x, auto g, auto a1, auto a2, auto& first, auto& second) {
        const auto drive = g * x;
        const auto band = drive + first;
        first = second - a1 * band;
        second = 0.f - drive - a2 * band;
        return x + band;
    };
#if SOFTLOTUS_HAS_SIMD4
    const auto a1 = simd::load (center.data()) + simd::load (range.data()) * simd::load (motion.data());
    auto first = simd::load (s1.data()), second = simd::load (s2.data());
    simd::store (input.data(), filter (simd::load (input.data()), simd::load (gain.data()), a1,
                                      simd::load (pole.data()), first, second));
    simd::store (s1.data(), first);
    simd::store (s2.data(), second);
#else
    for (int i = 0; i < 4; ++i)
        input[i] = filter (input[i], gain[i], center[i] + range[i] * motion[i], pole[i], s1[i], s2[i]);
#endif
    if constexpr (!ScopedNoDenormals::hardwareFlush)
        for (auto* state : { &s1, &s2 })
            for (auto& sample : *state) sample = flushTiny (sample);
}

void EffectChain::Reverb::Choir::reset (double rate)
{
    const auto samples = [rate] (int length) {
        return static_cast<size_t> (std::max (1L, std::lround (length * rate / 48000.)));
    };
    // Stagger entries on both sides, leaving room for the interpolated read.
    constexpr int delays[] { 4128, 4440, 5880, 5520 };
    constexpr double speeds[] { .137, .181, .223, .157 };
    driftSamples = static_cast<float> (.0007 * rate);
    history.resize (samples (13000) + 2);
    for (size_t i = 0; i < voices.size(); ++i)
    {
        auto& voice = voices[i];
        voice.delay = samples (delays[i]);
        voice.step = 2 * speeds[i] / rate;
        // Complementary Hann windows, with slightly different periods per channel.
        const size_t half = samples ((i < 2 ? 2406 : 3144) + 89 * int (i % 2));
        voice.window.resize (2 * half);
        for (size_t j = 0; j < half; ++j)
        {
            voice.window[j] = float (.5 - .5 * std::cos (std::numbers::pi * j / half));
            voice.window[j + half] = 1.f - voice.window[j];
        }
    }
    // Independent all-pass cascades decorrelate the four octave voices.
    constexpr int lengths[] { 353, 509, 743, 983, 1237, 1559, 1951, 2381 };
    for (size_t i = 0; i < stages.size(); ++i)
    {
        auto& stage = stages[i];
        for (int lane = 0; lane < 4; ++lane)
            stage.length[lane] = samples (lengths[i] + lane * (37 + 6 * int (i)));
        stage.ring.resize (stage.length.back());
    }
    for (int ch = 0; ch < 2; ++ch)
    {
        antiAlias[ch].configure (rate, 3200);
        high[ch].configure (rate, 600);
        low[ch].configure (rate, 2220);
    }
    softG = low[0].g;
    Filter bright;
    bright.configure (rate, 5400);
    brightG = bright.g;
    vowel.reset (rate, { 720, 810, 925, 875 }, 4.0, 9., .14f);
    air.reset (rate, { 1220, 1460, 1770, 1590 }, 4.5, 8.5, -.18f);
    clear();
}

void EffectChain::Reverb::Choir::clear()
{
    valid = write = 0;
    for (size_t i = 0; i < voices.size(); ++i)
    {
        voices[i].phase = 0;
        voices[i].cycle = .5 * i - 1.;
    }
    for (auto& stage : stages) stage.position = 0;
    for (auto* filters : { &low, &high, &antiAlias })
        for (auto& filter : *filters) filter.state1 = filter.state2 = 0;
    vowel.s1 = vowel.s2 = air.s1 = air.s2 = {};
}

std::array<float, 2> EffectChain::Reverb::Choir::process (Stereo input, float amount)
{
    for (int ch = 0; ch < 2; ++ch)
        history[write][ch] = antiAlias[ch].process (input[ch], false);
    struct Taps { Frame current {}, previous {}; };
    Taps first, second;
    Frame frame {}, motion {}, fractions {}, weights {};
    for (size_t i = 0; i < voices.size(); ++i)
    {
        auto& voice = voices[i];
        const size_t period = voice.window.size();
        // A smooth bipolar parabola offsets both overlapping octave reads equally.
        const float t = static_cast<float> (voice.cycle);
        motion[i] = 4 * t * (1 - std::abs (t));
        voice.cycle += voice.step;
        if (voice.cycle >= 1.) voice.cycle -= 2.;
        const float drift = driftSamples * (1 + motion[i]);
        const size_t whole = static_cast<size_t> (drift);
        fractions[i] = drift - whole;
        const auto read = [&] (size_t phase, Taps& taps) {
            const size_t age = voice.delay + period - phase + whole;
            if (age > valid) return;
            const size_t pos = (write < age ? write + history.size() : write) - age;
            const size_t prior = pos ? pos - 1 : history.size() - 1;
            const int ch = i == 0 || i == 3 ? 0 : 1;
            taps.current[i] = history[pos][ch];
            if (age < valid) taps.previous[i] = history[prior][ch];
        };
        const size_t p = voice.phase;
        const size_t other = p < period / 2 ? p + period / 2 : p - period / 2;
        read (other, first);
        read (p, second);
        weights[i] = voice.window[p];
        if (++voice.phase == period) voice.phase = 0;
    }
    // Both octave heads use the same fractional delay for each voice.
#if SOFTLOTUS_HAS_SIMD4
    const auto interpolate = [&] (const Taps& taps) {
        return simd::interpolate (simd::load (taps.current.data()), simd::load (taps.previous.data()),
                                  simd::load (fractions.data()));
    };
    simd::store (frame.data(), simd::interpolate (interpolate (first), interpolate (second), simd::load (weights.data())));
#else
    for (size_t i = 0; i < voices.size(); ++i)
    {
        const auto interpolate = [&] (const Taps& taps) {
            return std::lerp (taps.current[i], taps.previous[i], fractions[i]);
        };
        frame[i] = std::lerp (interpolate (first), interpolate (second), weights[i]);
    }
#endif
    if (++write == history.size()) write = 0;
    // Slightly different diffusion envelopes for each singer.
    constexpr Frame gains { .65f, .69f, .71f, .67f };
#if SOFTLOTUS_HAS_SIMD4
    const auto gain = simd::load (gains.data());
#endif
    for (auto& stage : stages)
    {
        Frame delayed {};
        for (int lane = 0; lane < 4; ++lane)
        {
            const auto age = stage.length[lane];
            size_t index = stage.position;
            if (index < age) index += stage.ring.size();
            if (valid >= age) delayed[lane] = stage.ring[index - age][lane];
        }
        auto& slot = stage.ring[stage.position];
#if SOFTLOTUS_HAS_SIMD4
        const auto x = simd::load (frame.data());
        const auto y = simd::load (delayed.data()) - x * gain;
        simd::store (slot.data(), x + y * gain);
        simd::store (frame.data(), y);
#else
        for (int lane = 0; lane < 4; ++lane)
        {
            const float gain = gains[lane];
            const float y = delayed[lane] - frame[lane] * gain;
            slot[lane] = frame[lane] + gain * y;
            frame[lane] = y;
        }
#endif
        // Keep all four delay lines free of subnormals on software-flush targets.
        if constexpr (!ScopedNoDenormals::hardwareFlush)
            for (auto& sample : slot) sample = flushTiny (sample);
        if (++stage.position == stage.ring.size()) stage.position = 0;
    }
    if (valid < history.size()) ++valid;
    vowel.process (frame, motion);
    air.process (frame, motion);
    // Keep the low-pass fixed through halfway. Interpolate the prewarped
    // cutoff using the smoothed knob, retaining both integrators during sweeps.
    const float open = std::max (0.f, 2.f * amount - 1.f);
    const float g = std::lerp (softG, brightG, open * open);
    if (g != low[0].g)
        for (auto& filter : low) filter.setPrewarpedCutoff (g);
    Stereo result {};
    for (int ch = 0; ch < 2; ++ch)
    {
        const float band = low[ch].process (high[ch].process (frame[ch] + frame[ch + 2], true), false);
        result[ch] = .94f * band;
    }
    return result;
}
}
