#pragma once

#include "Parameters.h"
#include <atomic>
#include <cstdint>
#include <thread>

namespace softlotus
{
static_assert (std::atomic<bool>::is_always_lock_free);

struct ParameterSnapshot
{
    Parameters core {};
    effects::FXParameters fx {};
    bool bypass = false;
    bool operator== (const ParameterSnapshot&) const = default;
};

// iPlug stores each parameter in a separate sequentially consistent atomic.
// Mark grouped writes without locking or waiting in the audio callback.
class ParameterBatch
{
    // Low 15 bits count nested edits. The next bit marks audio publication.
    // Each completed edit advances the generation even if it fit inside one read.
    static constexpr uint64_t generation = 1ULL << 16;
    static constexpr uint64_t publishing = 1ULL << 15;
    static_assert (std::atomic<uint64_t>::is_always_lock_free);
    std::atomic<uint64_t> state { 0 };
    static_assert (parameterCount + static_cast<int> (effects::fxParameterCount) <= 64);
    std::atomic<uint64_t> editing { 0 }, edited { 0 };

public:
    class Edit
    {
        ParameterBatch& batch;
    public:
        explicit Edit (ParameterBatch& owner) : batch (owner)
        {
            // Only the non-audio writer can wait, and only for the short
            // sequence of atomic stores at the end of a block.
            if (batch.state.fetch_add (1) & publishing)
                while (batch.state.load() & publishing) std::this_thread::yield();
        }
        ~Edit() { batch.state += generation - 1; }
        Edit (const Edit&) = delete;
        Edit& operator= (const Edit&) = delete;
    };

    // process and flush are serialized by the host. Only discard completed
    // manual edits from before this callback. An edit can span its start.
    uint64_t beginAutomation()
    {
        edited.store (0);
        return state.load();
    }

    // Single controls must not invalidate automation on other lanes. Mark
    // the lane before the first UI store, waiting only on the editor thread
    // if the audio thread already owns the final publication.
    void editOne (int id, auto write)
    {
        const auto bit = uint64_t { 1 } << id;
        editing.fetch_or (bit);
        while (state.load() & publishing) std::this_thread::yield();
        write();
        edited.fetch_or (bit);
        editing.fetch_and (~bit);
    }

    // Call inside publishAudio. Read in this order to cover an edit that
    // finishes between the two loads.
    uint64_t manualEdits() const
    {
        const auto inProgress = editing.load();
        return inProgress | edited.load();
    }

    // Publish only if the snapshot used to render this block is still current.
    // A restore that started or finished in the meantime takes precedence.
    bool publishAudio (uint64_t& stamp, auto write)
    {
        static_assert (noexcept (write()));
        auto before = stamp;
        if ((before & (generation - 1)) || !state.compare_exchange_strong (before, before | publishing))
            return false;
        write();
        state += generation - publishing;
        stamp += generation;
        return true;
    }

    // Saving can overlap the publication of automation or a program. Rebuild
    // the payload on the host thread if the values changed during the copy.
    void captureSession (auto save) const
    {
        for (;;)
        {
            const auto before = state.load();
            if (!(before & publishing))
            {
                save();
                if (state.load() == before) return;
            }
            std::this_thread::yield();
        }
    }

    // The caller owns its last good snapshot. Never retry on contention.
    bool read (ParameterSnapshot& current, auto value, const std::atomic<bool>* bypass = nullptr,
               uint64_t* stamp = nullptr) const
    {
        if (stamp) *stamp = publishing; // An unsuccessful read cannot authorize a later write.
        const auto before = state.load();
        if (before & (generation - 1)) return false;
        ParameterSnapshot next;
        if (bypass) next.bypass = bypass->load();
        for (int i = 0; i < parameterCount; ++i)
            next.core[i] = static_cast<float> (value (i));
        for (int i = 0; i < effects::fxParameterCount; ++i)
            next.fx[i] = static_cast<float> (value (parameterCount + i));
        if (state.load() != before) return false;
        current = next;
        if (stamp) *stamp = before;
        return true;
    }
};
}
