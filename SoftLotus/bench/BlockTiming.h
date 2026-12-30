#pragma once

#include <algorithm>
#include <cmath>
#include <ctime>
#include <numeric>
#include <optional>
#include <string>
#include <vector>

namespace softlotus::bench
{
// A process clock would also count work on unrelated threads.
inline double threadSeconds()
{
#if defined(CLOCK_THREAD_CPUTIME_ID)
    timespec t {};
    if (clock_gettime (CLOCK_THREAD_CPUTIME_ID, &t) == 0)
        return t.tv_sec + t.tv_nsec * 1.e-9;
#endif
    return -1;
}

struct Distribution
{
    double average, p99, p999, peak;
};

struct CpuLimits
{
    double average, p99;

    // P99.9 and the maximum are retained for investigating isolated spikes.
    std::string failures (const Distribution& wall) const
    {
        std::string reason;
        if (wall.average > average) reason = "cpu_avg";
        if (wall.p99 > p99) reason += reason.empty() ? "cpu_p99" : ",cpu_p99";
        return reason;
    }
};

// Nearest rank, including the maximum for short runs.
inline Distribution summarize (std::vector<double>& samples)
{
    if (samples.empty()) return {};
    std::sort (samples.begin(), samples.end());
    const auto rank = [&] (double q) { return samples[static_cast<size_t> (std::ceil (q * samples.size())) - 1]; };
    return { std::accumulate (samples.begin(), samples.end(), 0.) / samples.size(), rank (.99), rank (.999), samples.back() };
}

struct ThreadTiming
{
    Distribution cpu;
    double cpuAtWallPeak;
    int overruns;
};

// Pair the slowest block with its own CPU time before sorting either series.
// A failed clock read invalidates the pairing for this case.
inline std::optional<ThreadTiming> summarizeThread (const std::vector<double>& wall, std::vector<double>& cpu)
{
    if (wall.empty() || cpu.size() != wall.size()) return {};
    const auto worst = std::max_element (wall.begin(), wall.end()) - wall.begin();
    const double paired = cpu[worst];
    const auto missed = std::count_if (cpu.begin(), cpu.end(), [] (double x) { return x > 100; });
    return ThreadTiming { summarize (cpu), paired, static_cast<int> (missed) };
}
}
