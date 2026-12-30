#pragma once

#include "../Parameters.h"
#include <clap/clap.h>
#include <algorithm>
#include <array>
#include <barrier>
#include <cstring>
#include <vector>

constexpr clap_id fxID (softlotus::effects::FXParameter parameter)
{
    return softlotus::parameterCount + static_cast<clap_id> (parameter);
}

// Let the main thread restore a session or move a control after the audio
// thread has consumed the first event. No timing assumptions about either.
struct PausedClapEvents
{
    std::barrier<> paused { 2 };
    std::array<clap_event_param_value_t, 2> points {};
    clap_input_events_t events { this,
        [] (const clap_input_events_t*) { return 2u; },
        [] (const clap_input_events_t* list, uint32_t index) -> const clap_event_header_t* {
            auto& source = *static_cast<PausedClapEvents*> (list->ctx);
            if (index == 1)
            {
                source.paused.arrive_and_wait();
                source.paused.arrive_and_wait();
            }
            return &source.points[index].header;
        } };

    PausedClapEvents (clap_id first, double value, clap_id second, double other)
    {
        for (auto& event : points)
        {
            event.header = { sizeof (event), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
            event.note_id = event.port_index = event.channel = event.key = -1;
        }
        points[0].param_id = first;
        points[0].value = value;
        points[1].param_id = second;
        points[1].value = other;
    }
};

// Deliberately fragment both directions, including across parameter boundaries.
struct CLAPState
{
    std::vector<unsigned char> bytes;
    size_t position = 0;

    bool save (const clap_plugin_t* plugin)
    {
        const auto* state = static_cast<const clap_plugin_state_t*> (plugin->get_extension (plugin, CLAP_EXT_STATE));
        bytes.clear();
        clap_ostream_t stream { this, [] (const clap_ostream_t* out, const void* data, uint64_t size) -> int64_t {
            auto& buffer = static_cast<CLAPState*> (out->ctx)->bytes;
            const auto* start = static_cast<const unsigned char*> (data);
            const auto count = std::min<uint64_t> (size, 13);
            buffer.insert (buffer.end(), start, start + count);
            return count;
        } };
        return state && state->save (plugin, &stream) && !bytes.empty();
    }

    bool load (const clap_plugin_t* plugin)
    {
        const auto* state = static_cast<const clap_plugin_state_t*> (plugin->get_extension (plugin, CLAP_EXT_STATE));
        position = 0;
        clap_istream_t stream { this, [] (const clap_istream_t* in, void* data, uint64_t size) -> int64_t {
            auto& src = *static_cast<CLAPState*> (in->ctx);
            const auto count = std::min<uint64_t> ({ size, 17, src.bytes.size() - src.position });
            if (count) std::memcpy (data, src.bytes.data() + src.position, count);
            src.position += count;
            return count;
        } };
        return state && state->load (plugin, &stream);
    }
};
