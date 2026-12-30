#include "../ParameterBatch.h"
#include "../visualization/AudioVisualLevels.h"

#include <array>
#include <atomic>
#include <barrier>
#include <iostream>
#include <thread>

namespace
{
constexpr int rounds = 1024;

bool parameterExchange()
{
    using namespace softlotus;
    constexpr int count = parameterCount + static_cast<int> (effects::fxParameterCount);
    constexpr int last = count - 1;
    std::array<std::atomic<double>, count> host {};
    const auto setPair = [&] (double value) noexcept {
        host[decay].store (value);
        host[preDelay].store (value);
    };
    ParameterBatch batch;
    std::barrier phase (2);
    bool coherent = true;
    std::thread audio ([&] {
        ParameterSnapshot current;
        for (int i = 0; i < rounds; ++i)
        {
            auto stamp = batch.beginAutomation();
            phase.arrive_and_wait();
            batch.read (current, [&] (int id) { return host[id].load(); });
            if (current.core[decay] != current.core[preDelay]) coherent = false;
            batch.publishAudio (stamp, [&] () noexcept {
                setPair (1);
                if (!(batch.manualEdits() & (uint64_t { 1 } << last))) host[last].store (1);
            });
            phase.arrive_and_wait();
        }
    });

    bool saved = true;
    for (int i = 0; i < rounds; ++i)
    {
        // This edit always starts after the automation callback began.
        // It must win whether it lands before or after publication.
        phase.arrive_and_wait();
        const bool grouped = i % 2 == 0;
        if (grouped)
        {
            ParameterBatch::Edit edit (batch);
            setPair (2);
            host[last].store (2);
        }
        else
            batch.editOne (last, [&] { host[last].store (3); });
        double a = 0, b = 0;
        batch.captureSession ([&] { a = host[decay].load(); b = host[preDelay].load(); });
        phase.arrive_and_wait();
        if (a != b || host[decay].load() != (grouped ? 2 : 1) || host[last].load() != (grouped ? 2 : 3))
            saved = false;
    }
    audio.join();
    return coherent && saved;
}

bool visualExchange()
{
    softlotus::visualization::AudioVisualLevels levels;
    levels.setVisible (true);
    std::barrier phase (2);
    std::thread audio ([&] {
        float hit = .25f;
        float* channels[] { &hit };
        for (int i = 0; i < rounds; ++i)
        {
            levels.reset();
            const auto capture = levels.captureInput (channels, 1, 1);
            phase.arrive_and_wait();
            levels.captureOutput (capture, channels, 1, 1);
            phase.arrive_and_wait();
            phase.arrive_and_wait(); // Let the display drain before the next reset.
        }
    });

    bool valid = true;
    for (int i = 0; i < rounds; ++i)
    {
        phase.arrive_and_wait();
        if (i % 2 == 0)
        {
            // A tab change must discard a hit on either side of the switch.
            levels.setVisible (false);
            levels.setVisible (true);
            phase.arrive_and_wait();
            if (levels.takeFrame()) valid = false;
        }
        else
        {
            // A paint races publication. The hit must appear exactly once.
            const auto first = levels.takeFrame();
            phase.arrive_and_wait();
            const auto second = levels.takeFrame();
            if (!first || first->input != first->output || (second && second->input != second->output)
                || first->input + (second ? second->input : 0.f) != 1.f)
                valid = false;
        }
        phase.arrive_and_wait();
    }
    audio.join();
    return valid;
}
}

int main()
{
    const bool parameters = parameterExchange(), visual = visualExchange();
    if (!parameters) std::cerr << "Concurrent editing exposed a partial sound or lost an edit\n";
    if (!visual) std::cerr << "Concurrent painting lost, duplicated or replayed a visual frame\n";
    return parameters && visual ? 0 : 1;
}
