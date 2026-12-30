#pragma once

#include "IPlugQueue.h"
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <optional>

namespace softlotus
{
// The editor produces changes, while either process() or params.flush() consumes
// them. Never drain the queue on the producer to cancel edits on a state load.
template<class Change>
class ClapEdits
{
    struct Entry
    {
        Change change;
        uint64_t generation;
    };
    static_assert (std::atomic<uint64_t>::is_always_lock_free);
    static_assert (std::atomic<bool>::is_always_lock_free);
    std::array<std::atomic<uint64_t>, 64> generations {};
    std::atomic<bool> retry { false };
    iplug::IPlugQueue<Entry> queue;

    // Only the UI touches these entries. If the host stops draining, collapse
    // excess edits per parameter without dropping a gesture boundary.
    struct Deferred
    {
        std::optional<Entry> begin, value, end;
    };
    std::array<Deferred, 64> deferred;
    uint64_t deferredIds = 0;

public:
    explicit ClapEdits (int capacity) : queue (capacity) {}

    // State loads replace all lanes. Host automation only replaces older
    // edits on lanes actually committed by process() or params.flush().
    void supersedeValues (uint64_t lanes)
    {
        while (lanes)
        {
            generations[std::countr_zero (lanes)].fetch_add (1, std::memory_order_release);
            lanes &= lanes - 1;
        }
    }

    void PushFromArgs (typename Change::Type type, int id, double value)
    {
        if (static_cast<unsigned> (id) >= generations.size()) return;
        const Entry entry { Change (type, id, value), generations[id].load (std::memory_order_relaxed) };
        if (!deferredIds && queue.Push (entry)) return;
        deferredIds |= uint64_t { 1 } << id;
        auto& edit = deferred[id];
        if (type == Change::Type::Value) edit.value = entry;
        else if (type == Change::Type::End) edit.end = entry;
        else if (edit.end) edit.end.reset(); // Continue the previous gesture.
        else edit.begin = entry;
    }

    // Main-thread idle callback. Resume exactly where the queue filled up,
    // including when a previous idle tick could only enqueue the begin.
    bool takeRetryRequest()
    {
        bool request = retry.exchange (false);
        while (deferredIds)
        {
            auto& edit = deferred[std::countr_zero (deferredIds)];
            for (auto* event : { &edit.begin, &edit.value, &edit.end })
            {
                if (!*event) continue;
                if (!queue.Push (**event)) return request;
                event->reset();
                request = true;
            }
            deferredIds &= deferredIds - 1;
        }
        return request;
    }

    // Leave the event at the head until accepted or superseded.
    bool Next (Change& result)
    {
        while (!queue.WasEmpty())
        {
            const auto& entry = queue.Peek();
            // A begin may already have reached the host. Always pair it with its end.
            if (entry.change.mType == Change::Type::Value
                && entry.generation != generations[entry.change.idx()].load (std::memory_order_acquire))
            {
                Entry discarded;
                queue.Pop (discarded);
                continue;
            }
            result = entry.change;
            return true;
        }
        return false;
    }

    bool SendToHost (const auto* destination, const auto* event)
    {
        if (!destination || !destination->try_push (destination, event))
        {
            // Only the main thread may request another flush from the host.
            retry.store (true, std::memory_order_release);
            return false;
        }
        // A process call can accept the event before the next idle tick.
        retry.store (false, std::memory_order_relaxed);
        Entry accepted;
        return queue.Pop (accepted);
    }
};
}
