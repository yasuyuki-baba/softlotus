#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <optional>

namespace softlotus::visualization
{
// Hold the loudest input and output blocks between paints. Store both levels
// and the view generation in one lock-free word so a tab switch also invalidates
// an in-place block whose output has not been rendered yet.
class AudioVisualLevels
{
    struct Window
    {
        uint32_t generation;
        uint16_t input, output;
    };
    static_assert (std::atomic<Window>::is_always_lock_free);
    std::atomic<Window> pending { Window {} };
    uint32_t view = 0; // Display thread only. Odd generations are visible.

    // Reserve zero for "no audio block". Level 1 encodes a silent block.
    static uint16_t encode (float level) { return 1 + static_cast<uint16_t> (level * 65534.f + .5f); }
    static float decode (uint16_t level) { return (level - 1) / 65534.f; }

public:
    struct Frame { float input, output; };
    struct Capture { Window prior; float input; };

    void setVisible (bool visible)
    {
        if (bool (view & 1) == visible) return;
        pending.store ({ ++view, 0, 0 }, std::memory_order_relaxed);
    }

    std::optional<Frame> takeFrame()
    {
        const auto frame = pending.exchange ({ view, 0, 0 }, std::memory_order_relaxed);
        if (!frame.input) return {};
        return Frame { decode (frame.input), decode (frame.output) };
    }

    void reset()
    {
        auto prior = pending.load (std::memory_order_relaxed);
        if (prior.generation & 1)
            pending.compare_exchange_strong (prior, { prior.generation, 1, 1 }, std::memory_order_relaxed);
    }

    // Measure before in-place processing. Skip all scans while Basic is hidden.
    template<class Sample>
    std::optional<Capture> captureInput (Sample** channels, int count, int frames)
    {
        const auto prior = pending.load (std::memory_order_relaxed);
        if (!(prior.generation & 1)) return {};
        return Capture { prior, rms (channels, count, frames) };
    }

    template<class Sample>
    void captureOutput (std::optional<Capture> capture, Sample** channels, int count, int frames)
    {
        if (!capture) return;
        auto prior = capture->prior;
        const Window block { prior.generation, encode (capture->input), encode (rms (channels, count, frames)) };
        const Window peaks { prior.generation, std::max (prior.input, block.input),
                             std::max (prior.output, block.output) };
        // If the display consumed the previous peaks during rendering, publish
        // this block alone. Never retry across a view change or wait for the UI.
        if (!pending.compare_exchange_strong (prior, peaks, std::memory_order_relaxed)
            && prior.generation == block.generation)
            pending.compare_exchange_strong (prior, block, std::memory_order_relaxed);
    }

    template<class Sample>
    static float rms (Sample** channels, int count, int frames)
    {
        double power = 0;
        if (count <= 0 || frames <= 0) return 0;
        for (int c = 0; c < count; ++c)
            for (int i = 0; i < frames; ++i)
            {
                const double v = channels[c][i];
                if (std::isfinite (v)) power += v * v;
            }
        return static_cast<float> (std::min (1., 4 * std::sqrt (power / (static_cast<double> (count) * frames))));
    }
};
}
