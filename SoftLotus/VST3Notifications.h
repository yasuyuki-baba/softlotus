#pragma once

#include "UserPresets.h"
#include <atomic>
#include <bit>
#include <cstdint>

namespace softlotus
{
// VST3 can deliver the same change to the controller and processor in either
// order. Only match explicit points, once each. A factory value or an
// interpolated sample never implies a pending controller notification.
class VST3Notifications
{
    static constexpr unsigned capacity = 4;
    static constexpr auto controlCount = std::tuple_size_v<SoundValues>;
    static_assert (controlCount <= 64 && std::atomic<double>::is_always_lock_free);

    struct PendingPoints
    {
        std::array<std::atomic<double>, capacity> pending { -1., -1., -1., -1. };
        unsigned next = 0; // Only the producer advances this index.

        void clear() noexcept
        {
            for (auto& point : pending) point.store (-1., std::memory_order_relaxed);
        }
        void post (double value) noexcept
        {
            pending[next++ % capacity].store (value, std::memory_order_relaxed);
        }
        bool consume (double value) noexcept
        {
            for (auto& point : pending)
            {
                double target = point.load (std::memory_order_relaxed);
                if (target >= 0. && sameValue (target, value)
                    && point.compare_exchange_strong (target, -1., std::memory_order_relaxed))
                    return true;
            }
            return false;
        }
    };

    // Keep only explicit targets. The audio thread gathers these locally
    // until publication, so a concurrent restore can still reject the block.
    struct Points
    {
        std::array<double, capacity> targets;
        unsigned count = 0;

        void add (double value) noexcept { targets[count++ % capacity] = value; }

        void visit (auto callback) const noexcept
        {
            for (unsigned i = count - std::min (count, capacity); i < count; ++i)
                callback (targets[i % capacity]);
        }
    };

    // Positive means processor first, negative means controller first.
    std::array<std::atomic<int>, factoryPresets.size()> balances {};
    struct Control
    {
        PendingPoints previews; // Controller to processor
        PendingPoints processed; // Processor to controller
        Points preceding; // Audio thread only, eligible if the next block recalls a program
    };
    std::array<Control, controlCount> edits;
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
        for (auto& edit : edits)
        {
            edit.previews.clear();
            edit.processed.clear();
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
        if (edits[id].processed.consume (value)) return Action::acknowledge;
        if (!running) return Action::apply;
        edits[id].previews.post (value);
        return Action::preview;
    }

    struct Block
    {
        int last = -1;
        bool hasOverride = false;
        std::array<int, factoryPresets.size()> counts {};
        uint64_t lanes = 0;
        std::array<Points, controlCount> points;

        void recall (int slot) noexcept
        {
            last = slot;
            hasOverride = false;
            ++counts[slot];
        }

        void recordPoint (int id, double value) noexcept
        {
            hasOverride = true;
            lanes |= uint64_t { 1 } << id;
            points[id].add (value);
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
                balances[i] += std::min (block.counts[i], int (capacity) - balance);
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
            const auto match = [&] (double value) {
                if (edit.previews.consume (value))
                {
                    // A controller reselection can cancel an edit to the
                    // previous factory sound. If a new, unpreviewed slot
                    // uses that value, it still needs its own callback.
                    int repeat = -1;
                    if (!unpreviewed || previous < 0 || block.counts[previous]
                        || !balances[previous].compare_exchange_strong (repeat, 0)) return;
                }
                if (associated) edit.processed.post (value);
                else edit.preceding.add (value);
            };
            if (before & (uint64_t { 1 } << id)) edit.preceding.visit (match);
            if (!associated) edit.preceding.count = 0;
            block.points[id].visit (match);
            lanes &= lanes - 1;
        }
        precedingLanes.store (associated ? 0 : block.lanes, std::memory_order_relaxed);
        slotWithoutPoints.store (block.hasOverride ? -1 : block.last, std::memory_order_relaxed);
    }
};
}
