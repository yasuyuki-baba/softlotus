#pragma once

#include "UserPresets.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>

namespace softlotus
{
// VST3 can deliver the same change to the controller and processor in either
// order. Only match explicit points, once each. A factory value or an
// interpolated sample never implies a pending controller notification.
class VST3Notifications
{
public:
    // Keep the host's special bypass ID out of the plug-in parameter array.
    static constexpr int bypassLane = std::tuple_size_v<SoundValues>;

private:
    // Keep the existing window for unconfirmed program selections. Exact
    // control callbacks can establish a longer backlog, up to a full bank
    // of windows, without blocking a new selection after dropped callbacks.
    static constexpr unsigned perSlot = 4;
    static constexpr unsigned capacity = perSlot * factoryPresets.size();
    static constexpr auto controlCount = bypassLane + 1;
    static_assert (controlCount <= 64 && std::atomic<double>::is_always_lock_free);

    struct PendingPoints
    {
        std::array<std::atomic<double>, capacity> pending;
        std::atomic<uint64_t> posted { 0 };

        void clear() noexcept { posted.store (0, std::memory_order_relaxed); }
        void post (double value) noexcept
        {
            const auto next = posted.load (std::memory_order_relaxed);
            pending[next % capacity].store (value, std::memory_order_relaxed);
            posted.store (next + 1, std::memory_order_release);
        }
        // Return the distance from the newest post (1), or zero on a miss.
        unsigned consume (double value) noexcept
        {
            // The common audio path has no previews. Check one counter
            // instead of scanning every possible control notification.
            const auto end = posted.load (std::memory_order_acquire);
            for (auto i = end - std::min<uint64_t> (capacity, end); i < end; ++i)
            {
                auto& point = pending[i % capacity];
                double target = point.load (std::memory_order_relaxed);
                if (target >= 0. && sameValue (target, value)
                    && point.compare_exchange_strong (target, -1., std::memory_order_relaxed))
                    return static_cast<unsigned> (end - i);
            }
            return 0;
        }
    };

    // Keep only explicit targets. The audio thread gathers these locally
    // until publication, so a concurrent restore can still reject the block.
    struct Points
    {
        std::array<double, capacity> targets;
        std::array<int8_t, capacity> slots;
        unsigned count = 0;

        void add (double value, int slot) noexcept
        {
            targets[count % capacity] = value;
            slots[count++ % capacity] = static_cast<int8_t> (slot);
        }

        void visit (auto callback, unsigned limit = capacity) const noexcept
        {
            for (unsigned i = count - std::min (count, limit); i < count; ++i)
                callback (targets[i % capacity], slots[i % capacity]);
        }
    };

    // Positive means processor first, negative means controller first.
    std::array<std::atomic<int>, factoryPresets.size()> balances {};
    std::array<std::atomic<int>, factoryPresets.size()> deferred {};
    struct Control
    {
        PendingPoints previews; // Controller to processor
        std::array<PendingPoints, factoryPresets.size()> processed; // Processor to controller
        Points preceding; // Audio thread only, eligible if the next block recalls a program
    };
    std::array<Control, controlCount> edits;
    std::array<Points, controlCount> scratch; // Audio thread only, off the callback stack
    std::atomic<uint64_t> precedingLanes { 0 };
    std::atomic<int> slotWithoutPoints { -1 };

public:
    // A host may pass the controller copy through float storage. Compare
    // normalized values at that precision without rounding the audio targets.
    static bool sameValue (double a, double b) noexcept
    {
        return std::abs (a - b) < 1e-9 || static_cast<float> (a) == static_cast<float> (b);
    }

    // A buffer with no controls separates unrelated automation. Outstanding
    // acknowledgements survive until delivered or superseded by an edit.
    void endBlockSequence() noexcept
    {
        precedingLanes.store (0, std::memory_order_relaxed);
        slotWithoutPoints.store (-1, std::memory_order_relaxed);
    }

    void clear() noexcept
    {
        endBlockSequence();
        for (auto& balance : balances) balance.store (0);
        for (auto& count : deferred) count.store (0);
        for (auto& edit : edits)
        {
            edit.previews.clear();
            for (auto& slot : edit.processed) slot.clear();
        }
    }

    enum class Action { acknowledge, preview, apply };

    Action controllerProgram (int slot, bool running) noexcept
    {
        auto& balance = balances[slot];
        // Bound both directions when a host sends changes to only one side.
        if (balance.load() > (running ? -int (capacity) : 0) && balance.fetch_sub (1) > 0)
            return Action::acknowledge;
        return running ? Action::preview : Action::apply;
    }

    Action controllerPoint (int id, double value, bool running) noexcept
    {
        auto& processed = edits[id].processed;
        for (size_t i = 0; i < processed.size(); ++i)
        {
            const auto depth = processed[i].consume (value);
            if (!depth) continue;
            // A matching older point confirms that this host is delivering
            // the backlog. Count it just once across all control lanes. If
            // the recent window was already drained, a stopped edit wins.
            if (depth > perSlot && deferred[i].load())
            {
                if (balances[i].load() <= 0) continue;
                balances[i] += std::min (deferred[i].exchange (0), int (depth - perSlot));
            }
            return Action::acknowledge;
        }
        if (!running) return Action::apply;
        edits[id].previews.post (value);
        return Action::preview;
    }

    struct Block
    {
        int first = -1, last = -1;
        bool hasOverride = false;
        std::array<int, factoryPresets.size()> counts {};
        uint64_t lanes = 0;
        std::array<Points, controlCount>& points;

        explicit Block (VST3Notifications& owner) noexcept : points (owner.scratch) {}

        void recall (int slot) noexcept
        {
            if (first < 0) first = slot;
            last = slot;
            hasOverride = false;
            ++counts[slot];
        }

        void recordPoint (int id, double value) noexcept
        {
            // Bypass is independent of the sound recalled by a program. A
            // following block can still supply its first parameter override.
            if (id != bypassLane) hasOverride = true;
            const auto bit = uint64_t { 1 } << id;
            if (!(lanes & bit)) points[id].count = 0;
            lanes |= bit;
            points[id].add (value, last);
        }
    };

    void publish (const Block& block) noexcept
    {
        const int previous = slotWithoutPoints.load();
        const bool program = block.last >= 0;
        const bool associated = program || (previous >= 0 && balances[previous].load() > 0);
        const auto before = program ? precedingLanes.load() : 0;
        // A controller may preview a later program ahead of an earlier
        // processor block. Match slots independently, even across callbacks.
        bool unpreviewed = program;
        if (program)
        {
            for (size_t i = 0; i < balances.size(); ++i)
            {
                if (!block.counts[i]) continue;
                const int balance = balances[i].load();
                if (balance < 0) unpreviewed = false;
                const bool extended = balance > int (perSlot);
                const int room = int (extended ? capacity : perSlot) - balance;
                const int accepted = std::clamp (room, 0, block.counts[i]);
                if (!extended && accepted < block.counts[i])
                {
                    // Only the controller can remove deferred recalls.
                    // Add the new ones without restoring a consumed count.
                    const int free = int (capacity - perSlot) - deferred[i].load();
                    deferred[i] += std::min (block.counts[i] - accepted, free);
                }
                balances[i] += accepted;
            }
        }

        // A host can put the slot before or after its control points, even
        // in a separate processor call. Remember ordinary automation for
        // one adjacent block only. On its own it cannot mask a stopped edit.
        auto lanes = block.lanes | before;
        while (lanes)
        {
            const auto id = std::countr_zero (lanes);
            auto& edit = edits[id];
            const auto match = [&] (double value, int slot) {
                if (edit.previews.consume (value))
                {
                    // A controller reselection can cancel an edit to the
                    // previous factory sound. If a new, unpreviewed slot
                    // uses that value, it still needs its own callback.
                    int repeat = -1;
                    if (!unpreviewed || previous < 0 || block.counts[previous]
                        || !balances[previous].compare_exchange_strong (repeat, 0)) return;
                }
                if (!associated) edit.preceding.add (value, -1);
                else
                {
                    // Points before the first recall, including those in
                    // the preceding block, belong to that first program.
                    if (slot < 0) slot = program ? block.first : previous;
                    edit.processed[slot].post (value);
                }
            };
            if (before & (uint64_t { 1 } << id)) edit.preceding.visit (match);
            if (!associated) edit.preceding.count = 0;
            block.points[id].visit (match, program ? capacity : perSlot);
            lanes &= lanes - 1;
        }
        precedingLanes.store (associated ? 0 : block.lanes, std::memory_order_relaxed);
        slotWithoutPoints.store (block.hasOverride ? -1 : block.last, std::memory_order_relaxed);
    }
};
}
