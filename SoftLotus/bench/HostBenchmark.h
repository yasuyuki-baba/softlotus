#pragma once

#include "BlockTiming.h"

#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace softlotus::bench
{
// Exercise the same native modules and host adapters as the integration tests.
// Only the actual process call belongs inside the wall and thread clocks.
class HostBenchmark
{
public:
    static bool enabled()
    {
        const char* path = std::getenv ("SOFTLOTUS_HOST_BENCHMARK");
        return path && *path;
    }

    explicit HostBenchmark (const char* api) : format (api)
    {
        const std::filesystem::path dir (std::getenv ("SOFTLOTUS_HOST_BENCHMARK"));
        std::filesystem::create_directories (dir);
        csv.exceptions (std::ios::failbit | std::ios::badbit);
        csv.open (dir / (format + ".csv"));
        csv << std::setprecision (9)
            << "case,sample_rate,buffer_size,avg_cpu_percent,peak_cpu_percent,latency_ms,overruns,"
               "wall_p99_percent,wall_p999_percent,thread_avg_percent,thread_p99_percent,"
               "thread_peak_percent,thread_at_wall_peak_percent,thread_overruns,blocks,peak_block,event_blocks,"
               "event_avg_percent,event_peak_percent,event_overruns,audio_hash\n";
    }

    void run (const char* name, auto setup)
    {
        for (int rate : { 48000, 96000 })
            setup (rate, frames, [&] (auto render, int latency) { measure (name, rate, render, latency); });
    }

private:
    static constexpr int frames = 256;
    std::string format;
    std::ofstream csv;

    void measure (const char* name, int rate, auto render, int latency)
    {
        const int warmup = (rate + frames - 1) / frames, blocks = 8 * rate / frames;
        const double percent = 100. * rate / frames;
        std::vector<double> wall, cpu, events;
        wall.reserve (blocks);
        cpu.reserve (blocks);
        events.reserve (blocks);
        std::array<float, frames> left {}, right {}, outL {}, outR {};
        float* input[] { left.data(), right.data() };
        float* output[] { outL.data(), outR.data() };
        uint64_t hash = 14695981039346656037ull;
        bool audible = false;
        for (int block = 0; block < warmup + blocks; ++block)
        {
            for (int i = 0; i < frames; ++i)
            {
                const double t = (block * frames + i) / double (rate);
                left[i] = float (.22 * std::sin (1382.3 * t) + .08 * std::sin (2243.4 * t));
                right[i] = float (.18 * std::sin (1391.7 * t) + .12 * std::sin (2750.1 * t));
            }
            outL.fill (std::numeric_limits<float>::quiet_NaN());
            outR.fill (std::numeric_limits<float>::quiet_NaN());
            bool called = false;
            render (block, input, output, [&] (auto operation, bool switched = false) {
                if (called) throw std::runtime_error ("Multiple process calls per block");
                called = true;
                using Clock = std::chrono::steady_clock;
                const auto c0 = threadSeconds();
                const auto start = Clock::now();
                const auto result = operation();
                const auto end = Clock::now();
                const auto c1 = threadSeconds();
                if (block >= warmup)
                {
                    wall.push_back (std::chrono::duration<double> (end - start).count() * percent);
                    if (c0 >= 0 && c1 >= c0) cpu.push_back ((c1 - c0) * percent);
                    if (switched) events.push_back (wall.back());
                }
                return result;
            });
            if (!called) throw std::runtime_error ("Missing process call");
            for (auto* channel : output)
                for (int i = 0; i < frames; ++i)
                {
                    const float sample = channel[i];
                    if (!std::isfinite (sample)) throw std::runtime_error ("Non-finite host output");
                    audible |= block >= warmup && std::abs (sample) > 1.e-6f;
                    hash = (hash ^ std::bit_cast<uint32_t> (sample)) * 1099511628211ull;
                }
        }
        if (!audible) throw std::runtime_error ("Silent host output");
        const auto peak = std::max_element (wall.begin(), wall.end()) - wall.begin();
        const auto missed = [] (const auto& samples) {
            return std::count_if (samples.begin(), samples.end(), [] (double x) { return x > 100.; });
        };
        const auto thread = summarizeThread (wall, cpu);
        const auto elapsed = summarize (wall), changes = summarize (events);
        const auto key = format + "_" + name + "_" + std::to_string (rate) + "_" + std::to_string (frames);
        csv << key << ',' << rate << ',' << frames << ',' << elapsed.average << ',' << elapsed.peak
            << ',' << 1000. * latency / rate << ',' << missed (wall) << ',' << elapsed.p99 << ',' << elapsed.p999 << ',';
        if (thread)
            csv << thread->cpu.average << ',' << thread->cpu.p99 << ',' << thread->cpu.peak
                << ',' << thread->cpuAtWallPeak << ',' << thread->overruns;
        else
            csv << ",,,,";
        csv << ',' << blocks << ',' << peak << ',' << events.size() << ',' << changes.average
            << ',' << changes.peak << ',' << missed (events) << ',' << std::hex << hash << std::dec << '\n';
        csv.flush();
        std::cout << key << "  P99 " << elapsed.p99 << "%  overruns " << missed (wall) << '/' << blocks << '\n';
    }
};
}
